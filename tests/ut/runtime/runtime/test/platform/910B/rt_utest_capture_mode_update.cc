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
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include "gtest/gtest.h"
#include "external_wait_capture_handles.hpp"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <string>
#include "runtime/base.h"
#include <array>
#include <map>
#include <tuple>
#define private public
#define protected public
#include "runtime.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "raw_device.hpp"
#include "module.hpp"
#include "notify.hpp"
#include "event.hpp"
#include "task_info.hpp"
#include "ffts_task.h"
#include "device/device_error_proc.hpp"
#include "program.hpp"
#include "uma_arg_loader.hpp"
#include "h2d_copy_mgr.hpp"
#include "npu_driver.hpp"
#include "ctrl_res_pool.hpp"
#include "stream_sqcq_manage.hpp"
#include "davinci_kernel_task.h"
#include "kernel.hpp"
#include "kernel_utils.hpp"
#include "profiler.hpp"
#include "rdma_task.h"
#include "capture_model_utils.hpp"
#include "memory_task.h"
#include "memset_common.h"
#include "runtime_task_manager.h"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "notify_task.h"
#include "task_recycle.hpp"
#include "memcpy_c.hpp"
#include "../../data/elf.h"
#undef private
#undef protected

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

using namespace testing;
using namespace cce::runtime;

class CloudV2CaptureModelUpdateTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        auto ret = rtSetDevice(0);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
        Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
        MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

        for (uint32_t i = 0; i < sizeof(binary_) / sizeof(uint32_t); i++) {
            binary_[i] = i;
        }

        rtDevBinary_t devBin;
        devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
        devBin.version = 2;
        devBin.data = (void*)elf_o;
        devBin.length = elf_o_len;
        ret = rtDevBinaryRegister(&devBin, &binHandle_);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        ret = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        for (uint32_t i = 0; i < sizeof(binary_) / sizeof(uint32_t); i++) {
            binary_[i] = i;
        }
    }

    virtual void TearDown()
    {
        auto ret = rtDevBinaryUnRegister(binHandle_);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        rtDeviceReset(0);
        GlobalMockObject::verify();
    }

public:
    void* binHandle_;
    char function_;
    uint32_t binary_[32];
};

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetParamsActualMemcpyParams)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    void* src = nullptr;
    void* dst = nullptr;
    ASSERT_EQ(rtMalloc(&src, 128U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtMalloc(&dst, 128U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtMemcpyAsync(dst, 128U, src, 64U, RT_MEMCPY_DEFAULT, stream), RT_ERROR_NONE);
    ASSERT_EQ(rtMemcpy2dAsync(dst, 32U, src, 64U, 16U, 2U, RT_MEMCPY_DEVICE_TO_DEVICE, stream), RT_ERROR_NONE);
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    uint32_t numStreams = 1U;
    rtStream_t streams[1] = {};
    ASSERT_EQ(rtModelGetStreams(model, streams, &numStreams), RT_ERROR_NONE);
    uint32_t numTasks = 0U;
    ASSERT_EQ(rtStreamGetTasks(streams[0], nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtStreamGetTasks(streams[0], tasks.data(), &numTasks), RT_ERROR_NONE);
    bool found = false;
    uint32_t copy2DCount = 0U;
    for (const rtTask_t task : tasks) {
        if (static_cast<TaskInfo*>(task)->type != TS_TASK_TYPE_MEMCPY) {
            continue;
        }
        rtTaskParams queried = {};
        ASSERT_EQ(rtModelTaskGetParams(task, &queried), RT_ERROR_NONE);
        if (queried.type == RT_TASK_MEMCPY_2D) {
            EXPECT_EQ(queried.memcpy2DTaskParams.src, static_cast<char*>(src) + copy2DCount * 64U);
            EXPECT_EQ(queried.memcpy2DTaskParams.dst, static_cast<char*>(dst) + copy2DCount * 32U);
            EXPECT_EQ(queried.memcpy2DTaskParams.spitch, 64U);
            EXPECT_EQ(queried.memcpy2DTaskParams.dpitch, 32U);
            EXPECT_EQ(queried.memcpy2DTaskParams.width, 16U);
            EXPECT_EQ(queried.memcpy2DTaskParams.height, 2U);
            EXPECT_EQ(queried.memcpy2DTaskParams.kind, RT_MEMCPY_KIND_DEVICE_TO_DEVICE);
            ++copy2DCount;
            continue;
        }
        EXPECT_EQ(queried.type, RT_TASK_MEMCPY);
        EXPECT_EQ(queried.memcpyTaskParams.src, src);
        EXPECT_EQ(queried.memcpyTaskParams.dst, dst);
        EXPECT_EQ(queried.memcpyTaskParams.count, 64U);
        EXPECT_EQ(queried.memcpyTaskParams.kind, RT_MEMCPY_KIND_DEFAULT);
        EXPECT_NE(static_cast<TaskInfo*>(task)->u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_DEFAULT);
        EXPECT_NE(static_cast<TaskInfo*>(task)->u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
        queried.memcpyTaskParams.count = 32U;
        ASSERT_EQ(rtModelTaskSetParams(task, &queried), RT_ERROR_NONE);
        rtTaskParams cached = {};
        ASSERT_EQ(rtModelTaskGetParams(task, &cached), RT_ERROR_NONE);
        EXPECT_EQ(cached.memcpyTaskParams.count, 32U);
        EXPECT_EQ(cached.memcpyTaskParams.src, src);
        EXPECT_EQ(cached.memcpyTaskParams.dst, dst);
        EXPECT_EQ(static_cast<TaskInfo*>(task)->u.memcpyAsyncTaskInfo.size, 64U);
        found = true;
    }
    EXPECT_TRUE(found);
    EXPECT_EQ(copy2DCount, 2U);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(src), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(dst), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelUpdateTest, MemsetCaptureReportsOneUserTaskForH2DAndD2D)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    ScopeGuard releaseContext([context]() { EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE); });
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard releaseStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    constexpr size_t count = MEM_BLOCK_SIZE + 1U;
    void* dst = nullptr;
    ASSERT_EQ(rtMalloc(&dst, count, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ScopeGuard releaseDst([dst]() { EXPECT_EQ(rtFree(dst), RT_ERROR_NONE); });
    Stream* const streamImpl = rt_ut::UnwrapOrNull<Stream>(stream);
    auto queryDevice = +[](Driver*, const void*, rtPtrAttributes_t* attr) -> rtError_t {
        *attr = {};
        attr->location.type = RT_MEMORY_LOC_DEVICE;
        return RT_ERROR_NONE;
    };
    MOCKER_CPP_VIRTUAL(streamImpl->Device_()->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(queryDevice));

    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtMemsetAsync(dst, count, 0xA5U, count, stream), RT_ERROR_NONE);
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    ScopeGuard releaseModel([model]() { EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE); });
    uint32_t numTasks = 0U;
    ASSERT_EQ(rtModelGetTasks(model, nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtModelGetTasks(model, tasks.data(), &numTasks), RT_ERROR_NONE);
    uint32_t copies = 0U;
    for (const auto task : tasks) {
        auto* const taskInfo = static_cast<TaskInfo*>(task);
        if (taskInfo->type == TS_TASK_TYPE_MEMCPY) {
            const auto* capture = taskInfo->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
            ASSERT_NE(capture, nullptr);
            EXPECT_EQ(capture->singleMaxSize, MEM_BLOCK_SIZE);
            EXPECT_EQ(capture->type, RT_TASK_MEMSET);
            ASSERT_GT(capture->splitTasks.size(), 1U);
            for (size_t i = 0U; i < capture->splitTasks.size(); ++i) {
                const auto expected = i == 0U ? RT_MEMCPY_HOST_TO_DEVICE : RT_MEMCPY_DEVICE_TO_DEVICE;
                EXPECT_EQ(capture->splitTasks[i]->u.memcpyAsyncTaskInfo.copyKind, expected);
            }
            rtTaskParams params = {};
            EXPECT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
            EXPECT_EQ(params.type, RT_TASK_MEMSET);
            EXPECT_EQ(params.memsetTaskParams.devPtr, dst);
            EXPECT_EQ(params.memsetTaskParams.count, count);
            EXPECT_EQ(params.memsetTaskParams.value, 0xA5);
            params.type = RT_TASK_MEMCPY;
            params.memcpyTaskParams = {dst, dst, count, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
            EXPECT_EQ(CacheMemcpyTaskParams(taskInfo, &params), RT_ERROR_INVALID_VALUE);
            ++copies;
        }
    }
    EXPECT_EQ(copies, 1U);
}

TEST_F(CloudV2CaptureModelUpdateTest, SplitMemcpyUsesPersistentTaskHandlesAndFullParams)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    void* src = nullptr;
    void* dst = nullptr;
    ASSERT_EQ(rtMalloc(&src, 128U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtMalloc(&dst, 128U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    Stream* const streamImpl = rt_ut::UnwrapOrNull<Stream>(stream);
    MemcpyCaptureArgs captureArgs = {
        {dst, src, 100U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE}, nullptr, MAX_MEMCPY_SIZE_OF_D2D};
    uint64_t realSize = 0U;
    ASSERT_EQ(
        MemcopyAsync(
            dst, 128U, src, 40U, RT_MEMCPY_DEVICE_TO_DEVICE, streamImpl, &realSize, nullptr, nullptr, nullptr,
            &captureArgs),
        RT_ERROR_NONE);
    EXPECT_EQ(realSize, 40U);
    ASSERT_EQ(
        MemcopyAsync(
            static_cast<char*>(dst) + 40U, 88U, static_cast<char*>(src) + 40U, 60U, RT_MEMCPY_DEVICE_TO_DEVICE,
            streamImpl, &realSize, nullptr, nullptr, nullptr, &captureArgs),
        RT_ERROR_NONE);
    EXPECT_EQ(realSize, 60U);
    rtModel_t model = nullptr;
    ASSERT_EQ(rtStreamEndCapture(stream, &model), RT_ERROR_NONE);
    ASSERT_NE(captureArgs.firstTask, nullptr);
    MemcpyCaptureInfo* const captureInfo = captureArgs.firstTask->u.memcpyAsyncTaskInfo.memcpyCaptureInfo;
    ASSERT_NE(captureInfo, nullptr);
    EXPECT_EQ(captureInfo->singleMaxSize, captureArgs.singleMaxSize);
    ASSERT_EQ(captureInfo->splitTasks.size(), 2U);
    EXPECT_EQ(captureInfo->splitTasks[0], captureArgs.firstTask);
    TaskInfo* const child = captureInfo->splitTasks[1];
    ASSERT_NE(child, nullptr);
    EXPECT_FALSE(child->u.memcpyAsyncTaskInfo.isFirstUserTask);
    EXPECT_EQ(child->u.memcpyAsyncTaskInfo.memcpyCaptureInfo, nullptr);
    EXPECT_EQ(captureArgs.firstTask->updateInfo, nullptr);
    EXPECT_EQ(child->updateInfo, nullptr);
    uint32_t numTasks = 0U;
    ASSERT_EQ(rtModelGetTasks(model, nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtModelGetTasks(model, tasks.data(), &numTasks), RT_ERROR_NONE);
    EXPECT_EQ(std::count(tasks.begin(), tasks.end(), captureArgs.firstTask), 1);
    EXPECT_EQ(std::count(tasks.begin(), tasks.end(), child), 0);
    rtTaskParams params = {};
    EXPECT_EQ(rtModelTaskGetParams(child, &params), ACL_ERROR_RT_PARAM_INVALID);
    ASSERT_EQ(rtModelTaskGetParams(captureArgs.firstTask, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.memcpyTaskParams.count, 100U);
    params.memcpyTaskParams.count = 90U;
    ASSERT_EQ(rtModelTaskSetParams(captureArgs.firstTask, &params), RT_ERROR_NONE);
    ASSERT_NE(captureArgs.firstTask->updateInfo, nullptr);
    EXPECT_EQ(captureArgs.firstTask->updateInfo->latestParams.u.memcpyUpdateParams.count, 90U);
    ASSERT_EQ(rtModelTaskGetParams(captureArgs.firstTask, &params), RT_ERROR_NONE);
    EXPECT_EQ(params.memcpyTaskParams.count, 90U);
    EXPECT_EQ(captureInfo->originalParams.count, 100U);
    ASSERT_NE(child->updateInfo, nullptr);
    EXPECT_EQ(child->updateInfo->latestParams.type, RT_TASK_MEMCPY);
    EXPECT_EQ(child->updateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(captureArgs.firstTask->u.memcpyAsyncTaskInfo.size, 40U);
    EXPECT_EQ(child->u.memcpyAsyncTaskInfo.size, 60U);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(src), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(dst), RT_ERROR_NONE);
    EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetParams_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(numStreams, 1);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSetParams_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    char rawInfo[] = "test_op_info_data";
    params.opInfoPtr = (void*)rawInfo;
    params.opInfoSize = sizeof(rawInfo);
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

void CreateKernelTaskModel(rtContext_t& ctx, rtStream_t& stream, rtModel_t& model, char& function, rtTask_t& kernelTask)
{
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t stmNum = 1;
    rtStream_t inputStreams[stmNum];
    ret = rtModelGetStreams(model, inputStreams, &stmNum);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    kernelTask = inputTasks[0];
}

void ReleaseModelResource(rtContext_t& ctx, rtStream_t& stream, rtModel_t& model)
{
    rtError_t ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

// §15.8.6：CacheSimtKernelTaskParams 与 GetSimtKernelTaskParams 的成功路径末尾
// （CommitKernelUpdateInfo / AppendKernelTaskCommonParams）都无条件解引用 taskInfo->stream
// 并 dynamic_cast 成 CaptureModel，且前者假定 updateInfo 已由调用方
// （api_impl_standard_soc.cc:1295）分配，故只能在捕获态下用真实任务覆盖。
// 这里复用捕获到的 AICORE 任务（自带真实 Stream + CaptureModel），手工置 simtParamOffset
// 使 IsPureSimtTask 为真，从而无需 SIMT kernel 测试数据。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSimtParamsCacheAndGetRoundTrip)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    ASSERT_TRUE((taskInfo->type == TS_TASK_TYPE_KERNEL_AICORE) || (taskInfo->type == TS_TASK_TYPE_KERNEL_AIVEC));
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);

    // 捕获用的 fake elf 不保证携带参数摘要，按 950 既有写法用 setter 直改
    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[2]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 16;
    paramInfos[1].info.offset = 16;
    paramInfos[1].info.size = 32;
    kernel->SetParamInfos(paramInfos);
    kernel->SetParamCount(2);
    kernel->SetParamTotalSize(48ULL);
    kernel->SetHasParamSummary(true);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);

    // 使 IsPureSimtTask 为真，任务才会被当作纯 SIMT 任务
    taskInfo->u.aicTaskInfo.simtParamOffset = 64U;

    // 直调时自备 updateInfo（生产路径由 api_impl_standard_soc.cc:1295 分配）
    TaskUpdateInfo* updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    char src1[16] = {0};
    char src2[32] = {0};
    void* argsArray[2] = {src1, src2};

    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_SIMT_KERNEL;
    params.simtKernelTaskParams.func = kernel;
    params.simtKernelTaskParams.cfg = nullptr;
    params.simtKernelTaskParams.gridDimX = 2U;
    params.simtKernelTaskParams.gridDimY = 3U;
    params.simtKernelTaskParams.gridDimZ = 1U;
    params.simtKernelTaskParams.blockDimX = 32U;
    params.simtKernelTaskParams.blockDimY = 1U;
    params.simtKernelTaskParams.blockDimZ = 1U;
    params.simtKernelTaskParams.dynUbufSize = 128U;
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.simtKernelTaskParams.argsArray = argsArray;

    rtError_t ret = CacheSimtKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    // 装配本身不发布：isValid 由调用方 api_impl_standard_soc.cc:1361 置位
    EXPECT_EQ(updateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(updateInfo->latestParams.type, RT_TASK_SIMT_KERNEL);

    const SimtKernelTaskUpdateInfo& cached = updateInfo->latestParams.u.simtKernelUpdateParams;
    EXPECT_EQ(cached.kernel, kernel);
    EXPECT_EQ(cached.numBlocks, 6U);
    EXPECT_EQ(cached.gridDim.x, 2U);
    EXPECT_EQ(cached.gridDim.y, 3U);
    EXPECT_EQ(cached.blockDim.x, 32U);
    EXPECT_EQ(cached.dynUbufSize, 128U);
    EXPECT_EQ(cached.launchFunc, static_cast<const void*>(kernel));
    EXPECT_EQ(cached.argsType, RT_KERNEL_ARGS_ARRAY);
    // fixture 把 memcpy_s mock 成恒成功，故只断言回填指针非空，不断言拷贝内容
    ASSERT_NE(cached.argsArray, nullptr);

    // 模拟调用方发布，Get 侧的 isValid 守卫才会放行
    updateInfo->latestParams.isValid = 1U;

    // Get 往返：应还原成 SIMT 形态且标量字段逐项一致
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetSimtKernelTaskParams(taskInfo, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.type, RT_TASK_SIMT_KERNEL);
    EXPECT_EQ(out.simtKernelTaskParams.func, static_cast<void*>(kernel));
    EXPECT_EQ(out.simtKernelTaskParams.gridDimX, 2U);
    EXPECT_EQ(out.simtKernelTaskParams.gridDimY, 3U);
    EXPECT_EQ(out.simtKernelTaskParams.gridDimZ, 1U);
    EXPECT_EQ(out.simtKernelTaskParams.blockDimX, 32U);
    EXPECT_EQ(out.simtKernelTaskParams.blockDimY, 1U);
    EXPECT_EQ(out.simtKernelTaskParams.blockDimZ, 1U);
    EXPECT_EQ(out.simtKernelTaskParams.dynUbufSize, 128U);
    EXPECT_EQ(out.simtKernelTaskParams.argsType, RT_KERNEL_ARGS_ARRAY);
    EXPECT_NE(out.simtKernelTaskParams.argsArray, nullptr);

    // 释放缓存，避免影响后续 rtModelDestroy 与其余用例
    TaskUpdateInfoFree(taskInfo);
    EXPECT_EQ(taskInfo->updateInfo, nullptr);

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// HOST_BUFFER 形态的缓存装配与 Get 往返：覆盖 DeepCopyHostArgsWithPlaceHolder →
// CopyPlaceHolderArray 的深拷贝链、CheckPlaceHolderOffsets 的成功返回，以及
// FillArgsFormFromCache 的 HOST_BUFFER 分支。与 SIMT 往返同理，成功路径末尾需要
// 真实 Stream + CaptureModel，故只能在捕获态下直调。
// 注意 fixture 把 memcpy_s mock 成恒成功且不实际拷贝，因此只断言指针与尺寸，不断言内容。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskHostBufferParamsCacheAndGetRoundTrip)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);

    TaskUpdateInfo* updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    char hostArgs[32] = {0};
    rtPlaceHolderInfo_t placeHolder{};
    placeHolder.addrOffset = 8U;
    placeHolder.dataOffset = 16U;

    // ---- 非 SIMT 形态 ----
    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.cfg = nullptr;
    params.kernelTaskParams.numBlocks = 4U;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    params.kernelTaskParams.hostBuffer.hostArgs = hostArgs;
    params.kernelTaskParams.hostBuffer.hostArgsSize = sizeof(hostArgs);
    params.kernelTaskParams.hostBuffer.placeHolderArray = &placeHolder;
    params.kernelTaskParams.hostBuffer.placeHolderNum = 1U;

    rtError_t ret = CacheKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(updateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(updateInfo->latestParams.type, RT_TASK_KERNEL);

    const KernelTaskUpdateInfo& cached = updateInfo->latestParams.u.kernelUpdateParams;
    EXPECT_EQ(cached.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(cached.numBlocks, 4U);
    EXPECT_EQ(cached.launchFunc, static_cast<const void*>(kernel));
    EXPECT_EQ(cached.hostBuffer.hostArgsSize, sizeof(hostArgs));
    EXPECT_EQ(cached.hostBuffer.placeHolderNum, 1U);
    ASSERT_NE(cached.hostBuffer.hostArgs, nullptr);
    ASSERT_NE(cached.hostBuffer.placeHolderArray, nullptr);
    // 深拷贝：缓存持有的必须不是调用方传入的指针
    EXPECT_NE(cached.hostBuffer.hostArgs, static_cast<void*>(hostArgs));
    EXPECT_NE(cached.hostBuffer.placeHolderArray, &placeHolder);

    updateInfo->latestParams.isValid = 1U;
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetKernelTaskParams(taskInfo, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.type, RT_TASK_KERNEL);
    EXPECT_EQ(out.kernelTaskParams.funcHandle, static_cast<void*>(kernel));
    EXPECT_EQ(out.kernelTaskParams.numBlocks, 4U);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(out.kernelTaskParams.hostBuffer.hostArgsSize, sizeof(hostArgs));
    EXPECT_EQ(out.kernelTaskParams.hostBuffer.placeHolderNum, 1U);
    EXPECT_NE(out.kernelTaskParams.hostBuffer.hostArgs, nullptr);
    EXPECT_NE(out.kernelTaskParams.hostBuffer.placeHolderArray, nullptr);

    TaskUpdateInfoFree(taskInfo);
    EXPECT_EQ(taskInfo->updateInfo, nullptr);

    // ---- SIMT 形态：同一任务改判为纯 SIMT 后走 HOST_BUFFER 分支 ----
    taskInfo->u.aicTaskInfo.simtParamOffset = 64U;
    TaskUpdateInfo* simtUpdateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(simtUpdateInfo, nullptr);
    taskInfo->updateInfo = simtUpdateInfo;

    rtTaskParams simtParams;
    (void)memset_s(&simtParams, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    simtParams.type = RT_TASK_SIMT_KERNEL;
    simtParams.simtKernelTaskParams.func = kernel;
    simtParams.simtKernelTaskParams.cfg = nullptr;
    simtParams.simtKernelTaskParams.gridDimX = 2U;
    simtParams.simtKernelTaskParams.gridDimY = 1U;
    simtParams.simtKernelTaskParams.gridDimZ = 1U;
    simtParams.simtKernelTaskParams.blockDimX = 32U;
    simtParams.simtKernelTaskParams.blockDimY = 1U;
    simtParams.simtKernelTaskParams.blockDimZ = 1U;
    simtParams.simtKernelTaskParams.dynUbufSize = 128U;
    simtParams.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    simtParams.simtKernelTaskParams.hostBuffer.hostArgs = hostArgs;
    simtParams.simtKernelTaskParams.hostBuffer.hostArgsSize = sizeof(hostArgs);
    simtParams.simtKernelTaskParams.hostBuffer.placeHolderArray = &placeHolder;
    simtParams.simtKernelTaskParams.hostBuffer.placeHolderNum = 1U;

    ret = CacheSimtKernelTaskParams(taskInfo, &simtParams, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(simtUpdateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(simtUpdateInfo->latestParams.type, RT_TASK_SIMT_KERNEL);

    const SimtKernelTaskUpdateInfo& simtCached = simtUpdateInfo->latestParams.u.simtKernelUpdateParams;
    EXPECT_EQ(simtCached.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(simtCached.numBlocks, 2U);
    EXPECT_EQ(simtCached.dynUbufSize, 128U);
    EXPECT_EQ(simtCached.hostBuffer.hostArgsSize, sizeof(hostArgs));
    EXPECT_EQ(simtCached.hostBuffer.placeHolderNum, 1U);
    ASSERT_NE(simtCached.hostBuffer.hostArgs, nullptr);
    ASSERT_NE(simtCached.hostBuffer.placeHolderArray, nullptr);
    EXPECT_NE(simtCached.hostBuffer.hostArgs, static_cast<void*>(hostArgs));
    EXPECT_NE(simtCached.hostBuffer.placeHolderArray, &placeHolder);

    simtUpdateInfo->latestParams.isValid = 1U;
    rtTaskParams simtOut;
    (void)memset_s(&simtOut, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetSimtKernelTaskParams(taskInfo, &simtOut);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(simtOut.type, RT_TASK_SIMT_KERNEL);
    EXPECT_EQ(simtOut.simtKernelTaskParams.func, static_cast<void*>(kernel));
    EXPECT_EQ(simtOut.simtKernelTaskParams.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(simtOut.simtKernelTaskParams.dynUbufSize, 128U);
    EXPECT_EQ(simtOut.simtKernelTaskParams.hostBuffer.hostArgsSize, sizeof(hostArgs));
    EXPECT_EQ(simtOut.simtKernelTaskParams.hostBuffer.placeHolderNum, 1U);
    EXPECT_NE(simtOut.simtKernelTaskParams.hostBuffer.hostArgs, nullptr);
    EXPECT_NE(simtOut.simtKernelTaskParams.hostBuffer.placeHolderArray, nullptr);

    TaskUpdateInfoFree(taskInfo);
    EXPECT_EQ(taskInfo->updateInfo, nullptr);
    // 还原，避免污染后续用例对同一捕获任务的类型判定
    taskInfo->u.aicTaskInfo.simtParamOffset = 0U;

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// 非 SIMT 的 ARRAY / DEVICE_BUFFER 形态缓存装配与 Get 往返，外加零参数 kernel 的 ARRAY 短路。
// 覆盖 CacheKernelTaskParams 的 ARRAY 成功尾部与 DEVICE_BUFFER 零拷贝分支、
// CacheArgsArrayForm 的零参数短路，以及 FillArgsFormFromCache 的 DEVICE_BUFFER 分支
// （该分支由 if constexpr 限定，只对 KernelTaskUpdateInfo 实例化，SIMT 侧编译期即被剔除）。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskKernelParamsArrayAndDeviceBufferRoundTrip)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[2]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 16;
    paramInfos[1].info.offset = 16;
    paramInfos[1].info.size = 32;
    kernel->SetParamInfos(paramInfos);
    kernel->SetParamCount(2);
    kernel->SetParamTotalSize(48ULL);
    kernel->SetHasParamSummary(true);

    TaskUpdateInfo* updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    // ---- ARRAY 形态 ----
    char src1[16] = {0};
    char src2[32] = {0};
    void* argsArray[2] = {src1, src2};

    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.cfg = nullptr;
    params.kernelTaskParams.numBlocks = 8U;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.kernelTaskParams.argsArray = argsArray;

    rtError_t ret = CacheKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(updateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(updateInfo->latestParams.type, RT_TASK_KERNEL);

    const KernelTaskUpdateInfo& cached = updateInfo->latestParams.u.kernelUpdateParams;
    EXPECT_EQ(cached.argsType, RT_KERNEL_ARGS_ARRAY);
    EXPECT_EQ(cached.numBlocks, 8U);
    EXPECT_EQ(cached.launchFunc, static_cast<const void*>(kernel));
    ASSERT_NE(cached.argsArray, nullptr);

    updateInfo->latestParams.isValid = 1U;
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetKernelTaskParams(taskInfo, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.type, RT_TASK_KERNEL);
    EXPECT_EQ(out.kernelTaskParams.funcHandle, static_cast<void*>(kernel));
    EXPECT_EQ(out.kernelTaskParams.numBlocks, 8U);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_ARRAY);
    EXPECT_NE(out.kernelTaskParams.argsArray, nullptr);

    // ---- DEVICE_BUFFER 形态：零拷贝，只缓存调用方传入的设备指针 ----
    TaskUpdateInfoFree(taskInfo);
    updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    int deviceArgs = 0;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.cfg = nullptr;
    params.kernelTaskParams.numBlocks = 8U;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_DEVICE_BUFFER;
    params.kernelTaskParams.deviceBuffer.deviceArgs = &deviceArgs;
    params.kernelTaskParams.deviceBuffer.deviceArgsSize = sizeof(deviceArgs);

    ret = CacheKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(updateInfo->latestParams.type, RT_TASK_KERNEL);

    const KernelTaskUpdateInfo& devCached = updateInfo->latestParams.u.kernelUpdateParams;
    EXPECT_EQ(devCached.argsType, RT_KERNEL_ARGS_DEVICE_BUFFER);
    EXPECT_EQ(devCached.deviceBuffer.deviceArgs, static_cast<void*>(&deviceArgs));
    EXPECT_EQ(devCached.deviceBuffer.deviceArgsSize, sizeof(deviceArgs));

    updateInfo->latestParams.isValid = 1U;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetKernelTaskParams(taskInfo, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_DEVICE_BUFFER);
    EXPECT_EQ(out.kernelTaskParams.deviceBuffer.deviceArgs, static_cast<void*>(&deviceArgs));
    EXPECT_EQ(out.kernelTaskParams.deviceBuffer.deviceArgsSize, sizeof(deviceArgs));

    // DEVICE_BUFFER 的两个入口守卫
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_DEVICE_BUFFER;
    params.kernelTaskParams.deviceBuffer.deviceArgs = nullptr;
    EXPECT_EQ(CacheKernelTaskParams(taskInfo, &params, kernel), RT_ERROR_INVALID_VALUE);
    params.kernelTaskParams.deviceBuffer.deviceArgs = &deviceArgs;
    params.kernelTaskParams.deviceBuffer.deviceArgsSize = 0U;
    EXPECT_EQ(CacheKernelTaskParams(taskInfo, &params, kernel), RT_ERROR_INVALID_VALUE);

    // ---- 零参数 kernel 的 ARRAY 短路：argsArray 保持为空 ----
    TaskUpdateInfoFree(taskInfo);
    updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    kernel->SetParamCount(0);
    kernel->SetParamTotalSize(0ULL);
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.cfg = nullptr;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.kernelTaskParams.argsArray = nullptr;

    ret = CacheKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const KernelTaskUpdateInfo& zeroCached = updateInfo->latestParams.u.kernelUpdateParams;
    EXPECT_EQ(zeroCached.argsType, RT_KERNEL_ARGS_ARRAY);
    EXPECT_EQ(zeroCached.argsArray, nullptr);

    TaskUpdateInfoFree(taskInfo);
    EXPECT_EQ(taskInfo->updateInfo, nullptr);

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// func 为 nullptr 时在 api 层即被拒：ConvertFuncToKernel 先调 GetFunctionBySymbol，而
// ApiErrorDecorator::GetFunctionBySymbol 自身判空 symbol 并报 EE1004，返回 RT_ERROR_INVALID_VALUE
// （不是 INVALID_DEVICE_FUNCTION），于是 ConvertFuncToKernelImpl 走 else 分支上报并转换错误码，
// rtModelTaskSetParams 提前返回，根本到不了 decorator 的 SIMT 分支。
// 因此 GetValidatedObjectImpl 的空句柄契约在此路径不被触及，ApiErrorDecorator::TaskSetParams 里的
// null-kernel 守卫属纯防御（仅内部直调可达，由 rt_utest_api_kernel.cc 的
// TestRtTaskSetParams_SimtNullKernel 钉住）。真机 Ascend910_9362 实测返回 107000。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSetParams_SimtNullFuncRejectedAtApiLayer)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_SIMT_KERNEL;
    params.simtKernelTaskParams.func = nullptr;
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;

    rtError_t ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, 107000); // RT_ERROR_INVALID_VALUE 的对外错误码，与本文件既有用例口径一致

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// func 指向可读但无 handle magic 的内存时，符号表查不到、句柄校验也失败，
// rtModelTaskSetParams 在 api 层的 convError 分支提前返回，不会带着无效 kernel 进入 decorator
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSetParams_InvalidFuncRejectedAtApiLayer)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    uint64_t notAKernel = 0U;
    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = &notAKernel; // 可读，但 magic 为 0
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;

    rtError_t ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_NE(ret, RT_ERROR_NONE); // 对外为 invalid handle 类错误码

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// Update 对 ARRAY 形态真正应用（此前是跳过）：非零参数 kernel 的 argsArray 经
// ConvertArgsArrayToArgsEx 展平后，走与 launch 完全相同的 LP_NO_MIX 加载路径。
// 判据：捕获时 rtKernelLaunch 传的 argsSize 是 sizeof(void*[2])=16，应用后 comm.argsSize 变为
// paramTotalSize=48，因此 48 能区分"已应用"与"被跳过"（跳过会保持 16）。
// 同时钉住 v100 的 LP_NO_MIX <-> mixOpt=0 配对：mixOpt 必须为 0，否则 SQE 构造会走
// DavinciFftsPlusTaskPoolH2D，把 128B FFTS context 写进 args 的前 128B（LP_NO_MIX 下 args
// 就在池块 offset 0），造成数据踩踏。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdate_AppliesArrayFormKernelTask)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);
    // ARRAY 形态要求 kernel 带参数摘要；两个参数共 48B，偏移由 paramInfos 给出
    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[2]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 16;
    paramInfos[1].info.offset = 16;
    paramInfos[1].info.size = 32;
    kernel->SetParamInfos(paramInfos);
    kernel->SetParamCount(2);
    kernel->SetParamTotalSize(48ULL);
    kernel->SetHasParamSummary(true);

    // 捕获时 launch 的 argsSize，作为"被跳过"时的对照值
    ASSERT_EQ(taskInfo->u.aicTaskInfo.comm.argsSize, sizeof(void*) * 2U);

    // 先 Get 拿到 launch 缓存的原始参数（含可被 ConvertFuncToKernel 解析的 funcHandle），再改成 ARRAY 形态
    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    char src1[16] = {0};
    char src2[32] = {0};
    void* argsArray[2] = {src1, src2};
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.kernelTaskParams.argsArray = argsArray;

    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // ARRAY 已被应用：argsSize 从 launch 的 16 变为 paramTotalSize 48
    EXPECT_EQ(taskInfo->u.aicTaskInfo.comm.argsSize, 48U);
    // LP_NO_MIX <-> mixOpt=0 配对锁定
    EXPECT_EQ(taskInfo->u.aicTaskInfo.mixOpt, 0U);

    // 应用不清缓存：Get 仍返回这次 Set 的 pending 参数
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(kernelTask, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_ARRAY);

    // 模型未被 FAULT：换成 HOST_BUFFER 形态再走一轮 Set + Update 仍应成功
    char hostArgs[16] = {0};
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = out.kernelTaskParams.funcHandle;
    params.kernelTaskParams.numBlocks = 1U;
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    params.kernelTaskParams.hostBuffer.hostArgs = hostArgs;
    params.kernelTaskParams.hostBuffer.hostArgsSize = sizeof(hostArgs);
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(taskInfo->u.aicTaskInfo.comm.argsSize, sizeof(hostArgs));

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// ARRAY 形态的零参数退化路径：paramTotalSize==0 时 CacheArgsArrayForm 让 argsArray 保持为空，
// ConvertArgsArrayToArgsEx 产出 args=nullptr/argsSize=0/isNoNeedH2DCopy=1，于是 LP_NO_MIX 走
// AllocNoCopyPtr 建一个不拥有 device 内存的 handle（freeArgs=false），PostUpdateKernelParams 的
// WaitAsyncCopyComplete 因 freeArgs 为假而早退。整体必须成功且不使模型 FAULT。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdate_AppliesZeroParamArrayFormKernelTask)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);
    kernel->SetParamTotalSize(0ULL);

    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.kernelTaskParams.argsArray = nullptr;

    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // 零参数：argsSize 归零，mixOpt 仍为 0
    EXPECT_EQ(taskInfo->u.aicTaskInfo.comm.argsSize, 0U);
    EXPECT_EQ(taskInfo->u.aicTaskInfo.mixOpt, 0U);

    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(kernelTask, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_ARRAY);

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// mix kernel 的 mixOpt 复位守卫。capture 期 launch 走 LP_MIX 时 mixOpt = !stm->IsModelStream()，
// 而 launch 用的是用户流（未 SetModel），故 capture 后 mixOpt=1；更新时 stm 是模型流，且
// UpdateKernelParams 根本不写 mixOpt，AicTaskInit -> AicTaskInitCommon 把它复位为 0。
// 这个 1 -> 0 的翻转必须成立：v100 的 LoadKernelArgs 恒用 LP_NO_MIX（args 在池块 offset 0），
// 若 mixOpt 残留为 1，SQE 构造会走 DavinciFftsPlusTaskPoolH2D，把 128B FFTS context 写进
// args 的前 128B，造成数据踩踏。
// 翻转本身不泄漏：TaskClearForUpdate 在 AicTaskInit 之前执行，读到的是旧 mixOpt=1，
// 与旧 descBuf（别名池块）的所有权配对，故跳过 DevMemFree 是正确的。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdate_ResetsMixOptForMixKernelTask)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);
    kernel->SetMixType(MIX_AIC);

    // 模拟 capture 期 LP_MIX 加载后的状态：mixOpt=1 且 descBuf 别名 args 池块头
    taskInfo->u.aicTaskInfo.mixOpt = 1U;

    char hostArgs[16] = {0};
    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    params.kernelTaskParams.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    params.kernelTaskParams.hostBuffer.hostArgs = hostArgs;
    params.kernelTaskParams.hostBuffer.hostArgsSize = sizeof(hostArgs);

    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // mix kernel 也必须复位为 0，与 LP_NO_MIX 配对
    EXPECT_EQ(taskInfo->u.aicTaskInfo.mixOpt, 0U);
    EXPECT_EQ(taskInfo->u.aicTaskInfo.comm.argsSize, sizeof(hostArgs));

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// Update 对 SIMT 任务跳过而非报错：Set 成功、Update 整体成功且模型不进入 FAULT。
// SIMT 任务此前会落到 UpdateCachedParamsToTask 的 default 分支报 EE1003 并使模型 FAULT。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdate_SkipsSimtKernelTask)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    // 通过 CheckSimtKernelCapability：VF 类型为纯 SIMT 且带参数摘要（AIV_TYPE_SIMT_VF_ONLY 为 3）
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);
    kernel->SetParamTotalSize(0ULL);
    // 通过 CacheSimtKernelTaskParams 的 IsPureSimtTask 守卫
    taskInfo->u.aicTaskInfo.simtParamOffset = 64U;

    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    void* const launchFunc = params.kernelTaskParams.funcHandle;

    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_SIMT_KERNEL;
    params.simtKernelTaskParams.func = launchFunc;
    params.simtKernelTaskParams.gridDimX = 1U;
    params.simtKernelTaskParams.gridDimY = 1U;
    params.simtKernelTaskParams.gridDimZ = 1U;
    params.simtKernelTaskParams.blockDimX = 1U;
    params.simtKernelTaskParams.blockDimY = 1U;
    params.simtKernelTaskParams.blockDimZ = 1U;
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.simtKernelTaskParams.argsArray = nullptr;

    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // SIMT 任务在 Update 中被跳过：整体成功，模型不进入 FAULT
    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // 模型仍可用，Get 返回 SIMT 形态的 pending 参数
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(kernelTask, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(out.type, RT_TASK_SIMT_KERNEL);
    EXPECT_EQ(out.simtKernelTaskParams.argsType, RT_KERNEL_ARGS_ARRAY);

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

// 旧形态（args/isHostArgs/argsSize）在捕获态下的完整往返：Set 按历史语义把宿主参数块深拷贝
// 缓存为 HOST_BUFFER 形态，Get 同时给出新口径（argsType/hostBuffer）与兼容回填的旧三字段
// （args 为任务实际加载使用的 Device 地址、isHostArgs 固定 0、argsSize 取 comm.argsSize）。
// 成功路径必须在捕获态下跑：CommitKernelUpdateInfo 会解引用 taskInfo->stream 并
// dynamic_cast 成 CaptureModel。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskKernelParamsLegacyArgsFormRoundTrip)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(kernelTask);
    ASSERT_NE(taskInfo, nullptr);
    Kernel* kernel = taskInfo->u.aicTaskInfo.kernel;
    ASSERT_NE(kernel, nullptr);
    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_NON_CPU);

    TaskUpdateInfo* updateInfo = new (std::nothrow) TaskUpdateInfo();
    ASSERT_NE(updateInfo, nullptr);
    taskInfo->updateInfo = updateInfo;

    // 兼容回填所依据的 comm 值，用于断言 Get 的旧三字段口径
    void* const commArgs = taskInfo->u.aicTaskInfo.comm.args;
    const size_t commArgsSize = static_cast<size_t>(taskInfo->u.aicTaskInfo.comm.argsSize);

    char legacyArgs[16] = {0};
    rtTaskParams params;
    (void)memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    params.type = RT_TASK_KERNEL;
    params.kernelTaskParams.funcHandle = kernel;
    params.kernelTaskParams.cfg = nullptr;
    params.kernelTaskParams.numBlocks = 1U;
    // 旧形态：argsType 留 0，只填三字段
    params.kernelTaskParams.args = legacyArgs;
    params.kernelTaskParams.isHostArgs = 1U;
    params.kernelTaskParams.argsSize = sizeof(legacyArgs);

    rtError_t ret = CacheKernelTaskParams(taskInfo, &params, kernel);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(updateInfo->latestParams.isValid, 0U);
    EXPECT_EQ(updateInfo->latestParams.type, RT_TASK_KERNEL);

    const KernelTaskUpdateInfo& cached = updateInfo->latestParams.u.kernelUpdateParams;
    // 旧宿主形态被翻译为 HOST_BUFFER，且是深拷贝
    EXPECT_EQ(cached.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(cached.hostBuffer.hostArgsSize, sizeof(legacyArgs));
    EXPECT_EQ(cached.hostBuffer.placeHolderNum, 0U);
    EXPECT_EQ(cached.hostBuffer.placeHolderArray, nullptr);
    ASSERT_NE(cached.hostBuffer.hostArgs, nullptr);
    EXPECT_NE(cached.hostBuffer.hostArgs, static_cast<void*>(legacyArgs));

    updateInfo->latestParams.isValid = 1U;
    rtTaskParams out;
    (void)memset_s(&out, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = GetKernelTaskParams(taskInfo, &out);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    // 新口径
    EXPECT_EQ(out.type, RT_TASK_KERNEL);
    EXPECT_EQ(out.kernelTaskParams.argsType, RT_KERNEL_ARGS_HOST_BUFFER);
    EXPECT_EQ(out.kernelTaskParams.hostBuffer.hostArgsSize, sizeof(legacyArgs));
    EXPECT_NE(out.kernelTaskParams.hostBuffer.hostArgs, nullptr);
    // 兼容回填的旧三字段：恒为任务实际加载使用的 Device 地址，isHostArgs 固定 0
    EXPECT_EQ(out.kernelTaskParams.args, commArgs);
    EXPECT_EQ(out.kernelTaskParams.isHostArgs, 0U);
    EXPECT_EQ(out.kernelTaskParams.argsSize, commArgsSize);

    TaskUpdateInfoFree(taskInfo);
    EXPECT_EQ(taskInfo->updateInfo, nullptr);

    ReleaseModelResource(ctx, stream, model);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskInvalidParam)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* devAddr;
    ret = rtMalloc(&devAddr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtsValueWrite(devAddr, 1, 0, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t stmNum = 1;
    rtStream_t inputStreams[stmNum];
    ret = rtModelGetStreams(model, inputStreams, &stmNum);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtTask_t kernelTask = inputTasks[0];
    rtTask_t valueTask = inputTasks[1];

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(valueTask, RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE, &attrValue);
    EXPECT_EQ(ret, 107000);

    rtTaskParams params;
    ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelTaskSetParams(valueTask, &params);
    EXPECT_EQ(ret, 107000);

    ret = rtFree(devAddr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute001)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const uint8_t originalSchemMode = attrValue.schemMode;

    rtLaunchKernelAttr_t attr = {RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE, 1};
    rtKernelLaunchCfg_t cfg = {&attr, 1};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.schemMode, originalSchemMode);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute002)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_DYN_UBUF_SIZE, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const uint32_t originalDynUBufSize = attrValue.dynUBufSize;

    rtLaunchKernelAttr_t attr = {RT_LAUNCH_KERNEL_ATTR_DYN_UBUF_SIZE, 2};
    rtKernelLaunchCfg_t cfg = {&attr, 1};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_DYN_UBUF_SIZE, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.dynUBufSize, originalDynUBufSize);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute003)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_DATA_DUMP, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const uint8_t originalDataDump = attrValue.isDataDump;

    rtLaunchKernelAttr_t attr = {RT_LAUNCH_KERNEL_ATTR_DATA_DUMP, 1};
    rtKernelLaunchCfg_t cfg = {&attr, 1};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_DATA_DUMP, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.isDataDump, originalDataDump);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute004)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_TIMEOUT, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const uint32_t originalTimeout = attrValue.timeout;

    rtLaunchKernelAttr_t attr = {RT_LAUNCH_KERNEL_ATTR_TIMEOUT, 100};
    rtKernelLaunchCfg_t cfg = {&attr, 1};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_TIMEOUT, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.timeout, originalTimeout);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute005)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_TIMEOUT_US, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    const auto originalTimeoutUs = attrValue.timeoutUs;

    rtLaunchKernelAttr_t attr;
    attr.id = RT_LAUNCH_KERNEL_ATTR_TIMEOUT_US;
    attr.value.timeoutUs = {100, 0};
    rtKernelLaunchCfg_t cfg = {&attr, 1};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_TIMEOUT_US, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.timeoutUs.timeoutLow, originalTimeoutUs.timeoutLow);
    EXPECT_EQ(attrValue.timeoutUs.timeoutHigh, originalTimeoutUs.timeoutHigh);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttribute006)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtTaskParams params;
    rtError_t ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttrVal_t attrValue;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_ENGINE_TYPE, &attrValue);
    EXPECT_EQ(ret, 107000);
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_MAX, &attrValue);
    EXPECT_EQ(ret, 107000);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelKernelTaskGetAttributeEnableProfiling)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);

    rtLaunchKernelAttrVal_t attrValue = {};
    rtError_t ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_ENABLE_PROFILING, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.enableProfiling, 0U);

    rtTaskParams params = {};
    ret = rtModelTaskGetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtLaunchKernelAttr_t attr = {};
    attr.id = RT_LAUNCH_KERNEL_ATTR_ENABLE_PROFILING;
    attr.value.enableProfiling = 1U;
    rtKernelLaunchCfg_t cfg = {&attr, 1U};
    params.kernelTaskParams.cfg = &cfg;
    ret = rtModelTaskSetParams(kernelTask, &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    attrValue.enableProfiling = 0U;
    ret = rtModelKernelTaskGetAttribute(kernelTask, RT_LAUNCH_KERNEL_ATTR_ENABLE_PROFILING, &attrValue);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(attrValue.enableProfiling, 1U);

    ReleaseModelResource(ctx, stream, model);
    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdate_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetEnabled_Success)
{
    TaskInfo task = {};
    uint32_t isEnabled = 0U;
    EXPECT_EQ(rtModelTaskGetEnabled(&task, &isEnabled), RT_ERROR_NONE);
    EXPECT_EQ(isEnabled, 1U);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetEnabled_NullTask)
{
    uint32_t isEnabled = 9U;
    EXPECT_EQ(rtModelTaskGetEnabled(nullptr, &isEnabled), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(isEnabled, 9U);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetEnabled_NullOutput)
{
    TaskInfo task = {};
    EXPECT_EQ(rtModelTaskGetEnabled(&task, nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskDisable_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    const auto disableAndCheckLog = [&]() {
        TaskInfo* const taskInfo = static_cast<TaskInfo*>(inputTasks[0]);
        ASSERT_NE(taskInfo, nullptr);
        ASSERT_NE(taskInfo->stream, nullptr);
        ASSERT_NE(taskInfo->typeName, nullptr);
        CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(taskInfo->stream->Model_());
        ASSERT_NE(captureModel, nullptr);
        const tsTaskType_t originalType = taskInfo->type;
        const char* const originalName = taskInfo->typeName;
        const std::string logPrefix = "stream_id=" + std::to_string(taskInfo->stream->Id_()) +
                                      ", task_id=" + std::to_string(GetTaskId(taskInfo)) + ", task type=";
        MOCKER(CheckLogLevel).stubs().will(returnValue(1));
        ClearLastDlogRecordLine();
        ret = rtModelTaskDisable(inputTasks[0]);
        EXPECT_EQ(ret, RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
        EXPECT_TRUE(DlogRecordContains(logPrefix + originalName + "(" + std::to_string(originalType) + ")"));
#else
        EXPECT_TRUE(DlogRecordContains(logPrefix + std::to_string(originalType)));
#endif
        EXPECT_EQ(taskInfo->type, originalType);
        EXPECT_EQ(taskInfo->typeName, originalName);
        EXPECT_EQ(taskInfo->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE));
        EXPECT_EQ(captureModel->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
        EXPECT_EQ(captureModel->GetGraphUpdateInfo().updateTask.count(taskInfo), 1U);
        ClearLastDlogRecordLine();
    };
    disableAndCheckLog();

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// 执行异常状态的模型：就绪检查必须拒绝执行并返回 RT_ERROR_MODEL_EXE_FAILED。
TEST_F(CloudV2CaptureModelUpdateTest, CheckExecuteReadyRejectedWhenExecuteException)
{
    Context* const context = ((Runtime*)Runtime::Instance())->CurrentContext();
    ASSERT_NE(context, nullptr);

    CaptureModel model;
    model.context_ = context;
    model.SetExecuteExceptionFlagForAllModels(true);
    EXPECT_EQ(model.CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    model.SetExecuteExceptionFlagForAllModels(false);
    GlobalMockObject::verify();
}

// 执行异常状态的模型：更新必须被拒绝，模型状态置为 FAULT 且不再进入正常更新流程。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelUpdateRejectedWhenExecuteException)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo* const taskInfo = static_cast<TaskInfo*>(inputTasks[0]);
    ASSERT_NE(taskInfo, nullptr);
    ASSERT_NE(taskInfo->stream, nullptr);
    CaptureModel* const captureModel = dynamic_cast<CaptureModel*>(taskInfo->stream->Model_());
    ASSERT_NE(captureModel, nullptr);

    ret = rtModelTaskDisable(inputTasks[0]);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(captureModel->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);

    captureModel->SetExecuteExceptionFlagForAllModels(true);
    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_GET_EXT_ERRCODE(RT_ERROR_MODEL_UPDATE_FAILED));
    EXPECT_EQ(captureModel->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    captureModel->SetExecuteExceptionFlagForAllModels(false);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

// 解耦模型场景：流执行失败中止时推送错误消息并将流错误码写入 context 失败错误。
TEST_F(CloudV2CaptureModelUpdateTest, StreamEnterFailureAbortDecouplingModelSetsFailureError)
{
    Context* const context = ((Runtime*)Runtime::Instance())->CurrentContext();
    ASSERT_NE(context, nullptr);

    rtStream_t streamHandle = nullptr;
    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);

    CaptureModel model;
    model.context_ = context;
    model.SetSupportDecouplingEnable();
    stream->SetModel(&model);

    context->SetCtxMode(STOP_ON_FAILURE);
    stream->EnterFailureAbort();
    EXPECT_EQ(context->GetFailureError(), stream->GetError());
    EXPECT_EQ(stream->GetFailureMode(), static_cast<uint64_t>(ABORT_ON_FAILURE));

    stream->SetModel(nullptr);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

// 纯 SIMT 任务的禁用：ConvertTaskType 依 simtParamOffset 将任务归类为 RT_TASK_SIMT_KERNEL，
// 禁用白名单须覆盖该类型（回归：归类变更前 SIMT 任务按 RT_TASK_KERNEL 可禁用）。
// Disable 经 updateFlag 生效（UpdateCachedParamsToTask 对 DISABLE 任务先于类型 switch 跳过），
// 与 latestParams.type 无关，故借用 SIMT 往返用例的手法：捕获普通 kernel 任务后置
// simtParamOffset 使 IsPureSimtTask 为真即可。
TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskDisable_SimtTask_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 2;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    TaskInfo* taskInfo = RtPtrToPtr<TaskInfo*>(inputTasks[0]);
    ASSERT_NE(taskInfo, nullptr);
    taskInfo->u.aicTaskInfo.simtParamOffset = 64U;

    ret = rtModelTaskDisable(inputTasks[0]);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskDisable_failed)
{
    void* srcPtr;
    void* dstPtr;
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();
    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    ret = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtMalloc(&dstPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtMemcpyAsync(dstPtr, 64, srcPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelTaskDisable(inputTasks[0]);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = rtModelTaskDisable(inputTasks[1]);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtFree(srcPtr);
    rtFree(dstPtr);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskDefault_Success)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    void* args[] = {&ret, NULL};
    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtKernelLaunch(&function_, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtModel_t model;
    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    memset_s(&params, sizeof(rtTaskParams), 0, sizeof(rtTaskParams));
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_KERNEL);

    ret = rtModelTaskDisable(inputTasks[0]);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

void CreateEventTaskModel(
    rtStream_t& stream, rtStream_t& stream2, rtEvent_t& event, rtEvent_t& event2, rtModel_t& model)
{
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamCreate(&stream2, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtEventCreateExWithFlag(&event, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtEventCreateExWithFlag(&event2, RT_EVENT_WITH_FLAG);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    ret = rtEventRecord(event, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamWaitEvent(stream2, event);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtEventRecord(event2, stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamWaitEvent(stream, event2);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskEventParam001)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    rtStream_t stream2;
    rtEvent_t event;
    rtEvent_t event2;
    rtModel_t model;
    CreateEventTaskModel(stream, stream2, event, event2, model);

    uint32_t numStreams = 2;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(numStreams, 2);

    uint32_t numTask = 5;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[1], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // EndCapture has completed. The original event is usable, but handles
    // returned for graph tasks must reject host queries and synchronization.
    rtEventStatus_t originalStatus = RT_EVENT_INIT;
    EXPECT_EQ(rtEventQueryStatus(event, &originalStatus), RT_ERROR_NONE);
    EXPECT_EQ(rtEventSynchronize(event), RT_ERROR_NONE);
    const auto checkCaptureEvent = [](rtEvent_t captureEvent) {
        ASSERT_NE(captureEvent, nullptr);
        rtEventStatus_t status = RT_EVENT_INIT;
        rtEventWaitStatus_t waitStatus = EVENT_STATUS_NOT_READY;
        EXPECT_EQ(rtEventQueryStatus(captureEvent, &status), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(rtEventQueryWaitStatus(captureEvent, &waitStatus), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(rtEventSynchronize(captureEvent), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(rtEventSynchronizeWithTimeout(captureEvent, 1), ACL_ERROR_RT_PARAM_INVALID);
    };

    rtTaskParams params;
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_RECORD);
    checkCaptureEvent(params.eventRecordTaskParams.event);
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, 107000);

    ret = rtModelTaskGetParams(inputTasks[1], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_WAIT);
    checkCaptureEvent(params.eventWaitTaskParams.event);

    ret = rtModelTaskGetParams(inputTasks[2], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_EVENT_RESET);
    checkCaptureEvent(params.eventResetTaskParams.event);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(stream2);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtEventDestroy(event);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtEventDestroy(event2);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

void CreateValueTaskModel(rtStream_t& stream, rtModel_t& model, void* addr)
{
    rtError_t ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    ret = rtsValueWrite(addr, 1, 0, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtsValueWait(addr, 1, 0, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskGetValueParam001)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    rtModel_t model;
    void* devAddr;
    ret = rtMalloc(&devAddr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    CreateValueTaskModel(stream, model, devAddr);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WRITE);
    ret = rtModelTaskGetParams(inputTasks[1], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WAIT);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtFree(devAddr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSetValueParam001)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    rtModel_t model;
    void* addr;
    ret = rtMalloc(&addr, 1024U, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    CreateValueTaskModel(stream, model, addr);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WRITE);
    params.type = RT_TASK_VALUE_WAIT;
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelTaskGetParams(inputTasks[1], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WAIT);
    params.type = RT_TASK_VALUE_WRITE;
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtFree(addr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtCtxDestroy(ctx);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskSetValueParam002)
{
    rtContext_t ctx;
    rtError_t ret = rtCtxCreate(&ctx, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream;
    rtStream_t exeStream;
    rtModel_t model;
    void* addr;
    ret = rtMalloc(&addr, 1024U, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    CreateValueTaskModel(stream, model, addr);

    ret = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numStreams = 1;
    rtStream_t inputStreams[numStreams];
    ret = rtModelGetStreams(model, inputStreams, &numStreams);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t numTask = 3;
    rtTask_t inputTasks[numTask];
    ret = rtStreamGetTasks(inputStreams[0], inputTasks, &numTask);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtTaskParams params;
    ret = rtModelTaskGetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WRITE);
    params.type = RT_TASK_VALUE_WAIT;
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelTaskGetParams(inputTasks[1], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(params.type, RT_TASK_VALUE_WAIT);

    ret = rtModelExecute(model, exeStream, 0);
    EXPECT_NE(ret, RT_ERROR_NONE);

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // 测试update时归还sqAddr_的场景
    ret = rtModelExecute(model, exeStream, 0);
    ret = rtModelTaskSetParams(inputTasks[0], &params);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamDestroy(exeStream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ReleaseModelResource(ctx, stream, model);

    ret = rtFree(addr);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

namespace {
void FindExternalWaitTask(rtModel_t model, TaskInfo*& waitTask)
{
    uint32_t numStreams = 1U;
    rtStream_t streams[1] = {};
    ASSERT_EQ(rtModelGetStreams(model, streams, &numStreams), RT_ERROR_NONE);
    uint32_t numTasks = 0U;
    ASSERT_EQ(rtStreamGetTasks(streams[0], nullptr, &numTasks), RT_ERROR_NONE);
    std::vector<rtTask_t> tasks(numTasks);
    ASSERT_EQ(rtStreamGetTasks(streams[0], tasks.data(), &numTasks), RT_ERROR_NONE);
    for (const auto task : tasks) {
        if (static_cast<TaskInfo*>(task)->type == TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL) {
            waitTask = static_cast<TaskInfo*>(task);
        }
    }
    ASSERT_NE(waitTask, nullptr);
}
} // namespace

TEST_F(CloudV2CaptureModelUpdateTest, ExternalWaitGetReturnsLatestEventAndAllowsTimelineBothWays)
{
    constexpr uint32_t plain = RT_EVENT_DDSYNC_NS;
    constexpr uint32_t timeline = RT_EVENT_DDSYNC_NS | RT_EVENT_TIME_LINE;
    for (const uint32_t initialFlag : {plain, timeline}) {
        SCOPED_TRACE(initialFlag);
        const uint32_t replacementFlag = initialFlag == plain ? timeline : plain;
        rt_ut::ExternalWaitCaptureHandles<2> capture;
        ASSERT_EQ(rtStreamCreate(&capture.stream, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtEventCreateExWithFlag(&capture.events[0], initialFlag), RT_ERROR_NONE);
        ASSERT_EQ(rtEventCreateExWithFlag(&capture.events[1], replacementFlag), RT_ERROR_NONE);
        ASSERT_EQ(capture.Begin(), RT_ERROR_NONE);
        ASSERT_EQ(
            rtStreamWaitEventWithFlag(capture.stream, capture.events[0], 0U, RT_EVENT_WAIT_EXTERNAL), RT_ERROR_NONE);
        ASSERT_EQ(capture.End(), RT_ERROR_NONE);
        TaskInfo* waitTask = nullptr;
        ASSERT_NO_FATAL_FAILURE(FindExternalWaitTask(capture.model, waitTask));
        MOCKER_CPP_VIRTUAL(waitTask->stream->Device_(), &Device::CheckFeatureSupport)
            .stubs()
            .with(eq(TS_FEATURE_SQ_DYNAMIC_ENABLE_CQE))
            .will(returnValue(false));

        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(waitTask, &params), RT_ERROR_NONE);
        EXPECT_EQ(params.type, RT_TASK_EVENT_WAIT);
        EXPECT_EQ(params.eventWaitTaskParams.event, capture.events[0]);
        EXPECT_EQ(params.eventWaitTaskParams.eventFlag, initialFlag);
        params.eventWaitTaskParams.event = capture.events[1];
        params.eventWaitTaskParams.eventFlag = replacementFlag;
        ASSERT_EQ(rtModelTaskSetParams(waitTask, &params), RT_ERROR_NONE);
        rtTaskParams result = {};
        ASSERT_EQ(rtModelTaskGetParams(waitTask, &result), RT_ERROR_NONE);
        EXPECT_EQ(result.type, RT_TASK_EVENT_WAIT);
        EXPECT_EQ(result.eventWaitTaskParams.event, capture.events[1]);
        EXPECT_EQ(result.eventWaitTaskParams.eventFlag, params.eventWaitTaskParams.eventFlag);
        EXPECT_EQ(result.eventWaitTaskParams.waitFlag, RT_EVENT_WAIT_EXTERNAL);
        EXPECT_EQ(waitTask->u.memWaitValueTask.event, rt_ut::UnwrapOrNull<Event>(capture.events[0]));
        EXPECT_EQ(rt_ut::UnwrapOrNull<Event>(capture.events[1])->GetWaitFlag(), RT_EVENT_WAIT_EXTERNAL);
        EXPECT_EQ(result.taskGrp, nullptr);
        EXPECT_EQ(result.opInfoPtr, nullptr);
        EXPECT_EQ(result.opInfoSize, 0U);
        params.eventWaitTaskParams.event = capture.events[0];
        params.eventWaitTaskParams.eventFlag = initialFlag;
        EXPECT_EQ(rtModelTaskSetParams(waitTask, &params), ACL_ERROR_RT_PARAM_INVALID);
    }
}

namespace {
uint8_t memcpyUpdateChannel910B = 0U;

rtError_t AllocateSdmaUpdate910B(Driver*, void** address, uint64_t size, uint32_t, uint16_t, uint32_t)
{
    *address = std::malloc(size);
    return (*address == nullptr) ? RT_ERROR_MEMORY_ALLOCATION : RT_ERROR_NONE;
}

rtError_t FreeSdmaUpdate910B(Driver*, void* address)
{
    std::free(address);
    return RT_ERROR_NONE;
}

rtError_t SelectMemcpyUpdateChannel910B(Driver*, void*, void*, uint8_t* channel)
{
    *channel = memcpyUpdateChannel910B;
    return RT_ERROR_NONE;
}

rtError_t ConvertPcieUpdate910B(Driver*, uint64_t src, uint64_t, uint64_t size, DMA_ADDR* descriptor)
{
    descriptor->phyAddr.src = RtValueToPtr<void*>(src);
    descriptor->fixed_size = std::min(size, 32UL);
    return RT_ERROR_NONE;
}

rtError_t UploadSdmaUpdate910B(
    void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind, Stream*, uint64_t* realSize,
    const std::shared_ptr<void>& guard, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*, MemcpyCaptureArgs*)
{
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(destMax, size);
    EXPECT_EQ(guard, nullptr);
    const errno_t ret = memcpy_s(dst, destMax, src, size);
    if (ret != EOK) {
        return RT_ERROR_SEC_HANDLE;
    }
    *realSize = size;
    return RT_ERROR_NONE;
}
} // namespace

class SdmaMemcpyUpdate910BTest : public CloudV2CaptureModelUpdateTest {
protected:
    void SetUp() override
    {
        CloudV2CaptureModelUpdateTest::SetUp();
        memcpyUpdateChannel910B = 0U;
        ASSERT_EQ(rtStreamCreate(&streamHandle_, 0), RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);
        model_ = std::make_unique<CaptureModel>();
        model_->context_ = stream_->Context_();
        model_->executedTimesSvm_ = &executedTimesSvm_;
        stream_->SetModel(model_.get());
        task_.stream = stream_;
        task_.type = TS_TASK_TYPE_MEMCPY;
        task_.sqeNum = 1U;
        task_.updateInfo = &update_;
        auto& memcpyInfo = task_.u.memcpyAsyncTaskInfo;
        memcpyInfo.memcpyCaptureInfo = &capture_;
        memcpyInfo.isFirstUserTask = true;
        memcpyInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);
        memcpyInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
        memcpyInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
        memcpyInfo.src = oldSrc_;
        memcpyInfo.destPtr = oldDst_;
        memcpyInfo.size = sizeof(oldSrc_);
        memcpyInfo.d2dOffsetFlag = true;
        memcpyInfo.srcOffset = 9U;
        memcpyInfo.dstOffset = 17U;
        const rtMemcpyKind kind = RT_MEMCPY_KIND_DEVICE_TO_DEVICE;
        capture_.originalParams = {oldDst_, oldSrc_, sizeof(oldSrc_), kind};
        capture_.originalSrcAttributes.location.type = RT_MEMORY_LOC_DEVICE;
        capture_.originalDstAttributes.location.type = RT_MEMORY_LOC_DEVICE;
        capture_.singleMaxSize = sizeof(oldSrc_);
        capture_.splitTasks.push_back(&task_);
        update_.latestParams.type = RT_TASK_MEMCPY;
        update_.latestParams.isValid = 1U;
        update_.latestParams.u.memcpyUpdateParams = {newDst_, newSrc_, 60U, kind};
        hostSqe_.memcpyAsyncSqe.header.type = RT_STARS_SQE_TYPE_SDMA;
        hostSqe_.memcpyAsyncSqe.header.wr_cqe = 1U;
        hostSqe_.memcpyAsyncSqe.header.post_p = 1U;
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
            .stubs()
            .with(eq(0U))
            .will(returnValue(reinterpret_cast<uint8_t*>(&hostSqe_)));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
            .stubs()
            .with(eq(0U))
            .will(returnValue(static_cast<void*>(&deviceSqe_)));
        MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::GetTransWayByAddr)
            .stubs()
            .will(invoke(SelectMemcpyUpdateChannel910B));
        MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemAlloc)
            .stubs()
            .will(invoke(AllocateSdmaUpdate910B));
        MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::HostMemFree)
            .stubs()
            .will(invoke(FreeSdmaUpdate910B));
    }

    void TearDown() override
    {
        while (!update_.updateQueue.empty()) {
            ReleaseMemcpyUpdateDma(&task_, &update_.updateQueue.front().memcpyInfo.dmaAddr);
            update_.updateQueue.pop();
        }
        while (!childUpdate_.updateQueue.empty()) {
            ReleaseMemcpyUpdateDma(&child_, &childUpdate_.updateQueue.front().memcpyInfo.dmaAddr);
            childUpdate_.updateQueue.pop();
        }
        ReleaseMemcpyUpdateDma(&task_, &task_.u.memcpyAsyncTaskInfo.dmaAddr);
        ReleaseMemcpyUpdateDma(&child_, &child_.u.memcpyAsyncTaskInfo.dmaAddr);
        stream_->SetModel(nullptr);
        model_->streams_.clear();
        model_->executedTimesSvm_ = nullptr;
        model_.reset();
        EXPECT_EQ(rtStreamDestroy(streamHandle_), RT_ERROR_NONE);
        CloudV2CaptureModelUpdateTest::TearDown();
    }

    void EnableMemsetCapture()
    {
        capture_.type = RT_TASK_MEMSET;
        task_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;
        auto queryDevice = +[](Driver*, const void*, rtPtrAttributes_t* attr) -> rtError_t {
            *attr = {};
            attr->location.type = RT_MEMORY_LOC_DEVICE;
            return RT_ERROR_NONE;
        };
        MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(queryDevice));
    }

    rtError_t SetMemsetParams(int32_t value, size_t count)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {newDst_, value, count, 1U};
        return CacheMemsetTaskParams(task_, params);
    }

    void AddChildSlot()
    {
        task_.u.memcpyAsyncTaskInfo.size = 40U;
        task_.u.memcpyAsyncTaskInfo.copySize = 40U;
        child_ = task_;
        child_.id = 2U;
        child_.pos = 1U;
        child_.updateInfo = &childUpdate_;
        child_.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
        child_.u.memcpyAsyncTaskInfo.isFirstUserTask = false;
        child_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = nullptr;
        child_.u.memcpyAsyncTaskInfo.src = oldSrc_ + 40U;
        child_.u.memcpyAsyncTaskInfo.destPtr = oldDst_ + 40U;
        child_.u.memcpyAsyncTaskInfo.size = 40U;
        childUpdate_.latestParams.type = RT_TASK_MEMCPY;
        capture_.singleMaxSize = 40U;
        capture_.originalParams.count = 80U;
        capture_.splitTasks.push_back(&child_);
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
            .stubs()
            .with(eq(1U))
            .will(returnValue(reinterpret_cast<uint8_t*>(&childHostSqe_)));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
            .stubs()
            .with(eq(1U))
            .will(returnValue(static_cast<void*>(&childDeviceSqe_)));
    }

    rtStream_t streamHandle_ = nullptr;
    Stream* stream_ = nullptr;
    std::unique_ptr<CaptureModel> model_;
    uint64_t executedTimesSvm_ = 0ULL;
    TaskInfo task_ = {};
    TaskInfo child_ = {};
    TaskUpdateInfo update_ = {};
    TaskUpdateInfo childUpdate_ = {};
    MemcpyCaptureInfo capture_ = {};
    rtStarsSqe_t hostSqe_ = {};
    rtStarsSqe_t deviceSqe_ = {};
    rtStarsSqe_t childHostSqe_ = {};
    rtStarsSqe_t childDeviceSqe_ = {};
    char oldSrc_[100] = {};
    char oldDst_[100] = {};
    char newSrc_[100] = {};
    char newDst_[100] = {};
};

TEST_F(SdmaMemcpyUpdate910BTest, MemsetPrepareCopiesFromNewHostSeedThenNewDeviceDestination)
{
    AddChildSlot();
    TaskInfo last = child_;
    TaskUpdateInfo lastUpdate = {};
    last.id = 3U;
    last.pos = 2U;
    last.updateInfo = &lastUpdate;
    capture_.splitTasks.push_back(&last);
    rtStarsSqe_t lastHostSqe = {};
    rtStarsSqe_t lastDeviceSqe = {};
    MOCKER_CPP(&Stream::GetHostSqeAddrByPos)
        .stubs()
        .with(eq(2U))
        .will(returnValue(reinterpret_cast<uint8_t*>(&lastHostSqe)));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos)
        .stubs()
        .with(eq(2U))
        .will(returnValue(static_cast<void*>(&lastDeviceSqe)));
    ScopeGuard releaseLast([&]() { ReleaseMemcpyUpdateDma(&last, &last.u.memcpyAsyncTaskInfo.dmaAddr); });
    Driver* const driver = stream_->Device_()->Driver_();
    static uint64_t shortCopyDst;
    shortCopyDst = 0U;
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr)
        .stubs()
        .will(invoke(+[](Driver*, uint64_t src, uint64_t dst, uint64_t size, DMA_ADDR* dma) {
            dma->phyAddr.src = RtValueToPtr<void*>(src);
            dma->fixed_size = dst == shortCopyDst ? std::min(size, 32UL) : size;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(returnValue(RT_ERROR_NONE));
    EnableMemsetCapture();
    std::vector<std::shared_ptr<void>> guards = {std::make_shared<int>(0)};
    task_.u.memcpyAsyncTaskInfo.guardMemVec = &guards;
    ScopeGuard restoreGuard([this]() { task_.u.memcpyAsyncTaskInfo.guardMemVec = nullptr; });
    const size_t block = capture_.singleMaxSize;
    for (const size_t count : {block + 2U, size_t{1}, size_t{0}, 2U * block + 3U}) {
        ASSERT_EQ(SetMemsetParams(0x1ab, count), RT_ERROR_NONE);
        EXPECT_TRUE(update_.updateQueue.empty());
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        ASSERT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
        ASSERT_EQ(srcs.size(), 3U);
        rtTaskParams queried = {};
        ASSERT_EQ(GetMemsetTaskParams(&task_, &queried), RT_ERROR_NONE);
        EXPECT_EQ(queried.memsetTaskParams.devPtr, newDst_);
        EXPECT_EQ(queried.memsetTaskParams.value, 0x1ab);
        EXPECT_EQ(queried.memsetTaskParams.count, count);
        EXPECT_EQ(queried.memsetTaskParams.elementSize, 1U);
        const auto& head = update_.updateQueue.front().memcpyInfo;
        EXPECT_EQ(head.count, std::min(count, block));
        EXPECT_EQ(head.dst, newDst_);
        if (count != 0U) {
            ASSERT_NE(head.memsetSource, nullptr);
            EXPECT_EQ(head.memsetSource.get(), head.src);
            ASSERT_NE(head.src, nullptr);
            EXPECT_EQ(static_cast<uint8_t*>(head.src)[head.count - 1U], 0xabU);
        } else {
            EXPECT_EQ(head.memsetSource, nullptr);
            EXPECT_EQ(head.src, nullptr);
            EXPECT_FALSE(head.copyType.has_value());
            EXPECT_EQ(head.dmaAddr.phyAddr.src, nullptr);
        }
        const auto& tail = childUpdate_.updateQueue.front().memcpyInfo;
        EXPECT_EQ(tail.memsetSource, nullptr);
        EXPECT_EQ(tail.src, newDst_);
        EXPECT_EQ(tail.dst, newDst_ + head.count);
        if (count > block) {
            EXPECT_EQ(tail.count, std::min(count - block, block));
        } else {
            EXPECT_EQ(tail.count, 0U);
            EXPECT_FALSE(tail.copyType.has_value());
            EXPECT_EQ(tail.dmaAddr.phyAddr.src, nullptr);
        }
        const auto& lastCopy = lastUpdate.updateQueue.front().memcpyInfo;
        EXPECT_EQ(lastCopy.memsetSource, nullptr);
        if (count > 2U * block) {
            EXPECT_EQ(lastCopy.src, newDst_);
            EXPECT_EQ(lastCopy.dst, newDst_ + 2U * block);
            EXPECT_EQ(lastCopy.count, count - 2U * block);
        } else {
            EXPECT_EQ(lastCopy.count, 0U);
        }
        PopCompletedUpdateItems(&task_, 1U);
        EXPECT_TRUE(childUpdate_.updateQueue.empty());
        if (count != 0U) {
            EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_HOST_TO_DEVICE);
            EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_H2D);
            EXPECT_TRUE(NeedUpdateMemcpyTaskInfoForSnapshot(&task_));
        } else {
            EXPECT_FALSE(NeedUpdateMemcpyTaskInfoForSnapshot(&task_));
            EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_HOST_TO_DEVICE);
            EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_DEVICE_TO_DEVICE);
        }
        if (count > block) {
            EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.copyKind, RT_MEMCPY_DEVICE_TO_DEVICE);
            EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_D2D_SDMA);
        }
    }

    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    // A short first D2D transfer advances only the destination of the next fragment.
    memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    shortCopyDst = RtPtrToValue(newDst_ + block);
    ASSERT_EQ(SetMemsetParams(0x5a, 2U * block), RT_ERROR_NONE);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(childUpdate_.updateQueue.front().memcpyInfo.count, 32U);
    const auto& lastCopy = lastUpdate.updateQueue.front().memcpyInfo;
    EXPECT_EQ(lastCopy.src, newDst_);
    EXPECT_EQ(lastCopy.dst, newDst_ + block + 32U);
    EXPECT_EQ(lastCopy.count, block - 32U);
    PopCompletedUpdateItems(&task_, 1U);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetPrepareRetainsEachSourceUntilItsLaunchIsReplaced)
{
    EnableMemsetCapture();
    std::vector<std::shared_ptr<void>> guards = {std::make_shared<int>(0)};
    task_.u.memcpyAsyncTaskInfo.guardMemVec = &guards;
    ScopeGuard restore([this]() { task_.u.memcpyAsyncTaskInfo.guardMemVec = nullptr; });
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).stubs().will(invoke(ConvertPcieUpdate910B));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(returnValue(RT_ERROR_NONE));

    std::weak_ptr<void> owners[2];
    std::weak_ptr<void> sqes[2];
    for (uint32_t i = 0U; i < 3U; ++i) {
        model_->GetGraphUpdateInfo().launchCnt = i;
        ASSERT_EQ(SetMemsetParams(static_cast<int32_t>(i + 1U), i == 2U ? 0U : 1U), RT_ERROR_NONE);
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        ASSERT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
        ASSERT_EQ(srcs.size(), 1U);
        const auto& item = update_.updateQueue.back();
        EXPECT_EQ(srcs.front(), item.hostSqeBuffer.get());
        if (i < 2U) {
            ASSERT_NE(item.memcpyInfo.memsetSource, nullptr);
            owners[i] = item.memcpyInfo.memsetSource;
            sqes[i] = item.hostSqeBuffer;
        }
    }
    for (uint32_t i = 0U; i < 2U; ++i) {
        PopCompletedUpdateItems(&task_, i + 1U);
        EXPECT_TRUE(sqes[i].expired());
        ASSERT_FALSE(owners[i].expired());
        ASSERT_EQ(guards.size(), 1U);
        ASSERT_NE(guards.front(), nullptr);
        EXPECT_EQ(guards.front().get(), task_.u.memcpyAsyncTaskInfo.src);
        EXPECT_EQ(*static_cast<uint8_t*>(guards.front().get()), i + 1U);
    }
    EXPECT_TRUE(owners[0].expired());
    PopCompletedUpdateItems(&task_, 3U);
    EXPECT_TRUE(owners[1].expired());
    EXPECT_EQ(guards.front(), nullptr);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetSetParamsReplacesPendingSourceBeforeLaunch)
{
    EnableMemsetCapture();
    ASSERT_EQ(SetMemsetParams(0x1ab, sizeof(newDst_)), RT_ERROR_NONE);
    std::weak_ptr<void> first = capture_.pendingMemsetSource;
    ASSERT_FALSE(first.expired());
    EXPECT_EQ(static_cast<uint8_t*>(capture_.pendingMemsetSource.get())[sizeof(newDst_) - 1U], 0xabU);
    ASSERT_EQ(SetMemsetParams(0xcd, 1U), RT_ERROR_NONE);
    EXPECT_TRUE(first.expired());
    std::weak_ptr<void> second = capture_.pendingMemsetSource;
    ASSERT_FALSE(second.expired());
    EXPECT_EQ(*static_cast<uint8_t*>(capture_.pendingMemsetSource.get()), 0xcdU);
    MOCKER(CreateMemsetHostBuffer).expects(once()).will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    EXPECT_EQ(SetMemsetParams(0xee, 2U), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(second.lock(), capture_.pendingMemsetSource);
    const auto& cached = update_.latestParams.u.memsetUpdateParams;
    EXPECT_EQ(cached.devPtr, newDst_);
    EXPECT_EQ(cached.count, 1U);
    EXPECT_EQ(cached.value, 0xcd);
    ASSERT_EQ(SetMemsetParams(0, 0U), RT_ERROR_NONE);
    EXPECT_TRUE(second.expired());
    EXPECT_EQ(capture_.pendingMemsetSource, nullptr);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetPrepareRejectsCountBeyondCapturedSlots)
{
    AddChildSlot();
    EnableMemsetCapture();
    ASSERT_EQ(SetMemsetParams(0x5A, 2U * capture_.singleMaxSize + 1U), RT_ERROR_NONE);
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr)
        .expects(once())
        .will(invoke(+[](Driver*, uint64_t src, uint64_t, uint64_t size, DMA_ADDR* dma) {
            dma->phyAddr.src = RtValueToPtr<void*>(src);
            dma->fixed_size = size;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(returnValue(RT_ERROR_NONE));

    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    std::weak_ptr<void> source = capture_.pendingMemsetSource;
    EXPECT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(update_.updateQueue.size(), 1U);
    ASSERT_EQ(childUpdate_.updateQueue.size(), 1U);
    EXPECT_FALSE(source.expired());
    EXPECT_EQ(update_.updateQueue.front().memcpyInfo.memsetSource, source.lock());
    EXPECT_EQ(childUpdate_.updateQueue.front().memcpyInfo.memsetSource, nullptr);
    EXPECT_EQ(dsts.size(), 2U);
    EXPECT_EQ(srcs.size(), 2U);
    EXPECT_EQ(sizes.size(), 2U);
    TaskInfo pending = task_;
    pending.updateInfo = new TaskUpdateInfo{};
    pending.updateInfo->updateQueue.swap(update_.updateQueue);
    TaskUpdateInfoFree(&pending);
    EXPECT_TRUE(source.expired());
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetPrepareStopsWhenHeadH2DFails)
{
    AddChildSlot();
    EnableMemsetCapture();
    ASSERT_EQ(SetMemsetParams(0x5A, 64U), RT_ERROR_NONE);
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));

    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(update_.updateQueue.empty());
    EXPECT_TRUE(childUpdate_.updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdate910BTest, SplitFragmentsUseTheirOwnStreamsWhenConstructingUpdateSqes)
{
    AddChildSlot();
    rtStream_t childStreamHandle = nullptr;
    ASSERT_EQ(rtStreamCreate(&childStreamHandle, 0), RT_ERROR_NONE);
    ScopeGuard releaseStream([this, childStreamHandle]() {
        child_.stream = stream_;
        EXPECT_EQ(rtStreamDestroy(childStreamHandle), RT_ERROR_NONE);
    });
    Stream* const childStream = rt_ut::UnwrapOrNull<Stream>(childStreamHandle);
    ASSERT_NE(childStream, nullptr);
    ASSERT_NE(childStream->Id_(), stream_->Id_());
    child_.stream = childStream;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 2U);
    EXPECT_EQ(dsts[0], &deviceSqe_);
    EXPECT_EQ(dsts[1], &childDeviceSqe_);
    EXPECT_EQ(static_cast<rtStarsSqe_t*>(srcs[0])->memcpyAsyncSqe.header.rt_stream_id, stream_->Id_());
    EXPECT_EQ(static_cast<rtStarsSqe_t*>(srcs[1])->memcpyAsyncSqe.header.rt_stream_id, childStream->Id_());
    EXPECT_EQ(std::memcmp(&hostSqe_, srcs[0], sizeof(hostSqe_)), 0);
    EXPECT_EQ(std::memcmp(&childHostSqe_, srcs[1], sizeof(childHostSqe_)), 0);
}

TEST_F(SdmaMemcpyUpdate910BTest, AddressModeTranslatesSqeAddressesAndCompletionKeepsUserAddresses)
{
    task_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_ADDR_DEVICE_TO_DEVICE;
    uint64_t srcAddress = RtPtrToValue(newSrc_) + 0x1000U;
    uint64_t dstAddress = RtPtrToValue(newDst_) + 0x2000U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(newSrc_)), outBoundP(&srcAddress, sizeof(srcAddress)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(mockcpp::any(), eq(RtPtrToValue(newDst_)), outBoundP(&dstAddress, sizeof(dstAddress)))
        .will(returnValue(RT_ERROR_NONE));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    auto& sqe = static_cast<rtStarsSqe_t*>(srcs[0])->memcpyAsyncSqe;
    EXPECT_EQ(CombineTo64Bit(sqe.src_addr_high, sqe.src_addr_low), srcAddress);
    EXPECT_EQ(CombineTo64Bit(sqe.dst_addr_high, sqe.dst_addr_low), dstAddress);
    EXPECT_EQ(sqe.length, 60U);
    EXPECT_EQ(sqe.header.pre_p, 1U);
    EXPECT_EQ(sqe.srcOffsetLow, 0U);
    EXPECT_EQ(sqe.dstOffsetLow, 0U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.destPtr, oldDst_);
    EXPECT_EQ(hostSqe_.memcpyAsyncSqe.length, 60U);
    EXPECT_EQ(std::memcmp(&hostSqe_, srcs[0], sizeof(hostSqe_)), 0);
    EXPECT_EQ(update_.latestParams.u.memcpyUpdateParams.src, newSrc_);
    PopCompletedUpdateItems(&task_, 1U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.destPtr, newDst_);
    EXPECT_TRUE(update_.updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdate910BTest, TranslationFailuresLeaveTemplatesAndMetadataUnchanged)
{
    task_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_ADDR_DEVICE_TO_DEVICE;
    uint64_t address = 0x1000U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .stubs()
        .with(mockcpp::any(), eq(RtPtrToValue(newSrc_)), outBoundP(&address, sizeof(address)))
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate)
        .stubs()
        .with(mockcpp::any(), eq(RtPtrToValue(newDst_)), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_DRV_ERR);
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(update_.updateQueue.empty());
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
    EXPECT_EQ(hostSqe_.memcpyAsyncSqe.length, 0U);
}

TEST_F(SdmaMemcpyUpdate910BTest, UploadBufferIsOwnedByTheQueuedUpdate)
{
    update_.latestParams.u.memcpyUpdateParams.count = 0U;
    MOCKER(MemcopyAsync).expects(once()).will(invoke(UploadSdmaUpdate910B));
    model_->GetGraphUpdateInfo().updateTask.insert(&task_);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(stream_), RT_ERROR_NONE);
    EXPECT_EQ(std::memcmp(&hostSqe_, &deviceSqe_, sizeof(hostSqe_)), 0);
    EXPECT_EQ(deviceSqe_.memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(update_.updateQueue.size(), 1U);
    EXPECT_NE(update_.updateQueue.front().hostSqeBuffer, nullptr);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
}

TEST_F(SdmaMemcpyUpdate910BTest, CountExceedingSlotCapacityFailsAfterFillingTheAvailableSlot)
{
    update_.latestParams.u.memcpyUpdateParams.count = capture_.singleMaxSize + 1U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate).expects(never());
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(srcs.size(), 1U);
    ASSERT_EQ(update_.updateQueue.size(), 1U);
    EXPECT_EQ(update_.updateQueue.front().memcpyInfo.count, capture_.singleMaxSize);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.size, sizeof(oldSrc_));
}

TEST_F(SdmaMemcpyUpdate910BTest, EmptyFragmentUsesPlaceholderAndCanRestoreSdma)
{
    update_.latestParams.u.memcpyUpdateParams.count = 0U;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemAddressTranslate).expects(never());
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 1U);
    auto* sqe = static_cast<rtStarsSqe_t*>(srcs[0]);
    EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    update_.latestParams.u.memcpyUpdateParams.count = 60U;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    auto* restored = static_cast<rtStarsSqe_t*>(srcs.back());
    EXPECT_EQ(restored->memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    EXPECT_EQ(restored->memcpyAsyncSqe.length, 60U);
}

TEST_F(SdmaMemcpyUpdate910BTest, PcieUpdateConvertsDescriptorsWithoutUserVaCapability)
{
    AddChildSlot();
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).expects(exactly(2)).will(invoke(ConvertPcieUpdate910B));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    EXPECT_FALSE(
        stream_->Device_()->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_TASK_PCIE_DMA_ASYNC_WITH_USER_VA));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(srcs.size(), 2U);
    EXPECT_EQ(static_cast<rtStarsSqe_t*>(srcs[0])->pcieDmaSqe.header.type, RT_STARS_SQE_TYPE_PCIE_DMA);
    EXPECT_EQ(update_.updateQueue.front().memcpyInfo.count, 32U);
    EXPECT_EQ(childUpdate_.updateQueue.front().memcpyInfo.count, 28U);
    EXPECT_EQ(childUpdate_.updateQueue.front().memcpyInfo.src, newSrc_ + 32U);
    EXPECT_EQ(childUpdate_.updateQueue.front().memcpyInfo.dst, newDst_ + 32U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
    PopCompletedUpdateItems(&task_, 1U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.size, 32U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 28U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, newSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, newSrc_ + 32U);
    EXPECT_TRUE(update_.updateQueue.empty());
    EXPECT_TRUE(childUpdate_.updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdate910BTest, DriverConversionCapacityCanExhaustCapturedSlots)
{
    AddChildSlot();
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    child_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
    update_.latestParams.u.memcpyUpdateParams.count = 70U;
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).expects(exactly(2)).will(invoke(ConvertPcieUpdate910B));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    ASSERT_EQ(srcs.size(), 2U);
    EXPECT_EQ(update_.updateQueue.front().memcpyInfo.count, 32U);
    EXPECT_EQ(childUpdate_.updateQueue.front().memcpyInfo.count, 32U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, oldSrc_ + 40U);
}

TEST_F(SdmaMemcpyUpdate910BTest, ChildCqeRefreshesItsOwnAddressesBeforeParentCompletion)
{
    AddChildSlot();
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    uint64_t executedTimes = 0U;
    auto* const executedTimesOutput = outBoundP(static_cast<void*>(&executedTimes), sizeof(executedTimes));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemCopySync)
        .expects(once())
        .with(executedTimesOutput, mockcpp::any(), mockcpp::any(), mockcpp::any(), eq(RT_MEMCPY_DEVICE_TO_HOST))
        .will(returnValue(RT_ERROR_NONE));
    PopTaskUpdateItemsOnCqe(&child_);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, newSrc_ + 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.destPtr, newDst_ + 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 20U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
    EXPECT_TRUE(childUpdate_.updateQueue.empty());
    EXPECT_EQ(update_.updateQueue.size(), 1U);
    PopCompletedUpdateItems(&task_, 1U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_TRUE(update_.updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdate910BTest, PendingUpdateCleanupReleasesDmaAfterAnEarlierDestroyFailure)
{
    DMA_ADDR descriptor = {};
    descriptor.phyAddr.src = newSrc_;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemDestroyAddr)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_DRV_ERR))
        .then(returnValue(RT_ERROR_NONE));
    ReleaseMemcpyUpdateDma(&task_, &descriptor);
    EXPECT_EQ(descriptor.phyAddr.src, newSrc_);
    TaskInfo pendingTask = task_;
    pendingTask.updateInfo = new TaskUpdateInfo{};
    pendingTask.updateInfo->latestParams.type = RT_TASK_MEMCPY;
    ScopeGuard releaseUpdate([&pendingTask]() { TaskUpdateInfoFree(&pendingTask); });
    TaskUpdateItem item = {};
    item.memcpyInfo.dmaAddr = descriptor;
    descriptor = {};
    item.hostSqeBuffer = std::make_shared<rtStarsSqe_t>();
    std::weak_ptr<void> buffer = item.hostSqeBuffer;
    ASSERT_EQ(EnqueueTaskUpdate(&pendingTask, item), RT_ERROR_NONE);
    item.memcpyInfo.dmaAddr = {};
    item.hostSqeBuffer.reset();
    TaskUpdateInfoFree(&pendingTask);
    EXPECT_EQ(pendingTask.updateInfo, nullptr);
    EXPECT_TRUE(buffer.expired());
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
}

TEST_F(SdmaMemcpyUpdate910BTest, OnlineUbMemcpyIsRejectedWithoutGeneratingSqeCopies)
{
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_TRUE(update_.updateQueue.empty());
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, oldSrc_);
}

#define ARGS_RECLAIM_TEST_CLASS ModelTaskArgsDirectReclaim910BTest
#define ARGS_RECLAIM_TEST_BASE CloudV2CaptureModelUpdateTest
#include "../../rt_utest_model_task_args_direct_reclaim.hpp"
#undef ARGS_RECLAIM_TEST_BASE
#undef ARGS_RECLAIM_TEST_CLASS

TEST_F(CloudV2CaptureModelUpdateTest, UpdateItemsRetireByLaunchWithoutCqe)
{
    TaskInfo task = {};
    TaskUpdateInfo updates = {};
    task.type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;
    task.updateInfo = &updates;
    for (uint32_t launch = 1U; launch <= 2U; ++launch) {
        TaskUpdateItem item = {};
        item.launchNo = launch;
        updates.updateQueue.push(item);
    }
    PopCompletedUpdateItems(&task, 0U);
    ASSERT_EQ(updates.updateQueue.size(), 2U);
    PopCompletedUpdateItems(&task, 1U);
    ASSERT_EQ(updates.updateQueue.size(), 1U);
    EXPECT_EQ(updates.updateQueue.front().launchNo, 2U);
    PopCompletedUpdateItems(&task, 2U);
    EXPECT_TRUE(updates.updateQueue.empty());
}

TEST_F(CloudV2CaptureModelUpdateTest, DynamicKernelPrepareAndCompleteDeviceArguments)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);
    TaskInfo* task = static_cast<TaskInfo*>(kernelTask);
    task->u.aicTaskInfo.kernel->SetMixType(NO_MIX);
    const auto original = task->u.aicTaskInfo;
    uint32_t deviceValue = 22U;
    TaskUpdateParams params = {};
    params.type = RT_TASK_KERNEL;
    params.u.kernelUpdateParams.kernel = original.kernel;
    params.u.kernelUpdateParams.numBlocks = 1U;
    params.u.kernelUpdateParams.argsType = RT_KERNEL_ARGS_DEVICE_BUFFER;
    params.u.kernelUpdateParams.deviceBuffer.deviceArgs = &deviceValue;
    params.u.kernelUpdateParams.deviceBuffer.deviceArgsSize = sizeof(deviceValue);
    TaskUpdateItem item = {};
    item.launchNo = 1U;
    TaskInfo temporaryTask = {};
    ASSERT_EQ(PrepareDynamicKernelUpdate(task, params, item, temporaryTask), RT_ERROR_NONE);
    EXPECT_EQ(item.u.kernelInfo.args, &deviceValue);
    EXPECT_EQ(item.u.kernelInfo.argsSize, sizeof(deviceValue));
    EXPECT_EQ(task->u.aicTaskInfo.comm.args, original.comm.args);
    EXPECT_EQ(task->u.aicTaskInfo.comm.argHandle, original.comm.argHandle);
    TaskUpdateInfo updates = {};
    TaskUpdateInfo* savedUpdates = task->updateInfo;
    task->updateInfo = &updates;
    updates.updateQueue.push(item);
    PopCompletedUpdateItems(task, 0U);
    EXPECT_EQ(updates.updateQueue.size(), 1U);
    PopCompletedUpdateItems(task, 1U);
    EXPECT_TRUE(updates.updateQueue.empty());
    EXPECT_EQ(task->u.aicTaskInfo.comm.args, &deviceValue);
    EXPECT_EQ(task->u.aicTaskInfo.comm.argsSize, sizeof(deviceValue));
    PopCompletedUpdateItems(task, 1U);
    EXPECT_EQ(deviceValue, 22U);
    task->updateInfo = savedUpdates;
    ReleaseModelResource(ctx, stream, model);
}

TEST_F(CloudV2CaptureModelUpdateTest, DynamicKernelFaultReportsUpdatedKernel)
{
    rtContext_t ctx;
    rtStream_t stream;
    rtModel_t model;
    rtTask_t kernelTask = nullptr;
    CreateKernelTaskModel(ctx, stream, model, function_, kernelTask);
    TaskInfo* task = static_cast<TaskInfo*>(kernelTask);
    const auto original = task->u.aicTaskInfo;
    Kernel updatedKernel("updated_fault_kernel", 0ULL, original.kernel->Program_(), RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    MOCKER_CPP(&Kernel::GetFunctionDevAddr).stubs().will(returnValue(RT_ERROR_NONE));
    TaskUpdateInfo updates = {};
    TaskUpdateInfo* savedUpdates = task->updateInfo;
    task->updateInfo = &updates;
    TaskUpdateItem item = {};
    item.launchNo = 1U;
    item.u.kernelInfo.kernel = &updatedKernel;
    item.u.kernelInfo.numBlocks = 1U;
    updates.updateQueue.push(item);

    TaskInfo endGraph = {};
    endGraph.stream = task->stream;
    endGraph.u.endGraphNotifyWaitTask.endGraphModel = task->stream->Model_();
    endGraph.u.endGraphNotifyWaitTask.launchNo = 1U;
    MOCKER(GetTaskInfo).stubs().will(returnValue(task));
    rtStarsCqeSwStatus_t status = {};
    TaskInfo* faultTask = GetRealReportFaultTaskForEndGraphNotifyWaitTask(&endGraph, &status.value);
    EXPECT_EQ(faultTask, task);
    EXPECT_TRUE(updates.updateQueue.empty());
    EXPECT_EQ(task->u.aicTaskInfo.kernel, &updatedKernel);
    EXPECT_EQ(task->u.aicTaskInfo.kernel->Name_(), "updated_fault_kernel");

    // Observe the real diagnostic message; no kernel error printer is mocked.
    testing::internal::CaptureStdout();
    PrintErrorInfoForDavinciTask(task, task->stream->Device_()->Id_());
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_NE(output.find("fault kernel_name=updated_fault_kernel"), std::string::npos);
    task->updateInfo = savedUpdates;
    // The old handle was retired by the real fault lookup; retain only non-resource metadata.
    task->u.aicTaskInfo.kernel = original.kernel;
    ReleaseModelResource(ctx, stream, model);
}

class DynamicKernelCoverageTest : public CloudV2CaptureModelUpdateTest {
protected:
    void SetUp() override
    {
        CloudV2CaptureModelUpdateTest::SetUp();
        CreateKernelTaskModel(ctx_, stream_, modelHandle_, function_, taskHandle_);
        // The capture helper stubs memcpy_s; updates must copy the actual SQE bytes.
        MOCKER(memcpy_s).reset();
        task_ = static_cast<TaskInfo*>(taskHandle_);
        model_ = static_cast<CaptureModel*>(task_->stream->Model_());
        task_->u.aicTaskInfo.kernel->SetMixType(NO_MIX);
        savedUpdates_ = task_->updateInfo;
        task_->updateInfo = &updates_;
        auto& params = updates_.latestParams;
        params.type = RT_TASK_KERNEL;
        params.isValid = 1U;
        params.u.kernelUpdateParams.kernel = task_->u.aicTaskInfo.kernel;
        params.u.kernelUpdateParams.numBlocks = 1U;
        params.u.kernelUpdateParams.argsType = RT_KERNEL_ARGS_DEVICE_BUFFER;
        params.u.kernelUpdateParams.deviceBuffer.deviceArgs = &value_;
        params.u.kernelUpdateParams.deviceBuffer.deviceArgsSize = sizeof(value_);
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos).stubs().will(returnValue(reinterpret_cast<uint8_t*>(&streamSqe_)));
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(&deviceSqe_)));
    }
    void TearDown() override
    {
        while (!updates_.updateQueue.empty()) {
            ReleaseKernelUpdateItem(task_, updates_.updateQueue.front());
            updates_.updateQueue.pop();
        }
        task_->updateInfo = savedUpdates_;
        MOCKER(memcpy_s).reset();
        ReleaseModelResource(ctx_, stream_, modelHandle_);
        CloudV2CaptureModelUpdateTest::TearDown();
    }
    rtContext_t ctx_ = nullptr;
    rtStream_t stream_ = nullptr;
    rtModel_t modelHandle_ = nullptr;
    rtTask_t taskHandle_ = nullptr;
    TaskInfo* task_ = nullptr;
    CaptureModel* model_ = nullptr;
    TaskUpdateInfo updates_ = {};
    TaskUpdateInfo* savedUpdates_ = nullptr;
    uint32_t value_ = 22U;
    rtStarsSqe_t streamSqe_ = {};
    rtStarsSqe_t deviceSqe_ = {};
};

TEST_F(DynamicKernelCoverageTest, ModelPreparationQueuesNewArgumentsAndOwnsSqeBuffer)
{
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    const auto original = task_->u.aicTaskInfo;
    EXPECT_EQ(model_->PrepareKernelTaskUpdateInfo(task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(updates_.updateQueue.size(), 1U);
    EXPECT_EQ(updates_.updateQueue.front().u.kernelInfo.args, &value_);
    EXPECT_EQ(updates_.updateQueue.front().launchNo, model_->GetGraphUpdateInfo().launchCnt + 1U);
    EXPECT_EQ(task_->u.aicTaskInfo.comm.argHandle, original.comm.argHandle);
    ASSERT_EQ(srcs.size(), 1U);
    EXPECT_EQ(dsts[0], &deviceSqe_);
    EXPECT_EQ(sizes[0], task_->sqeNum * sizeof(rtStarsSqe_t));
    ASSERT_NE(updates_.updateQueue.front().hostSqeBuffer, nullptr);
    EXPECT_EQ(srcs[0], updates_.updateQueue.front().hostSqeBuffer.get());
}

TEST_F(DynamicKernelCoverageTest, SqeCopyFailuresReturnError)
{
    std::shared_ptr<void> hostBuffer;
    MOCKER(memcpy_s).reset();
    MOCKER(memcpy_s).stubs().will(returnValue(EINVAL));
    EXPECT_EQ(UpdateSqeBufferAndInitCopyBuffer(task_, hostBuffer), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(hostBuffer, nullptr);
}

TEST_F(DynamicKernelCoverageTest, FailedSqePreparationReleasesLoadedArguments)
{
    TaskUpdateItem item = {};
    // Let the real loader allocate a handle; observe its release after SQE copy fails.
    MOCKER(memcpy_s).reset();
    MOCKER(memcpy_s).stubs().will(returnValue(EINVAL));
    TaskInfo temporaryTask = {};
    {
        ScopeGuard taskGuard([&temporaryTask]() { ReleaseKernelUpdateTask(temporaryTask); });
        EXPECT_EQ(
            PrepareDynamicKernelUpdate(task_, updates_.latestParams, item, temporaryTask), RT_ERROR_INVALID_VALUE);
    }
    EXPECT_EQ(temporaryTask.u.aicTaskInfo.comm.argHandle, nullptr);
    EXPECT_EQ(temporaryTask.u.aicTaskInfo.descBuf, nullptr);
    EXPECT_EQ(item.u.kernelInfo.argHandle, nullptr);
    EXPECT_EQ(item.u.kernelInfo.descBuf, nullptr);
}

TEST_F(DynamicKernelCoverageTest, MixContextCopyFailureRejectsUpdateWithoutChangingDeviceSqe)
{
    Kernel* kernel = task_->u.aicTaskInfo.kernel;
    const auto oldMixType = kernel->GetMixType();
    kernel->SetMixType(MIX_AIC);
    Driver* driver = task_->stream->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    const auto original = task_->u.aicTaskInfo;
    deviceSqe_.fftsPlusSqe.sqeHeader.taskId = 123U;
    const rtStarsSqe_t originalSqe = deviceSqe_;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(model_->PrepareKernelTaskUpdateInfo(task_, dsts, srcs, sizes), RT_ERROR_MODEL_UPDATE_FAILED);
    EXPECT_TRUE(updates_.updateQueue.empty());
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_EQ(memcmp(&deviceSqe_, &originalSqe, sizeof(deviceSqe_)), 0);
    EXPECT_EQ(task_->u.aicTaskInfo.descBuf, original.descBuf);
    EXPECT_EQ(task_->u.aicTaskInfo.comm.argHandle, original.comm.argHandle);
    kernel->SetMixType(oldMixType);
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).reset();
}

TEST_F(DynamicKernelCoverageTest, MixContextAndSqeUseIndependentDeviceContext)
{
    Kernel* kernel = task_->u.aicTaskInfo.kernel;
    kernel->SetMixType(MIX_AIC);
    TaskInfo prepared = *task_;
    prepared.u.aicTaskInfo.descBuf = nullptr;
    prepared.u.aicTaskInfo.descAlignBuf = nullptr;
    TaskUpdateItem item = {};
    const rtError_t error = UpdateSqeBufferAndInitCopyBuffer(&prepared, item.hostSqeBuffer);
    EXPECT_EQ(error, RT_ERROR_NONE);
    if (error == RT_ERROR_NONE) {
        EXPECT_NE(prepared.u.aicTaskInfo.descBuf, nullptr);
        EXPECT_EQ(RtPtrToValue(prepared.u.aicTaskInfo.descAlignBuf) % CONTEXT_ALIGN_LEN, 0U);
    }
    item.u.kernelInfo.descBuf = prepared.u.aicTaskInfo.descBuf;
    item.u.kernelInfo.descAlignBuf = prepared.u.aicTaskInfo.descAlignBuf;
    ReleaseKernelUpdateItem(task_, item);
    EXPECT_EQ(item.u.kernelInfo.descBuf, nullptr);
    kernel->SetMixType(NO_MIX);
}
