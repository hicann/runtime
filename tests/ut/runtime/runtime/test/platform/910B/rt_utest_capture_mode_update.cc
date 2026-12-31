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
#include "../../common/rt_utest_errmsg_helper.hpp"
#include "../../common/scoped_log_level.hpp"
#include "external_wait_capture_handles.hpp"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#include <string>
#include "runtime/base.h"
#include <array>
#include <cstring>
#include <map>
#include <tuple>
#include <atomic>
#include <thread>
#include <cstdlib>
#include <functional>
#include <algorithm>
#include "task_info_v100.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "capture_model_enum_desc.hpp"
#include "cond_handle/cond_handle.hpp"
#include "raw_device.hpp"
#include "jetty_manager.h"
#include "module.hpp"
#include "notify.hpp"
#include "event.hpp"
#include "event_state_callback_manager.hpp"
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
#include "capture_adapt.hpp"
#include "stream_task.h"
#include "memset_common.h"
#include "runtime_task_manager.h"
#include "memcpy_c.hpp"
#include "memory_task.h"
#include "notify_task.h"
#include "stars_cond_isa_helper.hpp"
#include "stars.hpp"
#include "logic_sq.hpp"
#include "runtime_task_manager.h"
#include "api_impl.hpp"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "notify_task.h"
#include "task_recycle.hpp"
#include "memcpy_c.hpp"
#include "../../data/elf.h"
#undef private
#undef protected
#include "../../common/rt_utest_task_state_errmsg_fixture.hpp"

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

static void CheckSplitMemsetCapture(const uint32_t elementSize, const uint32_t value, const bool ub = false)
{
    rtContext_t context = nullptr;
    ASSERT_EQ(rtCtxCreate(&context, 0, 0), RT_ERROR_NONE);
    ScopeGuard releaseContext([context]() { EXPECT_EQ(rtCtxDestroy(context), RT_ERROR_NONE); });
    rtStream_t stream = nullptr;
    ASSERT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    ScopeGuard releaseStream([stream]() { EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE); });
    const size_t count = MEM_BLOCK_SIZE / elementSize + 1U;
    const size_t bytes = count * elementSize;
    void* dst = nullptr;
    ASSERT_EQ(rtMalloc(&dst, bytes, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ScopeGuard releaseDst([dst]() { EXPECT_EQ(rtFree(dst), RT_ERROR_NONE); });
    Stream* const streamImpl = rt_ut::UnwrapOrNull<Stream>(stream);
    auto queryDevice = +[](Driver*, const void*, rtPtrAttributes_t* attr) -> rtError_t {
        *attr = {};
        attr->location.type = RT_MEMORY_LOC_DEVICE;
        return RT_ERROR_NONE;
    };
    MOCKER_CPP_VIRTUAL(streamImpl->Device_()->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(queryDevice));

    auto* const runtime = Runtime::Instance();
    const bool originalUb = runtime->GetConnectUbFlag();
    ScopeGuard restoreUb([runtime, originalUb]() { runtime->SetConnectUbFlag(originalUb); });
    runtime->SetConnectUbFlag(ub);
    std::unique_ptr<JettyManager> previousJettyManager;
    RawDevice* jettyManagerOwner = nullptr;
    ScopeGuard restoreJettyManager([&jettyManagerOwner, &previousJettyManager]() {
        if (jettyManagerOwner != nullptr) {
            jettyManagerOwner->jettyManager_ = std::move(previousJettyManager);
        }
    });
    if (ub) {
        auto* const rawDevice = dynamic_cast<RawDevice*>(streamImpl->Device_());
        ASSERT_NE(rawDevice, nullptr);
        previousJettyManager = std::move(rawDevice->jettyManager_);
        rawDevice->jettyManager_ = std::make_unique<JettyManager>(rawDevice->Id_());
        jettyManagerOwner = rawDevice;
    }
    ASSERT_EQ(rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    if (elementSize == sizeof(uint32_t)) {
        ASSERT_EQ(rtMemsetD32Async(dst, bytes, value, count, stream), RT_ERROR_NONE);
    } else {
        ASSERT_EQ(rtMemsetAsync(dst, bytes, value, count, stream), RT_ERROR_NONE);
    }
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
            EXPECT_EQ(capture->singleMaxSize, ub ? 256U * 1024U * 1024U : MEM_BLOCK_SIZE);
            EXPECT_EQ(capture->type, RT_TASK_MEMSET);
            ASSERT_EQ(capture->splitTasks.size(), ub ? 1U : 2U);
            const auto& head = capture->splitTasks.front()->u.memcpyAsyncTaskInfo;
            EXPECT_EQ(head.copyKind, RT_MEMCPY_HOST_TO_DEVICE);
            EXPECT_EQ(head.destPtr, dst);
            ASSERT_EQ(head.size, ub ? bytes : MEM_BLOCK_SIZE);
            ASSERT_NE(head.src, nullptr);
            if (elementSize == sizeof(uint32_t)) {
                const auto* const words = static_cast<const uint32_t*>(head.src);
                EXPECT_EQ(words[0], value);
                EXPECT_EQ(words[head.size / sizeof(uint32_t) - 1U], value);
            }
            if (!ub) {
                const auto& tail = capture->splitTasks.back()->u.memcpyAsyncTaskInfo;
                if (elementSize == sizeof(uint32_t)) {
                    EXPECT_EQ(tail.copyKind, RT_MEMCPY_HOST_TO_DEVICE);
                    ASSERT_NE(tail.src, nullptr);
                    ASSERT_NE(tail.src, dst);
                    EXPECT_EQ(*static_cast<const uint32_t*>(tail.src), value);
                } else {
                    EXPECT_EQ(tail.copyKind, RT_MEMCPY_DEVICE_TO_DEVICE);
                    EXPECT_EQ(tail.src, dst);
                }
                EXPECT_EQ(tail.destPtr, static_cast<char*>(dst) + MEM_BLOCK_SIZE);
                EXPECT_EQ(tail.size, elementSize);
            }
            rtTaskParams params = {};
            EXPECT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
            EXPECT_EQ(params.type, RT_TASK_MEMSET);
            EXPECT_EQ(params.memsetTaskParams.devPtr, dst);
            EXPECT_EQ(params.memsetTaskParams.count, count);
            EXPECT_EQ(params.memsetTaskParams.elementSize, elementSize);
            EXPECT_EQ(static_cast<uint32_t>(params.memsetTaskParams.value), value);
            params.type = RT_TASK_MEMCPY;
            params.memcpyTaskParams = {dst, dst, bytes, RT_MEMCPY_KIND_DEVICE_TO_DEVICE};
            EXPECT_EQ(CacheMemcpyTaskParams(taskInfo, &params), RT_ERROR_INVALID_VALUE);
            ++copies;
        }
    }
    EXPECT_EQ(copies, 1U);
}

TEST_F(CloudV2CaptureModelUpdateTest, MemsetCaptureReportsOneUserTaskForH2DAndD2D)
{
    CheckSplitMemsetCapture(1U, 0xA5U);
}

TEST_F(CloudV2CaptureModelUpdateTest, MemsetD32CaptureUsesHostSourceForFourByteTail)
{
    CheckSplitMemsetCapture(sizeof(uint32_t), 0x89ABCDEFU);
}

TEST_F(CloudV2CaptureModelUpdateTest, MemsetD32CaptureKeepsUbBlockSize)
{
    CheckSplitMemsetCapture(sizeof(uint32_t), 0x89ABCDEFU, true);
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

namespace {
using FixedNothrowNew = void* (*)(size_t, const std::nothrow_t&);
void* FailFixedUpdateAllocation(size_t, const std::nothrow_t&) { return nullptr; }
} // namespace

class CloudV2TaskEnabledRequestTest : public CloudV2CaptureModelUpdateTest {
protected:
    void SetUp() override
    {
        CloudV2CaptureModelUpdateTest::SetUp();
        ASSERT_EQ(rtCtxCreate(&context_, 0, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamCreate(&stream_, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
        for (uint32_t index = 0; index < tasks_.size(); ++index) {
            ASSERT_EQ(rtKernelLaunch(&function_, 1U, &argument_, sizeof(argument_), nullptr, stream_), RT_ERROR_NONE);
        }
        ASSERT_EQ(rtStreamEndCapture(stream_, &modelHandle_), RT_ERROR_NONE);
        model_ = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(modelHandle_));
        ASSERT_NE(model_, nullptr);
        uint32_t streamCount = 1U;
        rtStream_t captureStream = nullptr;
        ASSERT_EQ(rtModelGetStreams(modelHandle_, &captureStream, &streamCount), RT_ERROR_NONE);
        uint32_t taskCount = 0U;
        ASSERT_EQ(rtStreamGetTasks(captureStream, nullptr, &taskCount), RT_ERROR_NONE);
        std::vector<rtTask_t> handles(taskCount);
        ASSERT_EQ(rtStreamGetTasks(captureStream, handles.data(), &taskCount), RT_ERROR_NONE);
        size_t kernelCount = 0U;
        for (rtTask_t handle : handles) {
            auto* task = static_cast<TaskInfo*>(handle);
            if (task->type == TS_TASK_TYPE_KERNEL_AICORE && kernelCount < tasks_.size()) {
                tasks_[kernelCount++] = task;
            }
        }
        ASSERT_EQ(kernelCount, tasks_.size());
        MOCKER_CPP_VIRTUAL(tasks_[0]->stream->Device_(), &Device::GetChipType).stubs().will(returnValue(CHIP_910_B_93));
        ASSERT_TRUE(model_->SupportsFixedTask(tasks_[0]));
        ASSERT_TRUE(model_->SupportsFixedTask(tasks_[1]));
    }

    void TearDown() override
    {
        EXPECT_NO_THROW(GlobalMockObject::verify());
        if (modelHandle_ != nullptr) {
            EXPECT_EQ(rtModelDestroy(modelHandle_), RT_ERROR_NONE);
        }
        if (stream_ != nullptr) {
            EXPECT_EQ(rtStreamDestroy(stream_), RT_ERROR_NONE);
        }
        if (context_ != nullptr) {
            EXPECT_EQ(rtCtxDestroy(context_), RT_ERROR_NONE);
        }
        CloudV2CaptureModelUpdateTest::TearDown();
    }

    void CacheParams(TaskInfo* task)
    {
        rtTaskParams params{};
        ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
        ASSERT_EQ(params.type, RT_TASK_KERNEL);
        ASSERT_EQ(rtModelTaskSetParams(task, &params), RT_ERROR_NONE);
        ASSERT_NE(task->updateInfo, nullptr);
        ASSERT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    }

    void BuildExecutionSq()
    {
        ASSERT_EQ(model_->BuildSqCq(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
        model_->CaptureModelExecuteFinish(RT_ERROR_NONE);
    }

    void ExpectPending(TaskInfo* task, bool enabled)
    {
        ASSERT_NE(task->updateInfo, nullptr);
        EXPECT_EQ(GetLatestTaskEnabled(task), static_cast<uint8_t>(enabled));
        EXPECT_TRUE(task->isEnabled);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(task), 1U);
    }

    ApiImpl api_;
    rtContext_t context_{nullptr};
    rtStream_t stream_{nullptr};
    rtModel_t modelHandle_{nullptr};
    CaptureModel* model_{nullptr};
    std::array<TaskInfo*, 2> tasks_{};
    uint64_t argument_{1U};
};

TEST_F(CloudV2TaskEnabledRequestTest, RequestAllocationFailurePreservesStateAndCanBeRetried)
{
    BuildExecutionSq();
    const auto* host = tasks_[0]->stream->GetHostSqeAddrByPos(tasks_[0]->pos);
    ASSERT_NE(host, nullptr);
    const std::vector<uint8_t> original(host, host + GetTaskSqeBytes(tasks_[0]->sqeNum));
    const uint32_t launches = model_->GetGraphUpdateInfo().launchCnt;
    TaskUpdateInfo* originalUpdate = tasks_[0]->updateInfo;
    tasks_[0]->updateInfo = nullptr;
    ScopeGuard restoreUpdate([this, originalUpdate]() {
        TaskUpdateInfoFree(tasks_[0]);
        tasks_[0]->updateInfo = originalUpdate;
    });
    // An unchanged Enable needs no update information; a failed Disable publishes no request.
    ASSERT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    EXPECT_EQ(tasks_[0]->updateInfo, nullptr);
    const auto status = model_->GetCaptureModelStatus();
    MOCKER(static_cast<FixedNothrowNew>(&::operator new)).expects(once()).will(invoke(FailFixedUpdateAllocation));
    EXPECT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(tasks_[0]->updateInfo, nullptr);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 1U);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(memcmp(host, original.data(), original.size()), 0);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launches);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
    GlobalMockObject::verify();
    // Verification clears the fixture's platform-support mocks as well.
    MOCKER(CheckCaptureModelSupportSoftwareSq).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(tasks_[0]->stream->Device_(), &Device::GetChipType).stubs().will(returnValue(CHIP_910_B_93));
    MOCKER_CPP_VIRTUAL(tasks_[0]->stream->Device_(), &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ASSERT_NE(tasks_[0]->updateInfo, nullptr);
    EXPECT_FALSE(tasks_[0]->updateInfo->latestEnabled);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(tasks_[0]), 1U);
    MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launches + 1U);
}

TEST_F(RtUtestTaskStateErrmsgFixture, DisableUnsupportedTaskTypePreservesModelWithoutPublishingRequest)
{
    TaskInfo task{};
    task.stream = tasks_[0]->stream;
    task.type = TS_TASK_TYPE_STREAM_ACTIVE;
    task.typeName = "STREAM_ACTIVE";
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    task.isEnabled = 1U;
    const auto status = model_->GetCaptureModelStatus();

    EXPECT_EQ(GetUserTaskTypeDescription(&task), "TASK_DEFAULT(0)");
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(api_.ModelTaskDisable(&task), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017",
        {"Disabling a captured task failed. Parameter task is invalid.", "cannot be changed",
         "task_type=TASK_DEFAULT(0)."},
        {"Parameter taskType is invalid", "internal_task_type", "..", "EE9999"});
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_NONE);
    EXPECT_EQ(task.updateInfo, nullptr);
    EXPECT_TRUE(task.isEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(RtUtestTaskStateErrmsgFixture, EnableUnsupportedTaskTypePreservesModelWithoutPublishingRequest)
{
    TaskInfo task{};
    task.stream = tasks_[0]->stream;
    task.type = TS_TASK_TYPE_STREAM_ACTIVE;
    task.typeName = "STREAM_ACTIVE";
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    task.isEnabled = 1U;
    const auto status = model_->GetCaptureModelStatus();

    EXPECT_EQ(GetUserTaskTypeDescription(&task), "TASK_DEFAULT(0)");
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(api_.ModelTaskEnable(&task), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017",
        {"Enabling a captured task failed. Parameter task is invalid.", "cannot be changed",
         "task_type=TASK_DEFAULT(0)."},
        {"Parameter taskType is invalid", "internal_task_type", "..", "EE9999"});
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_NONE);
    EXPECT_EQ(task.updateInfo, nullptr);
    EXPECT_TRUE(task.isEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

class CloudV2TaskStateRestrictionErrMsgTest : public RtUtestTaskStateErrmsgFixture,
                                              public testing::WithParamInterface<bool> {};

TEST_P(CloudV2TaskStateRestrictionErrMsgTest, NonUpdatableModelReportsOperationRestriction)
{
    const bool enabled = GetParam();
    for (const auto status : {RtCaptureModelStatus::FAULT, RtCaptureModelStatus::CAPTURE_INVALIDATED}) {
        SCOPED_TRACE(CaptureModelStatusToString(status));
        model_->SetCaptureModelStatus(status);
        ut::ClearErrMsgIfEnabled();
        const rtError_t error = enabled ? api_.ModelTaskEnable(tasks_[0]) : api_.ModelTaskDisable(tasks_[0]);
        EXPECT_EQ(error, enabled ? RT_ERROR_INVALID_VALUE : RT_ERROR_MODEL_UPDATE_FAILED);
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1017",
            {"Parameter task is invalid", CaptureModelStatusToString(status), "is not in the READY or UPDATING state",
             enabled ? "cannot be changed because the model" : "cannot be disabled because the model",
             "in which the task is located", "Ensure aclmdlRICaptureEnd has completed successfully",
             "If the model is in the FAULT or CAPTURE_INVALIDATED state",
             "recreate the model and obtain a new task handle before retrying"},
            {"Parameter modelRI is invalid", "..", "EE9999"});
        EXPECT_EQ(model_->GetCaptureModelStatus(), status);
        EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
        EXPECT_TRUE(tasks_[0]->isEnabled);
    }
}

TEST_P(CloudV2TaskStateRestrictionErrMsgTest, UnsupportedDynamicTypeReportsSupportedTypes)
{
    const bool enabled = GetParam();
    for (const auto type : {TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL}) {
        SCOPED_TRACE(type);
        task_.type = type;
        task_.isEnabled = static_cast<uint8_t>(!enabled);
        task_.updateInfo->latestEnabled = !enabled;
        ASSERT_EQ(enabled ? api_.ModelTaskEnable(&task_) : api_.ModelTaskDisable(&task_), RT_ERROR_NONE);
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_INVALID_VALUE);
        const char* const expected = type == TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL ?
                                         "Current task type is TASK_EVENT_RECORD(2) for external event record" :
                                         "Current task type is TASK_EVENT_WAIT(3) for external event wait";
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1017",
            {"Parameter task is invalid", expected, "and cannot be dynamically updated.",
             "Supported task types are TASK_KERNEL(1), TASK_SIMT_KERNEL(15)",
             "TASK_EVENT_RECORD(2) (excluding external event record)",
             "TASK_EVENT_WAIT(3) (excluding external event wait)", "TASK_MEMCPY(7), TASK_MEMSET(9), and TASK_HOST(11)",
             "model (model_id=", "stream (stream_id=", "task (task_id="},
            {"Parameter modelRI is invalid", "internal_task_type", "chip_type", "..", "EE9999"});
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
        EXPECT_EQ(task_.isEnabled, static_cast<uint8_t>(!enabled));
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
        model_->ClearGraphUpdateTask();
    }
}

TEST_P(CloudV2TaskStateRestrictionErrMsgTest, TaskGroupPresenceAllowsDynamicStateAdmission)
{
    const bool enabled = GetParam();
    stream_.SetSoftWareSqEnable();
    auto group = std::make_unique<TaskGroup>();
    model_->AddTaskGroupList(group);
    task_.isEnabled = static_cast<uint8_t>(!enabled);
    task_.updateInfo->latestEnabled = !enabled;
    ASSERT_EQ(enabled ? api_.ModelTaskEnable(&task_) : api_.ModelTaskDisable(&task_), RT_ERROR_NONE);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    ut::ExpectNoErrMsgIfEnabled();
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
    EXPECT_EQ(task_.updateInfo->latestEnabled, enabled);
    EXPECT_EQ(task_.isEnabled, static_cast<uint8_t>(!enabled));
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

TEST_P(CloudV2TaskStateRestrictionErrMsgTest, SubgraphRejectsStateRequestBeforeEnqueue)
{
    const bool enabled = GetParam();
    task_.isEnabled = static_cast<uint8_t>(!enabled);
    task_.updateInfo->latestEnabled = !enabled;
    const bool originalSubCapture = model_->IsSubCaptureModel();
    ScopeGuard restoreSubModel([this, originalSubCapture]() { model_->isSubCaptureModel_ = originalSubCapture; });
    model_->SetSubCaptureModelEnable();
    const auto status = model_->GetCaptureModelStatus();
    const auto updateFlag = task_.updateFlag;
    const uint32_t launches = model_->GetGraphUpdateInfo().launchCnt;

    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(enabled ? api_.ModelTaskEnable(&task_) : api_.ModelTaskDisable(&task_), RT_ERROR_FEATURE_NOT_SUPPORT);
    ut::ExpectNoErrMsgIfEnabled();
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_TRUE(model_->GetGraphUpdateInfo().curApplyUpdateTask.empty());
    EXPECT_EQ(task_.updateInfo->latestEnabled, !enabled);
    EXPECT_EQ(task_.isEnabled, static_cast<uint8_t>(!enabled));
    EXPECT_EQ(task_.updateFlag, updateFlag);
    EXPECT_TRUE(task_.updateInfo->updateQueue.empty());
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launches);
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
}

INSTANTIATE_TEST_SUITE_P(DisableAndEnable, CloudV2TaskStateRestrictionErrMsgTest, testing::Bool());

struct TaskStateTypeErrMsgCase {
    const char* name;
    tsTaskType_t internalType;
    rtTaskType publicType;
    bool enabled;
    const char* publicDescription;
    const char* expected;
};

class CloudV2TaskStateTypeErrMsgTest : public RtUtestTaskStateErrmsgFixture,
                                       public testing::WithParamInterface<TaskStateTypeErrMsgCase> {};

TEST_P(CloudV2TaskStateTypeErrMsgTest, DynamicStateAdmissionChecksTaskType)
{
    const auto& param = GetParam();
    TaskInfo task{};
    task.stream = tasks_[0]->stream;
    task.type = param.internalType;
    task.typeName = GetTaskDescByType(task.type);
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    task.isEnabled = static_cast<uint8_t>(!param.enabled);
    MemcpyCaptureInfo capture{};
    capture.type = param.publicType;
    if (task.type == TS_TASK_TYPE_MEMCPY) {
        task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);
        task.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
        task.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
        task.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = &capture;
    }
    ScopeGuard cleanup([&]() {
        model_->ClearGraphUpdateTask();
        TaskUpdateInfoFree(&task);
    });
    ASSERT_EQ(param.enabled ? api_.ModelTaskEnable(&task) : api_.ModelTaskDisable(&task), RT_ERROR_NONE);
    ASSERT_FALSE(stream_.IsSoftwareSqEnable());
    EXPECT_EQ(GetUserTaskTypeDescription(&task), param.publicDescription);
    ut::ClearErrMsgIfEnabled();
    const bool staticOnly = (param.publicType == RT_TASK_VALUE_WRITE) || (param.publicType == RT_TASK_VALUE_WAIT);
    if (staticOnly) {
        EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_INVALID_VALUE);
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1017",
            {param.expected, "Tasks created by aclrtValueWait or aclrtValueWrite cannot be enabled or disabled through "
                             "dynamic updates"},
            {"internal_task_type", "chip_type", "..", "EE9999"});
    } else {
        EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
        ut::ExpectNoErrMsgIfEnabled();
    }
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task), 1U);
    EXPECT_EQ(GetLatestTaskEnabled(&task), static_cast<uint8_t>(param.enabled));
    EXPECT_EQ(task.isEnabled, static_cast<uint8_t>(!param.enabled));
    EXPECT_TRUE(task.updateInfo->updateQueue.empty());
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

INSTANTIATE_TEST_SUITE_P(
    PublicTaskTypes, CloudV2TaskStateTypeErrMsgTest,
    testing::Values(
        TaskStateTypeErrMsgCase{
            "DisableMemset", TS_TASK_TYPE_MEMCPY, RT_TASK_MEMSET, false, "TASK_MEMSET(9)", "task_type=TASK_MEMSET(9)."},
        TaskStateTypeErrMsgCase{
            "EnableMemset", TS_TASK_TYPE_MEMCPY, RT_TASK_MEMSET, true, "TASK_MEMSET(9)", "task_type=TASK_MEMSET(9)."},
        TaskStateTypeErrMsgCase{
            "DisableMemcpy", TS_TASK_TYPE_MEMCPY, RT_TASK_MEMCPY, false, "TASK_MEMCPY(7)", "task_type=TASK_MEMCPY(7)."},
        TaskStateTypeErrMsgCase{
            "EnableMemcpy", TS_TASK_TYPE_MEMCPY, RT_TASK_MEMCPY, true, "TASK_MEMCPY(7)", "task_type=TASK_MEMCPY(7)."},
        TaskStateTypeErrMsgCase{
            "DisableValueWrite", TS_TASK_TYPE_MEM_WRITE_VALUE, RT_TASK_VALUE_WRITE, false, "TASK_VALUE_WRITE(5)",
            "task_type=TASK_VALUE_WRITE(5)."},
        TaskStateTypeErrMsgCase{
            "EnableValueWait", TS_TASK_TYPE_MEM_WAIT_VALUE, RT_TASK_VALUE_WAIT, true, "TASK_VALUE_WAIT(6)",
            "task_type=TASK_VALUE_WAIT(6)."}),
    [](const testing::TestParamInfo<TaskStateTypeErrMsgCase>& info) { return info.param.name; });

TEST_F(CloudV2TaskEnabledRequestTest, ConcurrentRequestsAreDeduplicated)
{
    MOCKER_CPP(&CaptureModel::SupportsFixedTask).expects(never());
    std::atomic<uint32_t> failures{0U};
    std::vector<std::thread> workers;
    for (uint32_t worker = 0; worker < 8U; ++worker) {
        workers.emplace_back([this, &failures]() {
            for (uint32_t iteration = 0; iteration < 100U; ++iteration) {
                failures += api_.ModelTaskDisable(tasks_[0]) != RT_ERROR_NONE ? 1U : 0U;
                failures += api_.ModelTaskEnable(tasks_[0]) != RT_ERROR_NONE ? 1U : 0U;
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    ASSERT_EQ(failures.load(), 0U);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
}

// Exercise only ExecuteCommon's graph-update preparation; API publication is covered above.
TEST_F(CloudV2TaskEnabledRequestTest, ExecuteAppliesDisableAndRestoresEnabledSqes)
{
    const size_t bytes = sizeof(rtStarsSqe_t) * tasks_[0]->sqeNum;
    std::vector<uint8_t> original(bytes);
    ASSERT_EQ(memcpy_s(original.data(), bytes, tasks_[0]->stream->GetHostSqeAddrByPos(tasks_[0]->pos), bytes), EOK);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    MOCKER(BatchSendH2DAsyncTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    Stream* execute = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(execute), RT_ERROR_NONE);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
    auto* sqe = reinterpret_cast<rtStarsSqe_t*>(tasks_[0]->stream->GetHostSqeAddrByPos(tasks_[0]->pos));
    EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
    EXPECT_EQ(model_->refCount_, 0U);
    ASSERT_EQ(rtModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(execute), RT_ERROR_NONE);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(memcmp(original.data(), sqe, bytes), 0);
}

TEST_F(CloudV2TaskEnabledRequestTest, KernelTogglesRemainSupportedWithConditionalNode)
{
    BuildExecutionSq();
    TaskInfo* const task = tasks_[0];
    CondHandle condition(model_, static_cast<rtCondHandleFlag_t>(0));
    ScopeGuard clearConditions([this]() { model_->condHandleTaskMap_.clear(); });
    ASSERT_EQ(model_->StoreCondHandleTaskInfo(task->stream->Id_(), UINT16_MAX, &condition), RT_ERROR_NONE);
    ASSERT_EQ(model_->GetCondHandleTaskMap().size(), 1U);
    const auto* host = task->stream->GetHostSqeAddrByPos(task->pos);
    ASSERT_NE(host, nullptr);
    const size_t bytes = GetTaskSqeBytes(task->sqeNum);
    const std::vector<uint8_t> original(host, host + bytes);
    const uint32_t launchCount = model_->GetGraphUpdateInfo().launchCnt;
    MOCKER(BatchSendH2DAsyncTask).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(rtModelTaskDisable(task), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_FALSE(task->isEnabled);
    const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(host);
    EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launchCount + 1U);

    ASSERT_EQ(rtModelTaskEnable(task), RT_ERROR_NONE);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_TRUE(task->isEnabled);
    EXPECT_EQ(memcmp(host, original.data(), bytes), 0);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launchCount + 2U);
    EXPECT_EQ(model_->GetCondHandleTaskMap().size(), 1U);
}

TEST_F(CloudV2TaskEnabledRequestTest, ConditionalNodeRejectsToggleRequestsWithoutChangingModel)
{
    TaskInfo task{};
    task.stream = tasks_[0]->stream;
    task.type = TS_TASK_TYPE_CAPTURE_CONDITION;
    task.typeName = "CONDITIONAL_NODE";
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    task.isEnabled = 1U;
    const auto status = model_->GetCaptureModelStatus();
    EXPECT_FALSE(model_->SupportsFixedTask(&task));

    EXPECT_EQ(api_.ModelTaskDisable(&task), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api_.ModelTaskEnable(&task), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(task.isEnabled);
    EXPECT_EQ(task.updateInfo, nullptr);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), status);
}

TEST_F(CloudV2TaskEnabledRequestTest, AivAndMixKernelsRestoreThroughPublicRequests)
{
    BuildExecutionSq();
    TaskInfo* const task = tasks_[0];
    const auto originalType = task->type;
    const AicTaskInfo originalInfo = task->u.aicTaskInfo;
    ScopeGuard restore([&]() {
        task->type = originalType;
        task->u.aicTaskInfo = originalInfo;
    });
    Kernel kernel("dynamic_mix", 0ULL, originalInfo.kernel->Program_(), RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    alignas(128) uint8_t descriptor[128] = {0x5AU};
    task->u.aicTaskInfo.kernel = &kernel;
    task->u.aicTaskInfo.descAlignBuf = descriptor;
    task->u.aicTaskInfo.comm.argHandle = nullptr;
    MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(task->stream->Device_()->Driver_(), &Driver::DevMemAllocWithFlag).expects(never());
    MOCKER_CPP_VIRTUAL(task->stream->Device_()->Driver_(), &Driver::MemCopySync).expects(never());
    auto* const host = reinterpret_cast<rtStarsSqe_t*>(task->stream->GetHostSqeAddrByPos(task->pos));
    const size_t bytes = GetTaskSqeBytes(task->sqeNum);
    const rtStarsSqe_t capturedSqe = *host;
    for (const uint8_t mixType : {NO_MIX, MIX_AIC, MIX_AIV, MIX_AIC_AIV_MAIN_AIC, MIX_AIC_AIV_MAIN_AIV}) {
        SCOPED_TRACE(mixType);
        kernel.SetMixType(mixType);
        task->type = (mixType == NO_MIX || mixType == MIX_AIV || mixType == MIX_AIC_AIV_MAIN_AIV) ?
                         TS_TASK_TYPE_KERNEL_AIVEC :
                         TS_TASK_TYPE_KERNEL_AICORE;
        for (const uint8_t mixOpt : {0U, 1U}) {
            SCOPED_TRACE(mixOpt);
            task->u.aicTaskInfo.mixOpt = mixOpt;
            task->u.aicTaskInfo.descBuf = nullptr;
            (void)memset_s(host, bytes, 0, bytes);
            // This iteration represents a different captured task; discard the previous task's cache.
            if (task->updateInfo != nullptr) {
                task->updateInfo->latestValidSqe.reset();
            }
            // Model an already captured SQE. Enable must not invoke constructors or allocate descriptors.
            *host = capturedSqe;
            host->fftsPlusSqe.contextAddressBaseL = static_cast<uint32_t>(RtPtrToValue(descriptor));
            host->fftsPlusSqe.subType = mixType;

            const rtStarsSqe_t normal = *host;
            ASSERT_TRUE(model_->SupportsFixedTask(task));
            ASSERT_EQ(rtModelTaskDisable(task), RT_ERROR_NONE);
            ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
            EXPECT_EQ(host->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(host->phSqe.wr_cqe, 0U);
            EXPECT_FALSE(task->isEnabled);
            ASSERT_EQ(rtModelTaskEnable(task), RT_ERROR_NONE);
            ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
            EXPECT_TRUE(task->isEnabled);
            EXPECT_EQ(memcmp(host, &normal, sizeof(normal)), 0);
            EXPECT_EQ(task->u.aicTaskInfo.descAlignBuf, descriptor);
            EXPECT_EQ(descriptor[0], 0x5AU);
        }
    }
}

TEST_F(CloudV2TaskEnabledRequestTest, ExecuteDefersDisabledParametersUntilEnable)
{
    CacheParams(tasks_[0]);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    MOCKER(BatchSendH2DAsyncTask).expects(exactly(3)).will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(tasks_[0]), 1U);
    ASSERT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::PrepareTaskEnabledUpdate).expects(never());
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    ASSERT_FALSE(tasks_[0]->updateInfo->updateQueue.empty());
    EXPECT_TRUE(tasks_[0]->updateInfo->updateQueue.back().hasParams);
    EXPECT_EQ(tasks_[0]->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
    CacheParams(tasks_[0]);
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    ASSERT_FALSE(tasks_[0]->updateInfo->updateQueue.empty());
    EXPECT_TRUE(tasks_[0]->updateInfo->updateQueue.back().hasParams);
    EXPECT_EQ(tasks_[0]->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::NONE);
    EXPECT_TRUE(GetLatestTaskEnabled(tasks_[0]));
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
}

TEST_F(CloudV2TaskEnabledRequestTest, ExecuteSqeAllocationFailureFaultsAfterConsumingRequest)
{
    CacheParams(tasks_[0]);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    const uint32_t launches = model_->GetGraphUpdateInfo().launchCnt;
    const auto* host = tasks_[0]->stream->GetHostSqeAddrByPos(tasks_[0]->pos);
    ASSERT_NE(host, nullptr);
    const std::vector<uint8_t> original(host, host + GetTaskSqeBytes(tasks_[0]->sqeNum));
    Driver* driver = tasks_[0]->stream->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::HostMemAlloc).expects(once()).will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
    EXPECT_EQ(memcmp(host, original.data(), original.size()), 0);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(tasks_[0]), 0U);
    EXPECT_EQ(model_->GetGraphUpdateInfo().curApplyUpdateTask.count(tasks_[0]), 1U);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launches);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(tasks_[0]), 0U);
    EXPECT_EQ(model_->GetGraphUpdateInfo().curApplyUpdateTask.count(tasks_[0]), 1U);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
}

TEST_F(CloudV2TaskEnabledRequestTest, ExecuteSubmissionFailureFaultsAfterAdoptingPreparedState)
{
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    const uint32_t launches = model_->GetGraphUpdateInfo().launchCnt;
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_INVALID_VALUE);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
    const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(tasks_[0]->stream->GetHostSqeAddrByPos(tasks_[0]->pos));
    EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, launches);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    uint32_t enabled = 9U;
    ASSERT_EQ(rtModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 0U);
}

TEST_F(RtUtestTaskStateErrmsgFixture, ParameterUpdatesCheckTypesWithoutStateAdmission)
{
    struct ParamCase {
        tsTaskType_t taskType;
        rtTaskType paramsType;
        rtError_t expected;
    };
    const ParamCase cases[] = {
        {TS_TASK_TYPE_EVENT_RECORD, RT_TASK_EVENT_RECORD, RT_ERROR_MODEL_EXE_FAILED},
        {TS_TASK_TYPE_MEM_WAIT_VALUE, RT_TASK_VALUE_WAIT, RT_ERROR_MODEL_EXE_FAILED},
        {TS_TASK_TYPE_MEM_WRITE_VALUE, RT_TASK_VALUE_WRITE, RT_ERROR_MODEL_EXE_FAILED},
        {TS_TASK_TYPE_KERNEL_AICORE, RT_TASK_KERNEL, RT_ERROR_NONE},
        {TS_TASK_TYPE_KERNEL_AIVEC, RT_TASK_KERNEL, RT_ERROR_NONE},
        {TS_TASK_TYPE_HOSTFUNC_CALLBACK, RT_TASK_HOST, RT_ERROR_NONE},
        {TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, RT_TASK_EVENT_RECORD, RT_ERROR_NONE},
        {TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL, RT_TASK_EVENT_WAIT, RT_ERROR_NONE},
        {TS_TASK_TYPE_MEMCPY, RT_TASK_MEMCPY, RT_ERROR_NONE},
        {TS_TASK_TYPE_MEMSET, RT_TASK_MEMSET, RT_ERROR_NONE},
    };
    TaskInfo task{};
    TaskUpdateInfo update{};
    MemcpyCaptureInfo capture{};
    task.stream = tasks_[0]->stream;
    task.typeName = "PARAMETER_UPDATE";
    task.isEnabled = 1U;
    task.updateInfo = &update;
    task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    update.latestEnabled = true;
    update.latestParams.isValid = 1U;
    auto& graph = model_->GetGraphUpdateInfo();
    graph.updateTask.insert(&task);
    ScopeGuard restore([&]() {
        graph.updateTask.erase(&task);
        model_->updateLayout_ = CaptureUpdateLayout::UNSELECTED;
    });
    MOCKER_CPP(&CaptureModel::SupportsFixedTask).expects(never());
    for (const auto& entry : cases) {
        SCOPED_TRACE(entry.taskType);
        task.type = entry.taskType;
        update.latestParams.type = entry.paramsType;
        if (task.type == TS_TASK_TYPE_MEMCPY) {
            task.u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);
            task.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = &capture;
        } else if (task.type == TS_TASK_TYPE_MEMSET) {
            task.u.memsetAsyncTaskInfo.memsetCaptureInfo = &capture;
        }
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(model_->CheckUpdateTask(), entry.expected);
        if (entry.expected == RT_ERROR_NONE) {
            ut::ExpectNoErrMsgIfEnabled();
        } else {
            ut::ExpectErrMsgFieldsIfEnabled(
                "EE1017", {"cannot be updated during execution", "Please try calling aclmdlRIUpdate first"},
                {"..", "EE9999"});
        }
        EXPECT_EQ(graph.updateTask.count(&task), 1U);
        EXPECT_TRUE(graph.curApplyUpdateTask.empty());
        EXPECT_TRUE(update.latestParams.isValid);
    }
    task.type = TS_TASK_TYPE_MEM_WAIT_VALUE;
    update.latestParams.type = RT_TASK_VALUE_WAIT;
    task.isEnabled = 0U;
    update.latestEnabled = false;
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    task.isEnabled = 1U;
    update.latestEnabled = true;
    update.latestParams.isValid = 0U;
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    update.latestParams.isValid = 1U;
    task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    task.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_MODEL_EXE_FAILED);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017", {"cannot be updated during execution", "Please try calling aclmdlRIUpdate first"}, {"..", "EE9999"});
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(model_->PrepareGraphUpdateProc(task.stream), RT_ERROR_MODEL_EXE_FAILED);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1018", {"Executing the capture model failed",
                   "cannot be executed because it has pending task updates in static update mode",
                   "Call aclmdlRIUpdate to submit the pending updates before executing the model"});
    EXPECT_EQ(graph.updateTask.count(&task), 1U);
    EXPECT_TRUE(graph.curApplyUpdateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
}

TEST_F(CloudV2TaskEnabledRequestTest, EnableWithPendingParametersSkipsOldStateSqeConstruction)
{
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    CacheParams(tasks_[0]);
    ASSERT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::PrepareTaskEnabledUpdate).expects(never());
    MOCKER_CPP(&CaptureModel::PrepareTaskUpdate).expects(once()).will(returnValue(RT_ERROR_MODEL_EXE_FAILED));
    EXPECT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_TRUE(GetLatestTaskEnabled(tasks_[0]));
    // Parameter preparation adopts the requested state; a failure faults the model without rolling it back.
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_TRUE(tasks_[0]->updateInfo->latestParams.isValid);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
}

TEST_F(CloudV2TaskEnabledRequestTest, EnableAdmissionLeavesCachedTypeValidationToParameterPreparation)
{
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    BuildExecutionSq();
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_NONE));
    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    CacheParams(tasks_[0]);
    const auto savedType = tasks_[0]->updateInfo->latestParams.type;
    tasks_[0]->updateInfo->latestParams.type = RT_TASK_VALUE_WAIT;
    ASSERT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_TRUE(tasks_[0]->updateInfo->latestEnabled);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(tasks_[0]->updateInfo->latestParams.type, RT_TASK_VALUE_WAIT);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(tasks_[0]), 1U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    tasks_[0]->updateInfo->latestParams.type = savedType;
}

TEST_F(CloudV2TaskEnabledRequestTest, EnableLeavesCachedKernelValidationToParameterPreparation)
{
    CacheParams(tasks_[0]);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    auto& cachedKernel = tasks_[0]->updateInfo->latestParams.u.kernelUpdateParams.kernel;
    Kernel* originalKernel = cachedKernel;
    cachedKernel = nullptr;
    EXPECT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    ExpectPending(tasks_[0], true);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    cachedKernel = originalKernel;
}

TEST_F(CloudV2TaskEnabledRequestTest, TogglePreservesCachedParams)
{
    EXPECT_NE(rtModelTaskEnable(nullptr), RT_ERROR_NONE);
    ASSERT_EQ(rtModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    CacheParams(tasks_[0]);
    ASSERT_EQ(rtModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    ExpectPending(tasks_[0], true);
    ASSERT_EQ(rtModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ExpectPending(tasks_[0], false);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_TRUE(tasks_[0]->updateInfo->latestParams.isValid);
    EXPECT_EQ(tasks_[0]->updateInfo->latestParams.type, RT_TASK_KERNEL);
    EXPECT_EQ(tasks_[0]->updateInfo->latestParams.u.kernelUpdateParams.kernel, tasks_[0]->u.aicTaskInfo.kernel);
    CacheParams(tasks_[0]);
    ExpectPending(tasks_[0], false);
    ASSERT_EQ(rtModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    ExpectPending(tasks_[0], true);
    ASSERT_EQ(rtModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ExpectPending(tasks_[0], false);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_TRUE(tasks_[0]->updateInfo->latestParams.isValid);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
}

TEST_F(CloudV2TaskEnabledRequestTest, StaticDisableStagesFlagsUntilUpdate)
{
    TaskUpdateInfo* originalUpdate = tasks_[0]->updateInfo;
    tasks_[0]->updateInfo = nullptr;
    ScopeGuard restoreUpdate([this, originalUpdate]() {
        TaskUpdateInfoFree(tasks_[0]);
        tasks_[0]->updateInfo = originalUpdate;
    });
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
    CacheParams(tasks_[1]);
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[1]), RT_ERROR_NONE);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[1]), 0U);
    EXPECT_EQ(tasks_[1]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_TRUE(tasks_[1]->updateInfo->latestParams.isValid);
    MOCKER(UpdateKernelParams).expects(never());
    MOCKER_CPP(&CaptureModel::Update).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(tasks_[0]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE));
    EXPECT_EQ(tasks_[1]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_DISABLE));
    EXPECT_NE(tasks_[0]->updateInfo, nullptr);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
}

TEST_F(RtUtestTaskStateErrmsgFixture, StaticEnableFaultsModelWithoutPublishingRequest)
{
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    auto& graph = model_->GetGraphUpdateInfo();
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    ut::ClearErrMsgIfEnabled();
    const ut::ScopedLogLevel logLevel(RUNTIME, DLOG_ERROR);
    ClearLastDlogRecordLine();
    EXPECT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_INVALID_VALUE);
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32) && !defined(CFG_VECTOR_CAST)
    EXPECT_TRUE(DlogRecordContains("Enabling a captured task failed. Parameter task is invalid"));
    EXPECT_TRUE(DlogRecordContains("ErrorCode=EE1017"));
#endif
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017",
        {"Enabling a captured task failed. Parameter task is invalid", "cannot be enabled because the model",
         "in which the task is located already uses static update mode", "Recreate the model",
         "use aclmdlRIExecuteAsync to apply dynamic updates without calling aclmdlRIUpdate"},
        {"Parameter modelRI is invalid", "..", "EE9999"});
    EXPECT_TRUE(graph.updateTask.empty());
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 1U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(graph.launchCnt, 0U);
}

TEST_F(CloudV2TaskEnabledRequestTest, StaticEnableRejectsBeforeChangingPendingRequests)
{
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    auto& graph = model_->GetGraphUpdateInfo();
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    const auto pending = graph.updateTask;
    const uint8_t updateFlag = tasks_[0]->updateFlag;
    EXPECT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(graph.updateTask, pending);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 0U);
    EXPECT_EQ(tasks_[0]->updateFlag, updateFlag);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(graph.updateTask, pending);
    EXPECT_EQ(graph.launchCnt, 0U);
    MOCKER_CPP(&CaptureModel::Update).expects(never());
    EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_MODEL_UPDATE_FAILED);
    EXPECT_TRUE(graph.updateTask.empty());
    EXPECT_EQ(tasks_[0]->updateFlag, updateFlag);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
}

TEST_F(RtUtestTaskStateErrmsgFixture, MemcpyStateAdmissionRequiresOnlyAsyncMethodAndNonUbChannel)
{
    struct Case {
        const char* name;
        rtAsyncCpyMethod method;
        uint32_t copyType;
        uint32_t copyKind;
        bool sqeUpdate;
        rtError_t expected;
    };
    const Case cases[] = {
        {"SdmaReduction", rtAsyncCpyMethod::RT_ASYNC_CPY, RT_MEMCPY_DIR_D2D_SDMA, RT_MEMCPY_SDMA_AUTOMATIC_ADD, false,
         RT_ERROR_NONE},
        {"Hccs", rtAsyncCpyMethod::RT_ASYNC_CPY, RT_MEMCPY_DIR_D2D_HCCs, RT_MEMCPY_DEVICE_TO_DEVICE, false,
         RT_ERROR_NONE},
        {"Pcie", rtAsyncCpyMethod::RT_ASYNC_CPY, RT_MEMCPY_DIR_H2D, RT_MEMCPY_HOST_TO_DEVICE, false, RT_ERROR_NONE},
        {"SqeUpdate", rtAsyncCpyMethod::RT_ASYNC_CPY, RT_MEMCPY_DIR_D2D_SDMA, RT_MEMCPY_DEVICE_TO_DEVICE, true,
         RT_ERROR_NONE},
        {"Memcpy2d", rtAsyncCpyMethod::RT_ASYNC_CPY_2D, RT_MEMCPY_DIR_D2D_SDMA, RT_MEMCPY_DEVICE_TO_DEVICE, false,
         RT_ERROR_INVALID_VALUE},
        {"MemcpyBatch", rtAsyncCpyMethod::RT_ASYNC_CPY_BATCH, RT_MEMCPY_DIR_D2D_SDMA, RT_MEMCPY_DEVICE_TO_DEVICE, false,
         RT_ERROR_INVALID_VALUE},
        {"Ub", rtAsyncCpyMethod::RT_ASYNC_CPY, RT_MEMCPY_DIR_D2D_UB, RT_MEMCPY_DEVICE_TO_DEVICE, false,
         RT_ERROR_INVALID_VALUE},
    };
    for (const auto& entry : cases) {
        for (const bool enabled : {false, true}) {
            SCOPED_TRACE(entry.name);
            SCOPED_TRACE(enabled);
            model_->ClearGraphUpdateTask();
            model_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
            task_.type = TS_TASK_TYPE_MEMCPY;
            task_.isEnabled = static_cast<uint8_t>(!enabled);
            task_.updateInfo->latestEnabled = !enabled;
            task_.u.memcpyAsyncTaskInfo = {};
            auto& info = task_.u.memcpyAsyncTaskInfo;
            info.copyMethod = static_cast<uint8_t>(entry.method);
            info.copyType = entry.copyType;
            info.copyKind = entry.copyKind;
            info.dsaSqeUpdateFlag = entry.sqeUpdate;
            info.isSqeUpdateH2D = entry.sqeUpdate;
            info.isSqeUpdateD2H = entry.sqeUpdate;
            ut::ClearErrMsgIfEnabled();
            EXPECT_EQ(enabled ? api_.ModelTaskEnable(&task_) : api_.ModelTaskDisable(&task_), entry.expected);
            EXPECT_EQ(task_.isEnabled, static_cast<uint8_t>(!enabled));
            if (entry.expected == RT_ERROR_NONE) {
                EXPECT_EQ(GetLatestTaskEnabled(&task_), static_cast<uint8_t>(enabled));
                EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(&task_), 1U);
                EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
                ut::ExpectNoErrMsgIfEnabled();
            } else {
                EXPECT_EQ(GetLatestTaskEnabled(&task_), static_cast<uint8_t>(!enabled));
                EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
                EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
                ut::ExpectErrMsgFieldsIfEnabled(
                    "EE1017",
                    {"Parameter task is invalid", "The task (task_id=", "cannot be changed because",
                     entry.copyType == RT_MEMCPY_DIR_D2D_UB ?
                         "it uses the UB transfer channel" :
                         "only memcpy tasks created by aclrtMemcpyAsync are supported"},
                    {"do not support", "not supported", "non-UB"});
            }
        }
    }
}

TEST_F(RtUtestTaskStateErrmsgFixture, UnsupportedMemcpyEnableRejectsWithCachedSqes)
{
    task_.type = TS_TASK_TYPE_MEMCPY;
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    task_.isEnabled = 0U;
    task_.updateInfo->latestEnabled = 0U;
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017",
        {"Enabling a captured task failed", "Parameter task is invalid", "cannot be changed because",
         "it uses the UB transfer channel", "Use an aclrtMemcpyAsync task with a PCIe or SDMA transfer channel"},
        {"EE9999", "not supported", "non-UB"});
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 0U);

    task_.updateInfo->latestValidSqe = std::make_shared<rtStarsSqe_t>();
    const auto cachedSqes = task_.updateInfo->latestValidSqe;
    EXPECT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(task_.updateInfo->latestValidSqe, cachedSqes);
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 0U);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
}

TEST_F(RtUtestTaskStateErrmsgFixture, UnsupportedMemcpyEnablePreservesPendingParameters)
{
    task_.type = TS_TASK_TYPE_MEMCPY;
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    task_.isEnabled = 0U;
    task_.updateInfo->latestEnabled = 0U;
    task_.updateInfo->latestParams.type = RT_TASK_MEMCPY;
    task_.updateInfo->latestParams.isValid = 1U;
    task_.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    EXPECT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 0U);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
    EXPECT_EQ(task_.updateInfo->latestParams.isValid, 1U);
    EXPECT_EQ(task_.updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
}

TEST_F(RtUtestTaskStateErrmsgFixture, UnsupportedMemcpyDisablePreservesPendingRequests)
{
    task_.type = TS_TASK_TYPE_MEMCPY;
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    TaskInfo pendingTask = {};
    auto& graph = model_->GetGraphUpdateInfo();
    graph.updateTask.insert(&pendingTask);
    const auto pending = graph.updateTask;
    model_->SetCaptureModelStatus(RtCaptureModelStatus::UPDATING);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(api_.ModelTaskDisable(&task_), RT_ERROR_INVALID_VALUE);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1017", {"Disabling a captured task failed", "Parameter task is invalid"}, {"EE9999"});
    EXPECT_EQ(graph.updateTask, pending);
    EXPECT_TRUE(task_.updateInfo->updateQueue.empty());
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 1U);
    EXPECT_TRUE(task_.isEnabled);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

TEST_F(RtUtestTaskStateErrmsgFixture, UnsupportedMemcpyRejectsUnchangedStateRequests)
{
    task_.type = TS_TASK_TYPE_MEMCPY;
    task_.u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    EXPECT_EQ(api_.ModelTaskEnable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 1U);

    task_.isEnabled = 0U;
    task_.updateInfo->latestEnabled = 1U;
    EXPECT_EQ(api_.ModelTaskDisable(&task_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(GetLatestTaskEnabled(&task_), 1U);
    EXPECT_FALSE(task_.isEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
}

TEST_F(CloudV2TaskEnabledRequestTest, ConcurrentExecuteCommonAndRequestsPreserveFinalIntent)
{
    BuildExecutionSq();
    MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&CaptureModel::BuildSqCq).stubs().will(invoke(+[](CaptureModel* model, Stream*) {
        model->refCount_++;
        return RT_ERROR_NONE;
    }));
    MOCKER_CPP(&CaptureModel::ExecuteModel)
        .stubs()
        .will(invoke(+[](CaptureModel* model, Stream*, int32_t, uint8_t, ExternalEventRefreshInfo*) {
            model->CaptureModelExecuteFinish(RT_ERROR_NONE);
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP(&CaptureModel::PostModelExecute)
        .stubs()
        .will(invoke(+[](CaptureModel* model, Stream*, ExternalEventRefreshInfo*) {
            model->GetGraphUpdateInfo().curApplyUpdateTask.clear();
            return RT_ERROR_NONE;
        }));
    std::atomic<uint32_t> failures{0U};
    std::vector<std::thread> workers;
    for (uint32_t worker = 0U; worker < 3U; ++worker) {
        workers.emplace_back([this, worker, &failures]() {
            if (rtCtxSetCurrent(context_) != RT_ERROR_NONE) {
                ++failures;
                return;
            }
            for (uint32_t iteration = 0U; iteration < 30U; ++iteration) {
                if (worker == 0U) {
                    failures += api_.ModelTaskDisable(tasks_[0]) != RT_ERROR_NONE ? 1U : 0U;
                    failures += api_.ModelTaskEnable(tasks_[0]) != RT_ERROR_NONE ? 1U : 0U;
                } else {
                    failures +=
                        model_->ExecuteCommon(rt_ut::UnwrapOrNull<Stream>(stream_), 0, 1U) != RT_ERROR_NONE ? 1U : 0U;
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    EXPECT_EQ(failures.load(), 0U);
    ASSERT_EQ(rtModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ASSERT_EQ(model_->ExecuteCommon(rt_ut::UnwrapOrNull<Stream>(stream_), 0, 1U), RT_ERROR_NONE);
    EXPECT_FALSE(tasks_[0]->isEnabled);
    EXPECT_EQ(model_->refCount_, 0U);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

class CloudV2ControlEnabledLaunchTest : public CloudV2CaptureModelUpdateTest {
protected:
    virtual void MockBatchSubmission() { MOCKER(BatchSendH2DAsyncTask).stubs().will(returnValue(RT_ERROR_NONE)); }

    virtual void MockModelExecution()
    {
        MOCKER_CPP(&CaptureModel::ExecuteModel)
            .stubs()
            .will(invoke(+[](CaptureModel* model, Stream*, int32_t, uint8_t, ExternalEventRefreshInfo*) {
                model->CaptureModelExecuteFinish(RT_ERROR_NONE);
                return RT_ERROR_NONE;
            }));
    }

    void SetUp() override
    {
        CloudV2CaptureModelUpdateTest::SetUp();
        ASSERT_EQ(rtCtxCreate(&context_, 0, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamCreate(&stream_, 0), RT_ERROR_NONE);
        Device* device = rt_ut::UnwrapOrNull<Stream>(stream_)->Device_();
        MOCKER_CPP_VIRTUAL(device, &Device::GetChipType).stubs().will(returnValue(CHIP_910_B_93));
        MockBatchSubmission();
    }

    void TearDown() override
    {
        EXPECT_NO_THROW(GlobalMockObject::verify());
        if (modelHandle_ != nullptr) {
            EXPECT_EQ(rtModelDestroy(modelHandle_), RT_ERROR_NONE);
        }
        if (event_ != nullptr) {
            EXPECT_EQ(rtEventDestroy(event_), RT_ERROR_NONE);
        }
        EXPECT_EQ(rtStreamDestroy(stream_), RT_ERROR_NONE);
        EXPECT_EQ(rtCtxDestroy(context_), RT_ERROR_NONE);
        CloudV2CaptureModelUpdateTest::TearDown();
    }

    void FinishCapture()
    {
        ASSERT_EQ(rtStreamEndCapture(stream_, &modelHandle_), RT_ERROR_NONE);
        model_ = static_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(modelHandle_));
        ASSERT_NE(model_, nullptr);
        for (Stream* stream : model_->StreamList_()) {
            for (uint16_t taskId : stream->GetDelayRecycleTaskId()) {
                captured_.push_back(stream->Device_()->GetTaskFactory()->GetTask(stream->Id_(), taskId));
            }
        }
        ASSERT_EQ(model_->BuildSqCq(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
        model_->CaptureModelExecuteFinish(RT_ERROR_NONE);
        MOCKER_CPP(&CaptureModel::BuildSqCq).stubs().will(invoke(+[](CaptureModel* model, Stream*) {
            model->refCount_++;
            return RT_ERROR_NONE;
        }));
        MockModelExecution();
        MOCKER_CPP(&CaptureModel::PostModelExecute)
            .stubs()
            .will(invoke(+[](CaptureModel* model, Stream*, ExternalEventRefreshInfo*) {
                model->GetGraphUpdateInfo().curApplyUpdateTask.clear();
                return RT_ERROR_NONE;
            }));
    }

    rtError_t Commit()
    {
        ScopeGuard clear([this]() { model_->GetGraphUpdateInfo().curApplyUpdateTask.clear(); });
        return model_->ExecuteCommon(rt_ut::UnwrapOrNull<Stream>(stream_), 0, 1U);
    }

    void CheckRoundTrip(const std::vector<TaskInfo*>& tasks)
    {
        std::vector<std::vector<rtStarsSqe_t>> originals;
        for (TaskInfo* task : tasks) {
            ASSERT_NE(task, nullptr);
            ASSERT_TRUE(model_->SupportsFixedTask(task));
            originals.emplace_back(static_cast<uint32_t>(task->sqeNum));
            const size_t bytes = task->sqeNum * sizeof(rtStarsSqe_t);
            ASSERT_EQ(
                memcpy_s(originals.back().data(), bytes, task->stream->GetHostSqeAddrByPos(task->pos), bytes), EOK);
            ASSERT_EQ(rtModelTaskDisable(task), RT_ERROR_NONE);
        }
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        for (TaskInfo* task : tasks) {
            const auto* sqes = reinterpret_cast<rtStarsSqe_t*>(task->stream->GetHostSqeAddrByPos(task->pos));
            for (uint32_t index = 0U; index < task->sqeNum; ++index) {
                EXPECT_EQ(sqes[index].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
                EXPECT_EQ(sqes[index].phSqe.wr_cqe, 0U);
            }
            ASSERT_EQ(rtModelTaskEnable(task), RT_ERROR_NONE);
        }
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        for (size_t index = 0U; index < tasks.size(); ++index) {
            TaskInfo* task = tasks[index];
            EXPECT_TRUE(task->isEnabled);
            EXPECT_EQ(
                memcmp(
                    originals[index].data(), task->stream->GetHostSqeAddrByPos(task->pos),
                    task->sqeNum * sizeof(rtStarsSqe_t)),
                0);
        }
    }

    rtContext_t context_{nullptr};
    rtStream_t stream_{nullptr};
    rtEvent_t event_{nullptr};
    rtModel_t modelHandle_{nullptr};
    CaptureModel* model_{nullptr};
    std::vector<TaskInfo*> captured_;
    ApiImpl api_;
};

TEST_F(CloudV2ControlEnabledLaunchTest, HardwareEventRestoresCqeWithoutReregisteringTasks)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    ASSERT_EQ(rtEventCreateExWithFlag(&event_, RT_EVENT_WITH_FLAG), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(event_, stream_), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(stream_, event_), RT_ERROR_NONE);
    FinishCapture();
    std::vector<TaskInfo*> tasks;
    for (TaskInfo* task : captured_) {
        if (task->type == TS_TASK_TYPE_EVENT_RECORD || task->type == TS_TASK_TYPE_STREAM_WAIT_EVENT) {
            tasks.push_back(task);
        }
    }
    ASSERT_EQ(tasks.size(), 2U);
    MOCKER_CPP(&Event::InsertRecordResetToMap).expects(never());
    MOCKER_CPP(&Event::InsertWaitToMap).expects(never());
    MOCKER_CPP(&Event::UpdateLatestRecord).expects(never());
    CheckRoundTrip(tasks);
}

TEST_F(CloudV2ControlEnabledLaunchTest, HardwareEventResetRestoresWithoutReregisteringTask)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    ASSERT_EQ(rtEventCreateExWithFlag(&event_, RT_EVENT_WITH_FLAG), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(event_, stream_), RT_ERROR_NONE);
    ASSERT_EQ(rt_ut::UnwrapOrNull<Event>(event_)->Reset(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    FinishCapture();
    std::vector<TaskInfo*> resets;
    for (TaskInfo* task : captured_) {
        if (task->type == TS_TASK_TYPE_EVENT_RESET) {
            resets.push_back(task);
        }
    }
    ASSERT_FALSE(resets.empty());
    MOCKER_CPP(&Event::InsertRecordResetToMap).expects(never());
    TaskInfo* const reset = resets.back();
    ASSERT_NO_FATAL_FAILURE(CheckRoundTrip({reset}));
    reset->type = TS_TASK_TYPE_DAVID_EVENT_RESET;
    EXPECT_FALSE(model_->SupportsFixedTask(reset));
    reset->type = TS_TASK_TYPE_EVENT_RESET;
}

TEST_F(CloudV2ControlEnabledLaunchTest, SoftwareEventRestoresEverySqeAndAuxiliaryProgram)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(false));
    ASSERT_EQ(rtEventCreateExWithFlag(&event_, RT_EVENT_WITH_FLAG), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(rtEventRecord(event_, stream_), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamWaitEvent(stream_, event_), RT_ERROR_NONE);
    FinishCapture();
    std::vector<TaskInfo*> tasks;
    for (TaskInfo* task : captured_) {
        if (task->type == TS_TASK_TYPE_CAPTURE_RECORD || task->type == TS_TASK_TYPE_CAPTURE_WAIT) {
            tasks.push_back(task);
        }
    }
    ASSERT_EQ(tasks.size(), 2U);
    TaskInfo* wait = tasks[0]->type == TS_TASK_TYPE_CAPTURE_WAIT ? tasks[0] : tasks[1];
    ASSERT_EQ(wait->sqeNum, MEM_WAIT_SQE_NUM);
    const void* program = wait->u.memWaitValueTask.funcCallSvmMem2;
    const size_t bytes = wait->u.memWaitValueTask.funCallMemSize2;
    std::vector<uint8_t> original(bytes);
    ASSERT_EQ(memcpy_s(original.data(), bytes, program, bytes), EOK);
    CheckRoundTrip(tasks);
    EXPECT_EQ(memcmp(original.data(), program, bytes), 0);
}

TEST_F(CloudV2TaskEnabledRequestTest, CallbackResetAssociationRecordsInternalTask)
{
    TaskInfo callback = {};
    callback.stream = tasks_[0]->stream;
    ASSERT_EQ(CallbackLaunchTaskInit(&callback, nullptr, nullptr, true, 17), RT_ERROR_NONE);
    EXPECT_EQ(callback.u.callbackLaunchTask.resetTask, nullptr);
    EXPECT_EQ(AttachCapturedCallbackTask(nullptr, nullptr, true), RT_ERROR_NONE);
    EXPECT_EQ(AttachCapturedCallbackTask(&callback, nullptr, true), RT_ERROR_INVALID_VALUE);
    TaskInfo reset = {};
    reset.type = TS_TASK_TYPE_EVENT_RESET;
    reset.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    reset.u.eventResetTaskInfo.eventid = 17;
    Stream otherCaptureStream(callback.stream->Device_(), 0);
    otherCaptureStream.SetModel(callback.stream->Model_());
    reset.stream = &otherCaptureStream;
    TaskInfo wait = {};
    callback.u.callbackLaunchTask.waitTask = &wait;
    ASSERT_EQ(AttachCapturedCallbackTask(&callback, &reset, true), RT_ERROR_NONE);
    EXPECT_EQ(callback.u.callbackLaunchTask.resetTask, &reset);
    EXPECT_EQ(callback.u.callbackLaunchTask.waitTask, &wait);
    ASSERT_EQ(CallbackLaunchTaskInit(&callback, nullptr, nullptr, false, 17), RT_ERROR_NONE);
    EXPECT_EQ(callback.u.callbackLaunchTask.resetTask, nullptr);
}

TEST_F(CloudV2ControlEnabledLaunchTest, HardwareEventReturnsCapturedWaitAndResetTasks)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    ASSERT_EQ(rtEventCreateWithFlag(&event_, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    Event* const event = rt_ut::UnwrapOrNull<Event>(event_);
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    TaskInfo* wait = nullptr;
    TaskInfo* reset = nullptr;
    ASSERT_EQ(event->Wait(stream, 0U, &wait), RT_ERROR_NONE);
    ASSERT_NE(wait, nullptr);
    EXPECT_EQ(wait->type, TS_TASK_TYPE_STREAM_WAIT_EVENT);
    ASSERT_EQ(event->Reset(stream, &reset), RT_ERROR_NONE);
    ASSERT_NE(reset, nullptr);
    EXPECT_EQ(reset->type, TS_TASK_TYPE_EVENT_RESET);
    EXPECT_EQ(wait->u.eventWaitTaskInfo.eventId, reset->u.eventResetTaskInfo.eventid);
    FinishCapture();
    EXPECT_NE(std::find(captured_.begin(), captured_.end(), wait), captured_.end());
    EXPECT_NE(std::find(captured_.begin(), captured_.end(), reset), captured_.end());
}

TEST_F(CloudV2ControlEnabledLaunchTest, HardwareEventClearsCapturedTaskOnFailureAndOutsideCapture)
{
    MOCKER(IsUseHardwareEvent).stubs().will(returnValue(true));
    ASSERT_EQ(rtEventCreateWithFlag(&event_, RT_EVENT_DDSYNC_NS), RT_ERROR_NONE);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    Event* const event = rt_ut::UnwrapOrNull<Event>(event_);
    TaskInfo staleTask = {};
    TaskInfo* task = &staleTask;
    EXPECT_EQ(event->Wait(nullptr, 0U, &task), RT_ERROR_STREAM_NULL);
    EXPECT_EQ(task, nullptr);
    task = &staleTask;
    EXPECT_EQ(event->Reset(nullptr, &task), RT_ERROR_STREAM_NULL);
    EXPECT_EQ(task, nullptr);
    task = &staleTask;
    EXPECT_EQ(event->Wait(stream, 0U, &task), RT_ERROR_NONE);
    EXPECT_EQ(task, nullptr);
    task = &staleTask;
    EXPECT_EQ(event->Reset(stream, &task), RT_ERROR_NONE);
    EXPECT_EQ(task, nullptr);
}

TEST_F(CloudV2ControlEnabledLaunchTest, BlockingHostFuncAssociatesWaitWhenEventCallbackAppendsTask)
{
    auto& manager = EventStateCallbackManager::Instance();
    const char* const name = "hostfunc_append_reset_after_wait";
    uint32_t appended = 0U;
    const rtEventStateCallback appendReset = [](Stream* stream, Event* event, EventStatePeriod period, void* args) {
        if (period == EventStatePeriod::EVENT_STATE_PERIOD_WAIT) {
            EXPECT_EQ(event->Reset(stream), RT_ERROR_NONE);
            ++*static_cast<uint32_t*>(args);
        }
    };
    ASSERT_EQ(
        manager.RegEventStateCallback(
            name, reinterpret_cast<void*>(appendReset), &appended, EventStateCallbackType::RT_EVENT_STATE_CALLBACK),
        RT_ERROR_NONE);
    const ScopeGuard unregister([&]() {
        EXPECT_EQ(
            manager.RegEventStateCallback(name, nullptr, nullptr, EventStateCallbackType::RT_EVENT_STATE_CALLBACK),
            RT_ERROR_NONE);
    });
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    EXPECT_EQ(
        api_.StarsLaunchEventProc(
            rt_ut::UnwrapOrNull<Stream>(stream_), +[](void*) {}, nullptr, 12345U),
        RT_ERROR_NONE);
    FinishCapture();
    EXPECT_EQ(appended, 1U);
    TaskInfo* callback = nullptr;
    TaskInfo* wait = nullptr;
    std::vector<TaskInfo*> resets;
    for (TaskInfo* task : captured_) {
        if (task->type == TS_TASK_TYPE_HOSTFUNC_CALLBACK) {
            callback = task;
        } else if (task->type == TS_TASK_TYPE_STREAM_WAIT_EVENT) {
            wait = task;
        } else if (task->type == TS_TASK_TYPE_EVENT_RESET) {
            resets.push_back(task);
        }
    }
    ASSERT_NE(callback, nullptr);
    ASSERT_NE(wait, nullptr);
    EXPECT_EQ(callback->u.callbackLaunchTask.waitTask, wait);
    ASSERT_EQ(resets.size(), 2U);
    EXPECT_EQ(callback->u.callbackLaunchTask.resetTask, resets.back());
    EXPECT_NE(callback->u.callbackLaunchTask.resetTask, resets.front());
}

TEST_F(CloudV2ControlEnabledLaunchTest, BlockingHostFuncRestoresCallbackWaitAndReset)
{
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    ASSERT_EQ(
        api_.StarsLaunchEventProc(
            rt_ut::UnwrapOrNull<Stream>(stream_), +[](void*) {}, nullptr, 12345U),
        RT_ERROR_NONE);
    FinishCapture();
    TaskInfo* callback = nullptr;
    for (TaskInfo* task : captured_) {
        if (task->type == TS_TASK_TYPE_HOSTFUNC_CALLBACK) {
            ASSERT_EQ(callback, nullptr);
            callback = task;
        }
    }
    ASSERT_NE(callback, nullptr);
    ASSERT_TRUE(callback->u.callbackLaunchTask.isBlock);
    TaskInfo* const wait = callback->u.callbackLaunchTask.waitTask;
    TaskInfo* const reset = callback->u.callbackLaunchTask.resetTask;
    ASSERT_NE(wait, nullptr);
    ASSERT_NE(reset, nullptr);
    EXPECT_EQ(reset->type, TS_TASK_TYPE_EVENT_RESET);
    EXPECT_EQ(wait->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    EXPECT_EQ(reset->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    callback->u.callbackLaunchTask.resetTask = nullptr;
    EXPECT_TRUE(model_->SupportsFixedTask(callback));
    callback->u.callbackLaunchTask.resetTask = reset;
    ASSERT_TRUE(model_->SupportsFixedTask(callback));
    const std::vector<TaskInfo*> group = {callback, wait, reset};
    std::vector<rtStarsSqe_t> originals(group.size());
    for (size_t index = 0U; index < group.size(); ++index) {
        ASSERT_EQ(group[index]->sqeNum, 1U);
        ASSERT_EQ(
            memcpy_s(
                &originals[index], sizeof(rtStarsSqe_t), group[index]->stream->GetHostSqeAddrByPos(group[index]->pos),
                sizeof(rtStarsSqe_t)),
            EOK);
    }
    MOCKER_CPP(&Event::InsertRecordResetToMap).expects(never());
    MOCKER_CPP(&Event::InsertWaitToMap).expects(never());
    for (uint32_t round = 0U; round < 2U; ++round) {
        ASSERT_EQ(rtModelTaskDisable(callback), RT_ERROR_NONE);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        EXPECT_FALSE(callback->isEnabled);
        for (TaskInfo* member : group) {
            const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(member->stream->GetHostSqeAddrByPos(member->pos));
            EXPECT_EQ(sqe->commonSqe.sqeHeader.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(sqe->commonSqe.sqeHeader.wr_cqe, 0U);
        }
        if (round == 1U) {
            rtTaskParams params = {};
            ASSERT_EQ(rtModelTaskGetParams(callback, &params), RT_ERROR_NONE);
            params.hostTaskParams.userData = callback;
            ASSERT_EQ(rtModelTaskSetParams(callback, &params), RT_ERROR_NONE);
            const uint64_t address = RtPtrToValue(callback);
            originals[0].callbackSqe.fndata_low = static_cast<uint32_t>(address);
            originals[0].callbackSqe.fndata_high = static_cast<uint16_t>(address >> 32U);
        }
        ASSERT_EQ(rtModelTaskEnable(callback), RT_ERROR_NONE);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        EXPECT_TRUE(callback->isEnabled);
        if (round == 1U) {
            ASSERT_FALSE(callback->updateInfo->updateQueue.empty());
            EXPECT_TRUE(callback->updateInfo->updateQueue.back().hasParams);
            EXPECT_EQ(callback->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
        }
        for (size_t index = 0U; index < group.size(); ++index) {
            EXPECT_EQ(
                memcmp(
                    &originals[index], group[index]->stream->GetHostSqeAddrByPos(group[index]->pos),
                    sizeof(rtStarsSqe_t)),
                0);
        }
    }
    for (TaskInfo* member : {wait, reset}) {
        uint32_t enabled = 99U;
        EXPECT_EQ(api_.ModelTaskGetEnabled(member, &enabled), RT_ERROR_INVALID_VALUE);
        EXPECT_EQ(enabled, 99U);
        ASSERT_NE(member->updateInfo, nullptr);
        EXPECT_NE(member->updateInfo->latestValidSqe, nullptr);
    }
    EXPECT_NE(callback->updateInfo->latestValidSqe, nullptr);
    EXPECT_EQ(api_.ModelTaskDisable(wait), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
}

class CloudV2StaticTaskUpdateTest : public CloudV2TaskEnabledRequestTest {
protected:
    void CheckStaticDisableOrder(CaptureUpdateLayout layout, bool setFirst)
    {
        if (layout == CaptureUpdateLayout::STATIC) {
            CacheParams(tasks_[1]);
            ASSERT_EQ(rtModelUpdate(modelHandle_), RT_ERROR_NONE);
        } else if (layout == CaptureUpdateLayout::DYNAMIC) {
            model_->updateLayout_ = layout;
        }
        ASSERT_EQ(model_->GetUpdateLayout(), layout);
        TaskInfo* task = tasks_[0];
        Stream* stream = task->stream;
        const uint16_t taskId = task->id;
        const size_t taskCount = stream->GetDelayRecycleTaskId().size();
        if (setFirst) {
            CacheParams(task);
        }
        ASSERT_EQ(rtModelTaskDisable(task), RT_ERROR_NONE);
        if (!setFirst) {
            CacheParams(task);
        }
        EXPECT_EQ(GetLatestTaskEnabled(task), 0U);
        EXPECT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
        MOCKER(UpdateKernelParams).expects(never());
        if (layout == CaptureUpdateLayout::DYNAMIC) {
            const auto pending = model_->GetGraphUpdateInfo().updateTask;
            MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
            EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_MODEL_UPDATE_FAILED);
            EXPECT_EQ(model_->GetUpdateLayout(), layout);
            EXPECT_EQ(stream->GetDelayRecycleTaskId().size(), taskCount);
            EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask, pending);
            EXPECT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
            EXPECT_EQ(GetLatestTaskEnabled(task), 0U);
            EXPECT_TRUE(task->updateInfo->latestParams.isValid);
            return;
        }
        if ((layout == CaptureUpdateLayout::UNSELECTED) && setFirst) {
            ASSERT_EQ(api_.ModelTaskDisable(tasks_[1]), RT_ERROR_NONE);
            ASSERT_EQ(api_.ModelTaskEnable(tasks_[1]), RT_ERROR_NONE);
        }
        MOCKER_CPP(&CaptureModel::SupportsFixedTask).expects(never());
        ASSERT_EQ(rtModelUpdate(modelHandle_), RT_ERROR_NONE);
        tasks_[0] = nullptr;
        EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::READY);
        EXPECT_EQ(stream->GetDelayRecycleTaskId().size(), taskCount - 1U);
        for (uint16_t remainingId : stream->GetDelayRecycleTaskId()) {
            EXPECT_NE(remainingId, taskId);
        }
        EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
        EXPECT_EQ(GetLatestTaskEnabled(tasks_[1]), 1U);
        EXPECT_EQ(tasks_[1]->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
        EXPECT_EQ(rtModelTaskEnable(tasks_[1]), RT_GET_EXT_ERRCODE(RT_ERROR_INVALID_VALUE));
        EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
        EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
        EXPECT_EQ(rtModelUpdate(modelHandle_), RT_GET_EXT_ERRCODE(RT_ERROR_MODEL_UPDATE_FAILED));
    }
};

TEST_F(CloudV2StaticTaskUpdateTest, UnselectedSetDisableRemovesDisabledTask)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::UNSELECTED, true);
}

TEST_F(CloudV2StaticTaskUpdateTest, UnselectedDisableSetRemovesDisabledTask)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::UNSELECTED, false);
}

TEST_F(CloudV2StaticTaskUpdateTest, StaticSetDisableRemovesDisabledTask)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::STATIC, true);
}

TEST_F(CloudV2StaticTaskUpdateTest, StaticDisableSetRemovesDisabledTask)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::STATIC, false);
}

TEST_F(CloudV2StaticTaskUpdateTest, DynamicSetDisableRejectsStaticUpdate)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::DYNAMIC, true);
}

TEST_F(CloudV2StaticTaskUpdateTest, DynamicDisableSetRejectsStaticUpdate)
{
    CheckStaticDisableOrder(CaptureUpdateLayout::DYNAMIC, false);
}

TEST_F(CloudV2StaticTaskUpdateTest, CancelledToggleDoesNotSelectStaticLayout)
{
    TaskUpdateInfo* originalUpdate = tasks_[0]->updateInfo;
    tasks_[0]->updateInfo = nullptr;
    ScopeGuard restoreUpdate([this, originalUpdate]() {
        TaskUpdateInfoFree(tasks_[0]);
        tasks_[0]->updateInfo = originalUpdate;
    });
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ASSERT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_NONE);
    MOCKER_CPP(&CaptureModel::SupportsFixedTask).expects(never());
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    ASSERT_EQ(rtModelUpdate(modelHandle_), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[0]), 1U);
    EXPECT_NE(tasks_[0]->updateInfo, nullptr);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(CloudV2StaticTaskUpdateTest, NoOpDynamicUpdateFaultsModel)
{
    model_->updateLayout_ = CaptureUpdateLayout::DYNAMIC;
    model_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    EXPECT_EQ(rtModelUpdate(modelHandle_), RT_GET_EXT_ERRCODE(RT_ERROR_MODEL_UPDATE_FAILED));
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(api_.ModelTaskEnable(tasks_[0]), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(tasks_[0]->updateInfo->latestEnabled, 1U);
    EXPECT_TRUE(tasks_[0]->isEnabled);
}

TEST_F(CloudV2StaticTaskUpdateTest, RunningModelRejectsUpdateBeforeRebuild)
{
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    const size_t taskCount = tasks_[0]->stream->GetDelayRecycleTaskId().size();
    MOCKER_CPP(&CaptureModel::IsCaptureModelRunningAfterPoll).stubs().will(returnValue(true));
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_MODEL_UPDATE_FAILED);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(tasks_[0]->stream->GetDelayRecycleTaskId().size(), taskCount);
}

TEST_F(CloudV2StaticTaskUpdateTest, FailedRebuildFaultsModelWithoutCommittingStaticLayout)
{
    ASSERT_EQ(api_.ModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(once()).will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(RtUtestTaskStateErrmsgFixture, StaticLayoutKeepsOriginalDisableTypeRestrictions)
{
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    TaskInfo* task = tasks_[0];
    const auto originalType = task->type;
    const auto originalFlag = task->updateFlag;
    const auto originalTaskId = task->id;
    const auto originalModelId = model_->id_;
    const auto originalStreamId = stream_.streamId_;
    ScopeGuard restoreTask(
        [this, task, originalType, originalFlag, originalTaskId, originalModelId, originalStreamId]() {
            task->type = originalType;
            task->updateFlag = originalFlag;
            task->id = originalTaskId;
            model_->id_ = originalModelId;
            stream_.streamId_ = originalStreamId;
        });
    constexpr uint32_t TEST_MODEL_ID = 17U;
    constexpr int32_t TEST_STREAM_ID = 23;
    model_->id_ = TEST_MODEL_ID;
    stream_.streamId_ = TEST_STREAM_ID;
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    const std::pair<tsTaskType_t, uint16_t> cases[] = {
        {TS_TASK_TYPE_MEMCPY, 47U}, {TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, 59U}};
    for (const auto& entry : cases) {
        model_->ClearGraphUpdateTask();
        model_->SetCaptureModelStatus(RtCaptureModelStatus::READY);
        task->updateInfo->latestEnabled = 1U;
        task->type = entry.first;
        task->id = entry.second;
        if (task->type == TS_TASK_TYPE_MEMCPY) {
            task->u.memcpyAsyncTaskInfo.copyMethod = static_cast<uint8_t>(rtAsyncCpyMethod::RT_ASYNC_CPY);
            task->u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_DEVICE_TO_DEVICE;
            task->u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_SDMA;
        }
        ASSERT_EQ(api_.ModelTaskDisable(task), RT_ERROR_NONE);
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
        EXPECT_EQ(task->updateInfo->latestEnabled, 0U);
        EXPECT_EQ(task->updateFlag, originalFlag);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(task), 1U);
        ut::ClearErrMsgIfEnabled();
        EXPECT_EQ(api_.ModelUpdate(model_), RT_ERROR_INVALID_VALUE);
        ut::ExpectErrMsgFieldsIfEnabled(
            "EE1017",
            {"Updating the capture model failed. Parameter task is invalid",
             "cannot be disabled in static update mode, task_type=", "Supported task types are TASK_KERNEL(1)",
             RtFmtMsg(
                 "The task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u)", entry.second, TEST_STREAM_ID,
                 TEST_MODEL_ID)},
            {"Parameter taskType is invalid", "..", "EE9999"});
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(task), 1U);
        EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
    }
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

TEST_F(CloudV2TaskEnabledRequestTest, rtModelTaskGetEnabled_Success)
{
    uint32_t enabled = 9U;
    EXPECT_EQ(rtModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 1U);
    ASSERT_EQ(rtModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    ASSERT_TRUE(tasks_[0]->isEnabled);
    EXPECT_EQ(rtModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 0U);
}

TEST_F(CloudV2TaskEnabledRequestTest, GetEnabledRejectsInternalTaskWithoutChangingOutput)
{
    TaskInfo task = {};
    task.stream = tasks_[0]->stream;
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_INNER);
    uint32_t enabled = 9U;
    EXPECT_EQ(rtModelTaskGetEnabled(&task, &enabled), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(enabled, 9U);
}

TEST_F(CloudV2TaskEnabledRequestTest, GetEnabledAllowsUnmappedTaskType)
{
    TaskInfo task = {};
    task.stream = tasks_[0]->stream;
    task.type = TS_TASK_TYPE_STREAM_ACTIVE;
    task.typeName = "STREAM_ACTIVE";
    task.taskOwner = static_cast<uint8_t>(TaskOwner::RT_TASK_USER);
    rtTaskType type = RT_TASK_KERNEL;
    ASSERT_EQ(rtTaskGetType(&task, &type), RT_ERROR_NONE);
    ASSERT_EQ(type, RT_TASK_DEFAULT);

    for (const bool enabled : {false, true}) {
        SCOPED_TRACE(enabled);
        task.isEnabled = enabled;
        uint32_t actualEnabled = 9U;
        ASSERT_EQ(rtModelTaskGetEnabled(&task, &actualEnabled), RT_ERROR_NONE);
        EXPECT_EQ(actualEnabled, static_cast<uint32_t>(enabled));
        EXPECT_EQ(task.updateInfo, nullptr);
    }

    TaskUpdateInfo updateInfo{};
    task.updateInfo = &updateInfo;
    task.isEnabled = 1U;
    updateInfo.latestEnabled = false;
    uint32_t enabled = 9U;
    ASSERT_EQ(rtModelTaskGetEnabled(&task, &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 0U);
    EXPECT_TRUE(task.isEnabled);
    EXPECT_FALSE(updateInfo.latestEnabled);
    EXPECT_TRUE(updateInfo.updateQueue.empty());
}

TEST_F(CloudV2TaskEnabledRequestTest, GetEnabledAllowsSubCaptureModelWithoutAllowingUpdates)
{
    ASSERT_EQ(rtModelTaskDisable(tasks_[0]), RT_ERROR_NONE);
    const bool originalSubCapture = model_->IsSubCaptureModel();
    ScopeGuard restoreModel([this, originalSubCapture]() { model_->isSubCaptureModel_ = originalSubCapture; });
    model_->SetSubCaptureModelEnable();

    uint32_t enabled = 9U;
    ASSERT_EQ(rtModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 0U);
    EXPECT_TRUE(tasks_[0]->isEnabled);
    ASSERT_EQ(rtModelTaskGetEnabled(tasks_[1], &enabled), RT_ERROR_NONE);
    EXPECT_EQ(enabled, 1U);

    EXPECT_EQ(rtModelTaskDisable(tasks_[1]), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtModelTaskEnable(tasks_[0]), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(tasks_[0]->updateInfo->latestEnabled);
    EXPECT_EQ(GetLatestTaskEnabled(tasks_[1]), 1U);
}

TEST_F(CloudV2TaskEnabledRequestTest, GetEnabledRejectsMissingModelWithoutChangingOutput)
{
    Stream* const stream = tasks_[0]->stream;
    Model* const originalModel = stream->Model_();
    ScopeGuard restoreModel([stream, originalModel]() { stream->SetModel(originalModel); });
    stream->SetModel(nullptr);

    uint32_t enabled = 9U;
    EXPECT_EQ(api_.ModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_MODEL_NULL);
    EXPECT_EQ(enabled, 9U);
}

TEST_F(CloudV2TaskEnabledRequestTest, GetEnabledRejectsNonCaptureModelWithoutChangingOutput)
{
    Model normalModel(RT_MODEL_NORMAL);
    Stream* const stream = tasks_[0]->stream;
    Model* const originalModel = stream->Model_();
    ScopeGuard restoreModel([stream, originalModel]() { stream->SetModel(originalModel); });
    stream->SetModel(&normalModel);

    uint32_t enabled = 9U;
    EXPECT_EQ(api_.ModelTaskGetEnabled(tasks_[0], &enabled), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(enabled, 9U);
    EXPECT_EQ(rtModelTaskGetEnabled(tasks_[0], &enabled), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(enabled, 9U);
}

TEST_F(CloudV2CaptureModelUpdateTest, GetEnabledRejectsMissingStreamWithoutChangingOutput)
{
    TaskInfo task = {};
    uint32_t enabled = 9U;
    EXPECT_EQ(rtModelTaskGetEnabled(&task, &enabled), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(enabled, 9U);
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
        captureModel->updateLayout_ = CaptureUpdateLayout::STATIC;
        const tsTaskType_t originalType = taskInfo->type;
        const char* const originalName = taskInfo->typeName;
        const uint8_t originalUpdateFlag = taskInfo->updateFlag;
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
        EXPECT_EQ(taskInfo->updateFlag, originalUpdateFlag);
        EXPECT_EQ(GetLatestTaskEnabled(taskInfo), 0U);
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

TEST_F(CloudV2CaptureModelUpdateTest, rtModelTaskDisable_RegistersMemcpyRequests)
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
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelTaskDisable(inputTasks[1]);
    EXPECT_EQ(ret, RT_ERROR_NONE);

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

    auto* const captureModel = dynamic_cast<CaptureModel*>(rt_ut::UnwrapOrNull<Model>(model));
    ASSERT_NE(captureModel, nullptr);
    auto* const task = static_cast<TaskInfo*>(inputTasks[0]);
    auto& graph = captureModel->GetGraphUpdateInfo();
    const uint32_t launchCount = graph.launchCnt;
    EXPECT_EQ(captureModel->CheckUpdateTask(), RT_ERROR_MODEL_EXE_FAILED);
    ret = rtModelExecute(model, exeStream, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_MODEL_EXECUTE);
    EXPECT_EQ(captureModel->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    EXPECT_EQ(graph.updateTask.count(task), 1U);
    EXPECT_TRUE(graph.curApplyUpdateTask.empty());
    EXPECT_EQ(graph.launchCnt, launchCount);
    EXPECT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));

    ret = rtModelUpdate(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // 测试update时归还sqAddr_的场景
    ret = rtModelExecute(model, exeStream, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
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
rtError_t sdmaHostAllocationError910B = RT_ERROR_NONE;
bool sdmaNullHostAllocation910B = false;
rtError_t sdmaHostFreeError910B = RT_ERROR_NONE;

rtError_t AllocateSdmaUpdate910B(Driver*, void** address, uint64_t size, uint32_t, uint16_t, uint32_t)
{
    if (sdmaHostAllocationError910B != RT_ERROR_NONE) {
        return sdmaHostAllocationError910B;
    }
    if (sdmaNullHostAllocation910B) {
        *address = nullptr;
        return RT_ERROR_NONE;
    }
    *address = std::malloc(size);
    return (*address == nullptr) ? RT_ERROR_MEMORY_ALLOCATION : RT_ERROR_NONE;
}

rtError_t FreeSdmaUpdate910B(Driver*, void* address)
{
    std::free(address);
    return sdmaHostFreeError910B;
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
        sdmaHostAllocationError910B = RT_ERROR_NONE;
        sdmaNullHostAllocation910B = false;
        sdmaHostFreeError910B = RT_ERROR_NONE;
        ASSERT_EQ(rtStreamCreate(&streamHandle_, 0), RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);
        model_ = std::make_unique<CaptureModel>();
        model_->context_ = stream_->Context_();
        model_->executedTimesSvm_ = &executedTimesSvm_;
        stream_->SetModel(model_.get());
        task_.stream = stream_;
        task_.type = TS_TASK_TYPE_MEMCPY;
        task_.isEnabled = 1U;
        task_.updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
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
        const size_t bytes = capture_.originalParams.count;
        capture_.originalMemsetParams = {oldDst_, 0, bytes, 1U};
        task_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;
        auto queryDevice = +[](Driver*, const void*, rtPtrAttributes_t* attr) -> rtError_t {
            *attr = {};
            attr->location.type = RT_MEMORY_LOC_DEVICE;
            return RT_ERROR_NONE;
        };
        MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::PtrGetAttributes).stubs().will(invoke(queryDevice));
    }

    void EnableD32MemsetCapture()
    {
        EnableMemsetCapture();
        capture_.originalMemsetParams = {oldDst_, static_cast<int32_t>(0x11223344U), 16U, 4U};
    }

    rtError_t SetMemsetParams(int32_t value, size_t count)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {newDst_, value, count, 1U};
        return CacheMemsetTaskParams(task_, params);
    }

    rtError_t SetD32MemsetParams(uint32_t value, size_t count)
    {
        rtTaskParams params = {};
        params.type = RT_TASK_MEMSET;
        params.memsetTaskParams = {newDst_, static_cast<int32_t>(value), count, 4U};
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

    void CheckPartialHostTransfer()
    {
        Driver* const driver = stream_->Device_()->Driver_();
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
            .stubs()
            .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).stubs().will(invoke(ConvertPcieUpdate910B));
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(returnValue(RT_ERROR_NONE));
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        ASSERT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
        const auto& head = update_.updateQueue.front().memcpyInfo;
        const auto& tail = childUpdate_.updateQueue.front().memcpyInfo;
        ASSERT_EQ(head.count, 32U);
        EXPECT_EQ(tail.count, 8U);
        EXPECT_EQ(tail.dst, newDst_ + 32U);
        EXPECT_EQ(tail.src, static_cast<char*>(head.src) + 32U);
        EXPECT_EQ(tail.memsetSource, head.memsetSource);
        EXPECT_EQ(tail.copyType, RT_MEMCPY_DIR_H2D);
    }

    std::weak_ptr<void> QueueMemberUpdate(TaskInfo* const member, const uint32_t launchNo, const uint64_t count)
    {
        TaskUpdateItem item = {};
        item.hasParams = true;
        item.launchNo = launchNo;
        item.hostSqeBuffer = std::make_shared<rtStarsSqe_t>();
        const size_t offset = (member == &child_) ? 40U : 0U;
        item.memcpyInfo.src = newSrc_ + offset;
        item.memcpyInfo.dst = newDst_ + offset;
        item.memcpyInfo.count = count;
        EXPECT_EQ(EnqueueTaskUpdate(member, item), RT_ERROR_NONE);
        return item.hostSqeBuffer;
    }

    void CompleteGroupLaunch(const uint32_t launchNo)
    {
        GraphUpdateInfo& graphUpdate = model_->GetGraphUpdateInfo();
        graphUpdate.launchCnt = launchNo;
        graphUpdate.curApplyUpdateTask.insert(&task_);
        TaskInfo endGraphTask = {};
        endGraphTask.stream = stream_;
        endGraphTask.bindFlag = 1U;
        ASSERT_EQ(AttachGraphUpdateRes(&endGraphTask, model_.get()), RT_ERROR_NONE);
        ASSERT_NE(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
        EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask->size(), 1U);
        EXPECT_TRUE(graphUpdate.curApplyUpdateTask.empty());
        DoCompleteSuccessForEndGraphNotifyWaitTask(&endGraphTask, 0U);
        EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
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
    alignas(uint32_t) char newDst_[100] = {};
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

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32RestoresOneWordTailAfterFullBlock)
{
    AddChildSlot();
    EnableD32MemsetCapture();
    child_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;
    Driver* const driver = stream_->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr)
        .stubs()
        .will(invoke(+[](Driver*, uint64_t src, uint64_t, uint64_t size, DMA_ADDR* dma) {
            dma->phyAddr.src = RtValueToPtr<void*>(src);
            dma->fixed_size = size;
            return RT_ERROR_NONE;
        }));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(returnValue(RT_ERROR_NONE));
    std::vector<std::shared_ptr<void>> guards(1);
    std::vector<std::shared_ptr<void>> childGuards(1, std::make_shared<int>(0));
    std::weak_ptr<void> oldTail = childGuards.front();
    task_.u.memcpyAsyncTaskInfo.guardMemVec = &guards;
    child_.u.memcpyAsyncTaskInfo.guardMemVec = &childGuards;
    ScopeGuard restore([this]() {
        task_.u.memcpyAsyncTaskInfo.guardMemVec = nullptr;
        child_.u.memcpyAsyncTaskInfo.guardMemVec = nullptr;
    });
    const size_t block = capture_.singleMaxSize;
    const size_t blockWords = block / sizeof(uint32_t);
    for (const size_t words : {blockWords - 1U, blockWords, blockWords + 1U, size_t{0}, blockWords + 1U}) {
        SCOPED_TRACE(words);
        ASSERT_EQ(SetD32MemsetParams(0x89ABCDEFU, words), RT_ERROR_NONE);
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        ASSERT_EQ(model_->PrepareTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
        ASSERT_EQ(srcs.size(), 2U);
        const auto& head = update_.updateQueue.front().memcpyInfo;
        const auto& tail = childUpdate_.updateQueue.front().memcpyInfo;
        EXPECT_EQ(head.count, std::min(words * sizeof(uint32_t), block));
        EXPECT_EQ(tail.count, words > blockWords ? sizeof(uint32_t) : 0U);
        if (words > blockWords) {
            ASSERT_EQ(tail.src, head.src);
            EXPECT_EQ(*static_cast<const uint32_t*>(tail.src), 0x89ABCDEFU);
            EXPECT_EQ(tail.dst, newDst_ + block);
            ASSERT_TRUE(tail.copyType.has_value());
            EXPECT_EQ(*tail.copyType, RT_MEMCPY_DIR_H2D);
            EXPECT_EQ(static_cast<rtStarsSqe_t*>(srcs[1])->pcieDmaSqe.header.type, RT_STARS_SQE_TYPE_PCIE_DMA);
            EXPECT_EQ(tail.dmaAddr.fixed_size, 4U);
        }
        // Completion must use the queued launch even when the graph parameter cache is unavailable.
        update_.latestParams = {};
        childUpdate_.latestParams = {};
        PopCompletedUpdateItems(&task_, 1U);
        EXPECT_EQ(guards.front().get(), words != 0U ? task_.u.memcpyAsyncTaskInfo.src : nullptr);
        EXPECT_TRUE(childUpdate_.updateQueue.empty());
        EXPECT_TRUE(oldTail.expired());
        EXPECT_EQ(childGuards.front().get(), words > blockWords ? guards.front().get() : nullptr);
    }
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD8UpdateContinuesCapturedHostTransfer)
{
    AddChildSlot();
    EnableMemsetCapture();
    child_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;
    childUpdate_.latestParams.type = RT_TASK_MEMSET;
    ASSERT_EQ(SetMemsetParams(0x5a, 40U), RT_ERROR_NONE);
    CheckPartialHostTransfer();
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32UpdateContinuesPartialHostTransfer)
{
    AddChildSlot();
    EnableD32MemsetCapture();
    child_.u.memcpyAsyncTaskInfo.copyKind = RT_MEMCPY_HOST_TO_DEVICE;
    childUpdate_.latestParams.type = RT_TASK_MEMSET;
    ASSERT_EQ(SetD32MemsetParams(0x89ABCDEFU, 10U), RT_ERROR_NONE);
    CheckPartialHostTransfer();
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncCompletesPartialHostTransfer)
{
    MOCKER(MemcopyAsync)
        .stubs()
        .will(invoke(+[](void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t, Stream*,
                         uint64_t* actual, const std::shared_ptr<void>&, const rtTaskCfgInfo_t*,
                         const rtD2DAddrCfgInfo_t*, MemcpyCaptureArgs*) {
            *actual = std::min<uint64_t>(size, 6U);
            return memcpy_s(dst, destMax, src, *actual) == EOK ? RT_ERROR_NONE : RT_ERROR_SEC_HANDLE;
        }));
    uint32_t dst[4] = {};
    ASSERT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_NONE);
    for (uint32_t word : dst) {
        EXPECT_EQ(word, 0x12345678U);
    }
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncRejectsZeroActualTransfer)
{
    MOCKER(MemcopyAsync)
        .stubs()
        .will(invoke(+[](void*, uint64_t, const void*, uint64_t, rtMemcpyKind_t, Stream*, uint64_t* actual,
                         const std::shared_ptr<void>&, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*,
                         MemcpyCaptureArgs*) {
            *actual = 0U;
            return RT_ERROR_NONE;
        }));
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_DRV_ERR);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncRejectsActualTransferBeyondRequest)
{
    MOCKER(MemcopyAsync)
        .stubs()
        .will(invoke(+[](void*, uint64_t, const void*, uint64_t size, rtMemcpyKind_t, Stream*, uint64_t* actual,
                         const std::shared_ptr<void>&, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*,
                         MemcpyCaptureArgs*) {
            *actual = size + 1U;
            return RT_ERROR_NONE;
        }));
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_DRV_ERR);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncPropagatesMemcpyFailure)
{
    MOCKER(MemcopyAsync).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_DRV_ERR);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncPropagatesHostAllocationFailure)
{
    sdmaHostAllocationError910B = RT_ERROR_MEMORY_ALLOCATION;
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_MEMORY_ALLOCATION);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncRejectsNullHostAllocation)
{
    sdmaNullHostAllocation910B = true;
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_MEMORY_ALLOCATION);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32AsyncIgnoresHostFreeFailureAfterCopy)
{
    MOCKER(MemcopyAsync)
        .stubs()
        .will(invoke(+[](void*, uint64_t, const void*, uint64_t size, rtMemcpyKind_t, Stream*, uint64_t* actual,
                         const std::shared_ptr<void>&, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*,
                         MemcpyCaptureArgs*) {
            *actual = size;
            return RT_ERROR_NONE;
        }));
    sdmaHostFreeError910B = RT_ERROR_DRV_ERR;
    uint32_t dst[4] = {};
    EXPECT_EQ(MemsetD32OnDeviceByMemcpy(dst, sizeof(dst), 0x12345678U, 4U, stream_, true), RT_ERROR_NONE);
}

TEST_F(SdmaMemcpyUpdate910BTest, MemsetD32CachesElementCountAndFullPattern)
{
    EnableD32MemsetCapture();
    ASSERT_EQ(SetD32MemsetParams(0x11223344U, 16U), RT_ERROR_NONE);
    rtTaskParams cached = {};
    ASSERT_EQ(GetMemsetTaskParams(&task_, &cached), RT_ERROR_NONE);
    EXPECT_EQ(cached.memsetTaskParams.count, 16U);
    EXPECT_EQ(cached.memsetTaskParams.elementSize, 4U);
    ASSERT_NE(capture_.pendingMemsetSource, nullptr);
    const auto* const source = static_cast<const uint32_t*>(capture_.pendingMemsetSource.get());
    EXPECT_EQ(source[0], 0x11223344U);
    EXPECT_EQ(source[15], 0x11223344U);

    rtTaskParams invalid = {};
    invalid.type = RT_TASK_MEMSET;
    invalid.memsetTaskParams = {newDst_, 0x55667788, 16U, 1U};
    EXPECT_EQ(CacheMemsetTaskParams(task_, invalid), RT_ERROR_INVALID_VALUE);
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
    update_.latestParams = {};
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

TEST_F(SdmaMemcpyUpdate910BTest, MemcpyCompletionPreservesUnrelatedGuard)
{
    std::vector<std::shared_ptr<void>> guards = {std::make_shared<int>(1)};
    std::weak_ptr<void> original = guards.front();
    task_.u.memcpyAsyncTaskInfo.guardMemVec = &guards;
    ScopeGuard restore([this]() { task_.u.memcpyAsyncTaskInfo.guardMemVec = nullptr; });
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_NONE);
    PopCompletedUpdateItems(&task_, 1U);
    EXPECT_TRUE(update_.updateQueue.empty());
    EXPECT_FALSE(original.expired());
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
        rt_ut::UnwrapOrNull<Stream>(childStreamHandle)->SetModel(nullptr);
        EXPECT_EQ(rtStreamDestroy(childStreamHandle), RT_ERROR_NONE);
    });
    Stream* const childStream = rt_ut::UnwrapOrNull<Stream>(childStreamHandle);
    ASSERT_NE(childStream, nullptr);
    ASSERT_NE(childStream->Id_(), stream_->Id_());
    childStream->SetModel(model_.get());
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
    PopCompletedTaskGroupUpdateItems(&task_, 1U);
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
    PopCompletedTaskGroupUpdateItems(&task_, 1U);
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
    PopCompletedTaskGroupUpdateItems(&task_, 1U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.src, newSrc_);
    EXPECT_TRUE(update_.updateQueue.empty());
}

TEST_F(SdmaMemcpyUpdate910BTest, EndGraphCompletionDrainsEachMembersCompletedLaunches)
{
    AddChildSlot();
    const auto ownerBuffer = QueueMemberUpdate(&task_, 2U, 30U);
    const auto firstChildBuffer = QueueMemberUpdate(&child_, 1U, 10U);
    const auto secondChildBuffer = QueueMemberUpdate(&child_, 3U, 20U);
    const auto futureChildBuffer = QueueMemberUpdate(&child_, 5U, 25U);

    CompleteGroupLaunch(2U);
    EXPECT_FALSE(ownerBuffer.expired());
    EXPECT_EQ(update_.latestValidSqe, ownerBuffer.lock());
    EXPECT_TRUE(firstChildBuffer.expired());
    EXPECT_FALSE(secondChildBuffer.expired());
    EXPECT_FALSE(futureChildBuffer.expired());
    EXPECT_TRUE(update_.updateQueue.empty());
    ASSERT_EQ(childUpdate_.updateQueue.size(), 2U);
    EXPECT_EQ(childUpdate_.updateQueue.front().launchNo, 3U);
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.size, 30U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 10U);

    CompleteGroupLaunch(4U);
    EXPECT_TRUE(secondChildBuffer.expired());
    EXPECT_FALSE(futureChildBuffer.expired());
    ASSERT_EQ(childUpdate_.updateQueue.size(), 1U);
    EXPECT_EQ(childUpdate_.updateQueue.front().launchNo, 5U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 20U);

    CompleteGroupLaunch(5U);
    EXPECT_FALSE(futureChildBuffer.expired());
    EXPECT_EQ(childUpdate_.latestValidSqe, futureChildBuffer.lock());
    EXPECT_TRUE(childUpdate_.updateQueue.empty());
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 25U);
    CompleteGroupLaunch(5U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 25U);
}

TEST_F(SdmaMemcpyUpdate910BTest, OwnerCqeLeavesChildUpdatesForGroupCompletion)
{
    AddChildSlot();
    const auto ownerBuffer = QueueMemberUpdate(&task_, 1U, 30U);
    const auto childBuffer = QueueMemberUpdate(&child_, 1U, 20U);
    uint64_t executedTimes = 0U;
    auto* const executedTimesOutput = outBoundP(static_cast<void*>(&executedTimes), sizeof(executedTimes));
    MOCKER_CPP_VIRTUAL(stream_->Device_()->Driver_(), &Driver::MemCopySync)
        .expects(once())
        .with(executedTimesOutput, mockcpp::any(), mockcpp::any(), mockcpp::any(), eq(RT_MEMCPY_DEVICE_TO_HOST))
        .will(returnValue(RT_ERROR_NONE));

    PopTaskUpdateItemsOnCqe(&task_);
    EXPECT_FALSE(ownerBuffer.expired());
    EXPECT_EQ(update_.latestValidSqe, ownerBuffer.lock());
    EXPECT_FALSE(childBuffer.expired());
    EXPECT_EQ(task_.u.memcpyAsyncTaskInfo.size, 30U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, oldSrc_ + 40U);
    EXPECT_EQ(childUpdate_.updateQueue.size(), 1U);

    CompleteGroupLaunch(1U);
    EXPECT_FALSE(childBuffer.expired());
    EXPECT_EQ(childUpdate_.latestValidSqe, childBuffer.lock());
    EXPECT_TRUE(childUpdate_.updateQueue.empty());
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.src, newSrc_ + 40U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 20U);
}

TEST_F(SdmaMemcpyUpdate910BTest, EndGraphUnInitReclaimsChildWithoutOwnerUpdateInfo)
{
    AddChildSlot();
    const auto completedBuffer = QueueMemberUpdate(&child_, 2U, 10U);
    const auto futureBuffer = QueueMemberUpdate(&child_, 4U, 20U);
    task_.updateInfo = nullptr;
    ScopeGuard restoreOwner([this]() { task_.updateInfo = &update_; });
    MOCKER_CPP(&Context::ModelIsExistInContext).expects(once()).will(returnValue(true));
    TaskInfo endGraphTask = {};
    endGraphTask.stream = stream_;
    endGraphTask.u.endGraphNotifyWaitTask.endGraphModel = model_.get();
    endGraphTask.u.endGraphNotifyWaitTask.launchNo = 3U;
    endGraphTask.u.endGraphNotifyWaitTask.updateTask = new std::set<TaskInfo*>{&task_};

    EndGraphNotifyWaitTaskUnInit(&endGraphTask);
    EXPECT_EQ(endGraphTask.u.endGraphNotifyWaitTask.updateTask, nullptr);
    EXPECT_TRUE(completedBuffer.expired());
    EXPECT_FALSE(futureBuffer.expired());
    ASSERT_EQ(childUpdate_.updateQueue.size(), 1U);
    EXPECT_EQ(childUpdate_.updateQueue.front().launchNo, 4U);
    EXPECT_EQ(child_.u.memcpyAsyncTaskInfo.size, 10U);
    PopCompletedTaskGroupUpdateItems(nullptr, 3U);
    EXPECT_EQ(childUpdate_.updateQueue.size(), 1U);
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
    item.hasParams = true;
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

TEST_F(SdmaMemcpyUpdate910BTest, MissingCaptureInfoIsRejectedBeforePreparingCopies)
{
    task_.u.memcpyAsyncTaskInfo.memcpyCaptureInfo = nullptr;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(PrepareMemcpyTaskUpdate(&task_, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_TRUE(update_.updateQueue.empty());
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

namespace {
std::function<rtError_t()> launchUpdateHook;

bool IsGraphUpdateLockAvailable(CaptureModel* model)
{
    bool available = false;
    // Probe from another thread so a regression reports failure instead of deadlocking the setter.
    std::thread probe([&]() {
        std::unique_lock<std::mutex> lock(model->GetGraphUpdateInfo().updateMutex, std::try_to_lock);
        available = lock.owns_lock();
    });
    probe.join();
    return available;
}
} // namespace

class CloudV2ExecuteUpdateTest : public CloudV2CaptureModelUpdateTest {
protected:
    void SetUp() override
    {
        CloudV2CaptureModelUpdateTest::SetUp();
        ASSERT_EQ(rtCtxCreate(&ctx_, 0, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamCreate(&stream_, 0), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
        uint32_t args[] = {17U, 29U};
        ASSERT_EQ(rtKernelLaunch(&function_, 1U, args, sizeof(args), nullptr, stream_), RT_ERROR_NONE);
        ASSERT_EQ(rtKernelLaunch(&function_, 2U, args, sizeof(args), nullptr, stream_), RT_ERROR_NONE);
        ASSERT_EQ(rtStreamEndCapture(stream_, &model_), RT_ERROR_NONE);
        Model* base = nullptr;
        ASSERT_EQ(GetValidatedObject<Model>(model_, base), RT_ERROR_NONE);
        capture_ = dynamic_cast<CaptureModel*>(base);
        ASSERT_NE(capture_, nullptr);
        uint32_t count = 0U;
        ASSERT_EQ(rtModelGetTasks(model_, nullptr, &count), RT_ERROR_NONE);
        std::vector<rtTask_t> tasks(count);
        ASSERT_EQ(rtModelGetTasks(model_, tasks.data(), &count), RT_ERROR_NONE);
        for (auto task : tasks) {
            auto* info = static_cast<TaskInfo*>(task);
            if (info->type == TS_TASK_TYPE_KERNEL_AICORE) {
                kernels_.push_back(info);
            }
        }
        ASSERT_EQ(kernels_.size(), 2U);
    }

    void TearDown() override
    {
        launchUpdateHook = {};
        if (stream_ != nullptr) {
            EXPECT_EQ(rtStreamSynchronize(stream_), RT_ERROR_NONE);
        }
        if (model_ != nullptr) {
            EXPECT_EQ(rtModelDestroy(model_), RT_ERROR_NONE);
        }
        for (void* buffer : buffers_) {
            EXPECT_EQ(rtFree(buffer), RT_ERROR_NONE);
        }
        if (stream_ != nullptr) {
            EXPECT_EQ(rtStreamDestroy(stream_), RT_ERROR_NONE);
        }
        if (ctx_ != nullptr) {
            EXPECT_EQ(rtCtxDestroy(ctx_), RT_ERROR_NONE);
        }
        CloudV2CaptureModelUpdateTest::TearDown();
    }

    std::vector<uint8_t> HostSqes(TaskInfo* task)
    {
        const auto* addr = task->stream->GetHostSqeAddrByPos(task->pos);
        EXPECT_NE(addr, nullptr);
        return (addr == nullptr) ? std::vector<uint8_t>{} :
                                   std::vector<uint8_t>(addr, addr + GetTaskSqeBytes(task->sqeNum));
    }

    void ExpectSqes(TaskInfo* task, const std::vector<uint8_t>& normal, bool enabled)
    {
        const auto actual = HostSqes(task);
        ASSERT_EQ(actual.size(), normal.size());
        ASSERT_FALSE(actual.empty());
        for (size_t offset = 0U; offset < actual.size(); offset += sizeof(rtStarsSqe_t)) {
            const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(actual.data() + offset);
            const auto* original = reinterpret_cast<const rtStarsSqe_t*>(normal.data() + offset);
            EXPECT_EQ(
                sqe->commonSqe.sqeHeader.type,
                enabled ? original->commonSqe.sqeHeader.type : RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(sqe->commonSqe.sqeHeader.ie, enabled ? original->commonSqe.sqeHeader.ie : 0U);
            EXPECT_EQ(sqe->commonSqe.sqeHeader.pre_p, enabled ? original->commonSqe.sqeHeader.pre_p : 0U);
            EXPECT_EQ(sqe->commonSqe.sqeHeader.post_p, enabled ? original->commonSqe.sqeHeader.post_p : 0U);
            EXPECT_EQ(sqe->commonSqe.sqeHeader.wr_cqe, enabled ? original->commonSqe.sqeHeader.wr_cqe : 0U);
            if (enabled) {
                rtStarsSqe_t expected = *original;
                std::string differences;
                for (size_t i = offset; i < offset + sizeof(rtStarsSqe_t); ++i) {
                    if (actual[i] != normal[i]) {
                        differences += " byte=" + std::to_string(i) + " actual=" + std::to_string(actual[i]) +
                                       " original=" + std::to_string(normal[i]);
                    }
                }
                EXPECT_EQ(memcmp(actual.data() + offset, &expected, sizeof(rtStarsSqe_t)), 0) << differences;
            } else {
                EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
                EXPECT_EQ(sqe->phSqe.task_id, task->id);
                EXPECT_EQ(sqe->phSqe.rt_streamID, task->stream->Id_());
            }
        }
    }

    void BeginRecapture()
    {
        ASSERT_EQ(rtModelDestroy(model_), RT_ERROR_NONE);
        model_ = nullptr;
        capture_ = nullptr;
        kernels_.clear();
        ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
    }

    void EndRecapture(std::vector<TaskInfo*>& tasks, std::initializer_list<rtTaskType> types)
    {
        ASSERT_EQ(rtStreamEndCapture(stream_, &model_), RT_ERROR_NONE);
        Model* base = nullptr;
        ASSERT_EQ(GetValidatedObject<Model>(model_, base), RT_ERROR_NONE);
        capture_ = dynamic_cast<CaptureModel*>(base);
        ASSERT_NE(capture_, nullptr);
        uint32_t count = 0U;
        ASSERT_EQ(rtModelGetTasks(model_, nullptr, &count), RT_ERROR_NONE);
        std::vector<rtTask_t> handles(count);
        ASSERT_EQ(rtModelGetTasks(model_, handles.data(), &count), RT_ERROR_NONE);
        for (auto handle : handles) {
            auto* task = static_cast<TaskInfo*>(handle);
            rtTaskType type = RT_TASK_DEFAULT;
            ASSERT_EQ(rtTaskGetType(task, &type), RT_ERROR_NONE);
            if (std::find(types.begin(), types.end(), type) != types.end()) {
                tasks.push_back(task);
            }
        }
    }

    void* AllocateBuffer()
    {
        void* buffer = nullptr;
        EXPECT_EQ(rtMalloc(&buffer, 128U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
        if (buffer != nullptr) {
            buffers_.push_back(buffer);
        }
        return buffer;
    }

    rtError_t QueueEnabledState(TaskInfo* task, const bool enabled)
    {
        ApiImpl api;
        return enabled ? api.ModelTaskEnable(task) : api.ModelTaskDisable(task);
    }

    rtContext_t ctx_{nullptr};
    rtStream_t stream_{nullptr};
    rtModel_t model_{nullptr};
    CaptureModel* capture_{nullptr};
    std::vector<TaskInfo*> kernels_;
    std::vector<void*> buffers_;
};

TEST_F(CloudV2ExecuteUpdateTest, InvalidSqeLayoutFaultsModelWithoutChangingHostSqes)
{
    auto* task = kernels_[0];
    const auto original = HostSqes(task);
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    const uint8_t sqeNum = task->sqeNum;
    task->sqeNum = 0U;
    EXPECT_EQ(rtModelExecute(model_, stream_, 0U), RT_GET_EXT_ERRCODE(RT_ERROR_INVALID_VALUE));
    task->sqeNum = sqeNum;
    EXPECT_EQ(HostSqes(task), original);
    EXPECT_EQ(task->updateInfo->latestEnabled, 0U);
    EXPECT_EQ(task->isEnabled, 1U);
    EXPECT_TRUE(capture_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_EQ(capture_->GetGraphUpdateInfo().curApplyUpdateTask.count(task), 1U);
    EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
}

TEST_F(CloudV2ExecuteUpdateTest, DisableConstructsCompleteNopForEverySlot)
{
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    task.stream = kernels_[0]->stream;
    task.sqeNum = 3U;
    task.id = 37U;
    rtStarsSqe_t sqes[3] = {};
    MOCKER(ToConstructSqe).expects(never());
    ASSERT_EQ(ConstructTaskDisabledSqes(&task, sqes), RT_ERROR_NONE);
    for (const auto& sqe : sqes) {
        EXPECT_EQ(sqe.phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqe.phSqe.task_type, TS_TASK_TYPE_NOP);
        EXPECT_EQ(sqe.phSqe.task_id, task.id);
        EXPECT_EQ(sqe.phSqe.rt_streamID, task.stream->Id_());
        EXPECT_EQ(sqe.phSqe.wr_cqe, 0U);
    }
}

TEST_F(CloudV2ExecuteUpdateTest, EnableRestoresAllCachedSlotsWithoutReconstructingTask)
{
    TaskInfo task = {};
    TaskUpdateInfo update{};
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    task.stream = kernels_[0]->stream;
    task.sqeNum = 3U;
    task.updateInfo = &update;
    rtStarsSqe_t normal[3] = {};
    normal[0].commonSqe.sqeHeader.type = RT_STARS_SQE_TYPE_WRITE_VALUE;
    normal[0].writeValueSqe.write_value_part0 = 0x1234U;
    normal[1].phSqe.type = RT_STARS_SQE_TYPE_PLACE_HOLDER;
    normal[1].phSqe.task_type = TS_TASK_TYPE_NOP;
    normal[2] = normal[1];
    update.latestValidSqe = std::shared_ptr<void>(normal, [](void*) {});
    rtStarsSqe_t sqes[3] = {};
    rtStarsSqe_t device[3] = {};
    ScopeGuard restoreMocks([]() {
        MOCKER(GetSendSqeNum).reset();
        MOCKER_CPP(&Stream::GetHostSqeAddrByPos).reset();
        MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).reset();
        MOCKER(AllocateTaskSqeBuffer).reset();
    });
    MOCKER(GetSendSqeNum).stubs().will(returnValue(1U));
    MOCKER_CPP(&Stream::GetHostSqeAddrByPos).stubs().will(returnValue(reinterpret_cast<uint8_t*>(sqes)));
    MOCKER_CPP(&Stream::GetDeviceSqeAddrByPos).stubs().will(returnValue(static_cast<void*>(device)));
    MOCKER(ToConstructSqe).expects(never());
    MOCKER(AllocateTaskSqeBuffer).expects(never());
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(capture_->PrepareTaskEnabledUpdate(&task, true, dsts, srcs, sizes), RT_ERROR_NONE);
    EXPECT_EQ(memcmp(sqes, normal, sizeof(normal)), 0);
    ASSERT_EQ(srcs.size(), 1U);
    EXPECT_EQ(srcs[0], normal);
    EXPECT_EQ(dsts[0], device);
    EXPECT_EQ(sizes[0], sizeof(normal));
    ASSERT_EQ(update.updateQueue.size(), 1U);
    EXPECT_EQ(update.updateQueue.back().hostSqeBuffer, update.latestValidSqe);
    EXPECT_EQ(update.updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
    EXPECT_FALSE(update.updateQueue.back().hasParams);

    MOCKER(AllocateTaskSqeBuffer).reset();
    ++capture_->GetGraphUpdateInfo().launchCnt;
    ASSERT_EQ(capture_->PrepareTaskEnabledUpdate(&task, false, dsts, srcs, sizes), RT_ERROR_NONE);
    for (const auto& sqe : sqes) {
        EXPECT_EQ(sqe.phSqe.task_type, TS_TASK_TYPE_NOP);
    }
    EXPECT_EQ(normal[0].writeValueSqe.write_value_part0, 0x1234U);
    EXPECT_EQ(update.latestValidSqe.get(), normal);
    EXPECT_NE(update.updateQueue.back().hostSqeBuffer, update.latestValidSqe);
    EXPECT_EQ(update.updateQueue.back().enabledUpdate, TaskEnabledUpdate::DISABLE);

    MOCKER(AllocateTaskSqeBuffer).expects(never());
    ++capture_->GetGraphUpdateInfo().launchCnt;
    ASSERT_EQ(capture_->PrepareTaskEnabledUpdate(&task, true, dsts, srcs, sizes), RT_ERROR_NONE);
    EXPECT_EQ(memcmp(sqes, normal, sizeof(normal)), 0);
    ASSERT_EQ(update.updateQueue.size(), 3U);
    EXPECT_EQ(update.updateQueue.back().hostSqeBuffer, update.latestValidSqe);
    EXPECT_EQ(srcs.back(), normal);
    EXPECT_EQ(sizes.back(), sizeof(normal));
}

TEST_F(CloudV2ExecuteUpdateTest, EnableWithoutCacheRejectsNonMemcpyWithoutChangingSqes)
{
    TaskInfo task = *kernels_[0];
    TaskUpdateInfo update{};
    task.updateInfo = &update;
    const auto original = HostSqes(&task);
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    MOCKER(ToConstructSqe).expects(never());

    EXPECT_EQ(capture_->PrepareTaskEnabledUpdate(&task, true, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(HostSqes(&task), original);
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_TRUE(update.updateQueue.empty());
    EXPECT_EQ(update.latestValidSqe, nullptr);
}

TEST_F(CloudV2ExecuteUpdateTest, MemWaitUsesRebuiltPositionAfterStaticDisable)
{
    void* addr = AllocateBuffer();
    ASSERT_NE(addr, nullptr);
    BeginRecapture();
    uint32_t args[] = {17U, 29U};
    ASSERT_EQ(rtKernelLaunch(&function_, 1U, args, sizeof(args), nullptr, stream_), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWait(addr, 1U, 0U, stream_), RT_ERROR_NONE);
    std::vector<TaskInfo*> tasks;
    EndRecapture(tasks, {RT_TASK_KERNEL, RT_TASK_VALUE_WAIT});
    ASSERT_EQ(tasks.size(), 2U);
    TaskInfo* const wait = tasks[1];
    Stream* const stream = wait->stream;
    const uint32_t originalPos = stream->GetHwPosByPos(wait->pos);
    // 910B 的 drvMemcpy 桩只返回成功，单独保留本次更新写入的 Wait FC。
    MOCKER_CPP_VIRTUAL(stream->Device_()->Driver_(), &Driver::MemCopySync)
        .stubs()
        .with(eq(wait->u.memWaitValueTask.funcCallSvmMem2))
        .will(invoke(+[](Driver*, void* dst, uint64_t capacity, const void* src, uint64_t bytes, rtMemcpyKind_t, bool,
                         uint32_t) {
            return memcpy_s(dst, capacity, src, bytes) == EOK ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE;
        }));
    ASSERT_EQ(rtModelTaskDisable(tasks[0]), RT_ERROR_NONE);
    ASSERT_EQ(rtModelUpdate(model_), RT_ERROR_NONE);

    // 前序 Kernel 被移除，Wait 的 PH 和 FC 都应指向新位置的第二条 SQE。
    const uint32_t hwPos = stream->GetHwPosByPos(wait->pos);
    ASSERT_LT(hwPos, originalPos);
    const uint32_t expectedPos = (hwPos + 1U) % stream->GetSqDepthByPos(wait->pos);
    ASSERT_EQ(wait->sqeNum, MEM_WAIT_SQE_NUM);
    const auto* sqes = reinterpret_cast<const rtStarsSqe_t*>(stream->GetHostSqeAddrByPos(wait->pos));
    ASSERT_NE(sqes, nullptr);
    EXPECT_EQ(sqes[MEM_WAIT_SQE_NUM - 1U].phSqe.u.memWaitTask.dest_sqe_pos, expectedPos);
    ASSERT_TRUE(stream->IsSoftwareSqEnable());
    const auto* fc = static_cast<const RtStarsMemWaitValueLastInstrFcEx*>(wait->u.memWaitValueTask.funcCallSvmMem2);
    ASSERT_NE(fc, nullptr);
    // LLWI 将 sqHeadPre 的低 32 位加载到 R4。
    EXPECT_EQ(fc->llwi7.immdLow, expectedPos);
}

TEST_F(CloudV2ExecuteUpdateTest, SqePreparationHoldsUpdateLockAndLaterSettersApplyOnNextLaunch)
{
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    auto* task = kernels_[0];
    auto* nextTask = kernels_[1];
    const auto original = HostSqes(task);
    const auto nextOriginal = HostSqes(nextTask);
    rtTaskParams params = {};
    ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
    params.kernelTaskParams.numBlocks = 7U;
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    launchUpdateHook = [&]() -> rtError_t {
        EXPECT_FALSE(IsGraphUpdateLockAvailable(capture_));
        EXPECT_EQ(task->isEnabled, 1U);
        return RT_ERROR_NONE;
    };
    MOCKER_CPP_VIRTUAL(task->stream->Device_()->Driver_(), &Driver::HostMemAlloc)
        .expects(exactly(2))
        .will(invoke(+[](Driver*, void** ptr, uint64_t bytes, uint32_t, uint16_t, uint32_t) {
            const rtError_t error = launchUpdateHook();
            if (error != RT_ERROR_NONE) {
                return error;
            }
            *ptr = malloc(bytes);
            return (*ptr != nullptr) ? RT_ERROR_NONE : RT_ERROR_MEMORY_ALLOCATION;
        }));
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    EXPECT_TRUE(IsGraphUpdateLockAvailable(capture_));
    EXPECT_EQ(task->isEnabled, 0U);
    ASSERT_EQ(QueueEnabledState(task, true), RT_ERROR_NONE);
    ASSERT_EQ(QueueEnabledState(nextTask, false), RT_ERROR_NONE);
    ExpectSqes(task, original, false);
    ExpectSqes(nextTask, nextOriginal, true);
    EXPECT_EQ(GetLatestTaskEnabled(task), 1U);
    EXPECT_EQ(task->isEnabled, 0U);
    EXPECT_EQ(nextTask->isEnabled, 1U);
    EXPECT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 1U);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(nextTask), 1U);
    EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    GlobalMockObject::verify();

    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    // Both requests made after the first launch take effect in the next launch.
    ExpectSqes(task, original, true);
    ExpectSqes(nextTask, nextOriginal, false);
    EXPECT_EQ(task->isEnabled, 1U);
    EXPECT_EQ(nextTask->isEnabled, 0U);
    EXPECT_EQ(task->u.aicTaskInfo.comm.dim, 1U);
    EXPECT_EQ(task->updateInfo->latestParams.isValid, 1U);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 0U);
}

TEST_F(CloudV2ExecuteUpdateTest, EnableRestoresCachedSqesWithoutQueuingParameterUpdates)
{
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    TaskInfo* const task = kernels_[0];
    const auto original = HostSqes(task);
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    EXPECT_NE(task->updateInfo->latestValidSqe, nullptr);
    ASSERT_EQ(task->updateInfo->updateQueue.size(), 1U);
    EXPECT_FALSE(task->updateInfo->updateQueue.front().hasParams);
    EXPECT_EQ(task->updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::DISABLE);
    ExpectSqes(task, original, false);

    ASSERT_EQ(QueueEnabledState(task, true), RT_ERROR_NONE);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ExpectSqes(task, original, true);
    EXPECT_NE(task->updateInfo->latestValidSqe, nullptr);
    ASSERT_EQ(task->updateInfo->updateQueue.size(), 2U);
    EXPECT_FALSE(task->updateInfo->updateQueue.back().hasParams);
    EXPECT_EQ(task->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
}

TEST_F(CloudV2ExecuteUpdateTest, TypeAdmissionAllowsTaskGroupAtLaunch)
{
    TaskInfo* const task = kernels_[0];
    const auto original = HostSqes(task);
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ASSERT_EQ(QueueEnabledState(task, true), RT_ERROR_NONE);
    EXPECT_NE(task->updateInfo->latestValidSqe, nullptr);

    auto* const host = reinterpret_cast<rtStarsSqe_t*>(task->stream->GetHostSqeAddrByPos(task->pos));
    const auto disabled = *host;
    host->commonSqe.sqeHeader.type = RT_STARS_SQE_TYPE_EVENT_RECORD;
    EXPECT_TRUE(capture_->SupportsFixedTask(task));
    *host = disabled;
    EXPECT_TRUE(capture_->SupportsFixedTask(task));
    auto taskGroup = std::make_unique<TaskGroup>();
    capture_->AddTaskGroupList(taskGroup);
    EXPECT_TRUE(capture_->SupportsFixedTask(task));
    EXPECT_EQ(capture_->CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_FALSE(task->isEnabled);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 1U);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ExpectSqes(task, original, true);
    EXPECT_NE(task->updateInfo->latestValidSqe, nullptr);
}

TEST_F(CloudV2ExecuteUpdateTest, CopySubmissionReleasesUpdateLockAndPreservesPreparedState)
{
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ASSERT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    auto* task = kernels_[0];
    const auto original = HostSqes(task);
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    launchUpdateHook = [&]() -> rtError_t {
        EXPECT_TRUE(IsGraphUpdateLockAvailable(capture_));
        EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
        EXPECT_EQ(task->isEnabled, 0U);
        EXPECT_GE(capture_->refCount_, 1U);
        // A new target can be registered while this launch submits its prepared disable SQEs.
        EXPECT_EQ(rtModelTaskEnable(task), RT_ERROR_NONE);
        EXPECT_EQ(GetLatestTaskEnabled(task), 1U);
        EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 1U);
        return RT_ERROR_NONE;
    };
    const auto submitUpdates =
        +[](void**, const size_t*, void**, const size_t*, size_t, Stream*) { return launchUpdateHook(); };
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(invoke(submitUpdates));
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    EXPECT_TRUE(IsGraphUpdateLockAvailable(capture_));
    EXPECT_EQ(task->isEnabled, 0U);
    ExpectSqes(task, original, false);
    EXPECT_EQ(GetLatestTaskEnabled(task), 1U);
    EXPECT_EQ(task->isEnabled, 0U);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 1U);
    GlobalMockObject::verify();

    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ExpectSqes(task, original, true);
    EXPECT_EQ(task->isEnabled, 1U);
    EXPECT_TRUE(capture_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(CloudV2ExecuteUpdateTest, CanceledToggleSelectsDynamicModeWithoutH2D)
{
    MOCKER_CPP(&CaptureModel::SupportsFixedTask).expects(never());
    TaskInfo* const task = kernels_[0];
    const auto original = HostSqes(task);
    ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    ASSERT_EQ(QueueEnabledState(task, true), RT_ERROR_NONE);
    ASSERT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
    EXPECT_EQ(task->isEnabled, 1U);
    EXPECT_EQ(HostSqes(task), original);
    EXPECT_TRUE(capture_->GetGraphUpdateInfo().updateTask.empty());
}

TEST_F(CloudV2ExecuteUpdateTest, SoftwareEventResetSupportsDynamicExecution)
{
    BeginRecapture();
    rtEvent_t eventHandle = nullptr;
    ASSERT_EQ(rtEventCreateExWithFlag(&eventHandle, RT_EVENT_DEFAULT), RT_ERROR_NONE);
    Event* const event = rt_ut::UnwrapOrNull<Event>(eventHandle);
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(event, nullptr);
    ASSERT_NE(stream, nullptr);
    ScopeGuard cleanup([&]() {
        if (model_ != nullptr) {
            EXPECT_EQ(rtStreamSynchronize(stream_), RT_ERROR_NONE);
            EXPECT_EQ(rtModelDestroy(model_), RT_ERROR_NONE);
            model_ = nullptr;
            capture_ = nullptr;
        }
        event->SetEventAddr(nullptr);
        EXPECT_EQ(rtEventDestroy(eventHandle), RT_ERROR_NONE);
    });
    ASSERT_EQ(event->TrySwitchToSoftwareMode(), RT_ERROR_NONE);
    void* const addr = AllocateBuffer();
    ASSERT_NE(addr, nullptr);
    event->SetEventAddr(addr);
    ASSERT_EQ(event->Reset(stream), RT_ERROR_NONE);
    std::vector<TaskInfo*> tasks;
    EndRecapture(tasks, {RT_TASK_EVENT_RESET});
    ASSERT_EQ(tasks.size(), 1U);
    TaskInfo* const task = tasks.front();
    ASSERT_EQ(task->type, TS_TASK_TYPE_MEM_WRITE_VALUE);
    const auto original = HostSqes(task);
    ASSERT_TRUE(capture_->SupportsFixedTask(task));
    ASSERT_EQ(rtModelTaskDisable(task), RT_ERROR_NONE);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ExpectSqes(task, original, false);
    EXPECT_EQ(task->isEnabled, 0U);
    ASSERT_EQ(rtModelTaskEnable(task), RT_ERROR_NONE);
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    ExpectSqes(task, original, true);
    EXPECT_EQ(task->isEnabled, 1U);
    EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
}

TEST_F(CloudV2ExecuteUpdateTest, ConcurrentValueDisableIsCheckedByNextLaunch)
{
    void* const addr = AllocateBuffer();
    ASSERT_NE(addr, nullptr);
    BeginRecapture();
    ASSERT_EQ(rtsValueWrite(addr, 1U, 0U, stream_), RT_ERROR_NONE);
    uint32_t args[] = {17U, 29U};
    ASSERT_EQ(rtKernelLaunch(&function_, 1U, args, sizeof(args), nullptr, stream_), RT_ERROR_NONE);
    std::vector<TaskInfo*> tasks;
    EndRecapture(tasks, {RT_TASK_VALUE_WRITE, RT_TASK_KERNEL});
    ASSERT_EQ(tasks.size(), 2U);
    TaskInfo* const value = tasks[0];
    TaskInfo* const kernel = tasks[1];
    ASSERT_EQ(value->type, TS_TASK_TYPE_MEM_WRITE_VALUE);
    ASSERT_EQ(kernel->type, TS_TASK_TYPE_KERNEL_AICORE);
    ASSERT_EQ(QueueEnabledState(kernel, false), RT_ERROR_NONE);
    ASSERT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    launchUpdateHook = [&]() -> rtError_t {
        EXPECT_TRUE(IsGraphUpdateLockAvailable(capture_));
        EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
        ApiImpl api;
        EXPECT_EQ(api.ModelTaskDisable(value), RT_ERROR_NONE);
        EXPECT_EQ(value->updateInfo->latestEnabled, 0U);
        EXPECT_NE(value->updateInfo, nullptr);
        EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(value), 1U);
        EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
        return RT_ERROR_NONE;
    };
    const auto submitUpdates =
        +[](void**, const size_t*, void**, const size_t*, size_t, Stream*) { return launchUpdateHook(); };
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(invoke(submitUpdates));
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    EXPECT_EQ(kernel->isEnabled, 0U);
    EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::DYNAMIC);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(value), 1U);
    const uint32_t launchCount = capture_->GetGraphUpdateInfo().launchCnt;
    EXPECT_EQ(rtModelExecute(model_, stream_, 0U), RT_GET_EXT_ERRCODE(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(capture_->GetGraphUpdateInfo().launchCnt, launchCount);
    EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(value), 1U);
    EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

TEST_F(CloudV2ExecuteUpdateTest, ValueRequestsRejectExecuteBeforeConsumption)
{
    void* addr = AllocateBuffer();
    ASSERT_NE(addr, nullptr);
    BeginRecapture();
    ASSERT_EQ(rtsValueWrite(addr, 1U, 0U, stream_), RT_ERROR_NONE);
    ASSERT_EQ(rtsValueWait(addr, 1U, 0U, stream_), RT_ERROR_NONE);
    std::vector<TaskInfo*> tasks;
    EndRecapture(tasks, {RT_TASK_VALUE_WRITE, RT_TASK_VALUE_WAIT});
    ASSERT_EQ(tasks.size(), 2U);
    std::vector<std::vector<uint8_t>> originals;
    for (auto* task : tasks) {
        originals.push_back(HostSqes(task));
        EXPECT_EQ(GetLatestTaskEnabled(task), 1U);
        EXPECT_EQ(task->updateInfo, nullptr);
        ASSERT_EQ(QueueEnabledState(task, false), RT_ERROR_NONE);
    }
    MOCKER(ConstructTaskDisabledSqes).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    EXPECT_EQ(rtModelExecute(model_, stream_, 0U), RT_GET_EXT_ERRCODE(RT_ERROR_INVALID_VALUE));
    for (size_t i = 0U; i < tasks.size(); ++i) {
        EXPECT_EQ(HostSqes(tasks[i]), originals[i]);
        ASSERT_NE(tasks[i]->updateInfo, nullptr);
        EXPECT_EQ(tasks[i]->updateInfo->latestEnabled, 0U);
        EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(tasks[i]), 1U);
    }
    EXPECT_TRUE(capture_->GetGraphUpdateInfo().curApplyUpdateTask.empty());
    EXPECT_EQ(capture_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
}

TEST_F(CloudV2ExecuteUpdateTest, ParamsOnlyReachesParameterUpdateStage)
{
    ASSERT_EQ(rtModelExecute(model_, stream_, 0U), RT_ERROR_NONE);
    auto* task = kernels_[0];
    const auto original = HostSqes(task);
    rtTaskParams params = {};
    ASSERT_EQ(rtModelTaskGetParams(task, &params), RT_ERROR_NONE);
    params.kernelTaskParams.numBlocks = 7U;
    ASSERT_EQ(rtModelTaskSetParams(task, &params), RT_ERROR_NONE);
    MOCKER(ConstructTaskDisabledSqes).expects(never());
    MOCKER(UpdateKernelParams).expects(never());
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    MOCKER_CPP(&CaptureModel::PrepareTaskUpdate).expects(once()).will(returnValue(RT_ERROR_MODEL_EXE_FAILED));
    EXPECT_EQ(capture_->CheckUpdateTask(), RT_ERROR_NONE);
    {
        EXPECT_EQ(rtModelExecute(model_, stream_, 0U), ACL_ERROR_RT_MODEL_EXECUTE);
        EXPECT_EQ(HostSqes(task), original);
        EXPECT_EQ(task->u.aicTaskInfo.comm.dim, 1U);
        EXPECT_EQ(task->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
        EXPECT_EQ(task->updateInfo->latestParams.isValid, 1U);
        EXPECT_EQ(capture_->GetGraphUpdateInfo().updateTask.count(task), 0U);
        EXPECT_EQ(capture_->GetGraphUpdateInfo().curApplyUpdateTask.count(task), 1U);
        EXPECT_EQ(capture_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
        EXPECT_EQ(capture_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    }
    GlobalMockObject::verify();
}

namespace {
uint32_t memcpyRestoreCalls = 0U;
uint32_t memcpyRestoreFailure = 0U;
uint32_t memcpyUpdateAllocations = 0U;
uint64_t memcpyRestoreTrim = 0U;
uint32_t memcpyRestoreDescriptorLength = 1U;
std::map<void*, uint32_t> memcpyReleasedDescriptors;

rtError_t ConvertRestoredMemcpy910B(Driver*, uint64_t source, uint64_t, uint64_t size, DMA_ADDR* descriptor)
{
    if (++memcpyRestoreCalls == memcpyRestoreFailure) {
        return RT_ERROR_DRV_ERR;
    }
    descriptor->phyAddr.src = RtValueToPtr<void*>(source);
    descriptor->phyAddr.len = memcpyRestoreDescriptorLength;
    descriptor->fixed_size = size - memcpyRestoreTrim;
    return RT_ERROR_NONE;
}

rtError_t TrackReleasedMemcpy910B(Driver*, DMA_ADDR* descriptor)
{
    ++memcpyReleasedDescriptors[descriptor->phyAddr.src];
    return RT_ERROR_NONE;
}

void* FailSecondMemcpyUpdateAllocation(size_t bytes, const std::nothrow_t&)
{
    return ++memcpyUpdateAllocations == 2U ? nullptr : ::operator new(bytes);
}

} // namespace

class CloudV2MemcpyEnabledLaunchTest : public CloudV2ControlEnabledLaunchTest {
protected:
    void SetUp() override
    {
        CloudV2ControlEnabledLaunchTest::SetUp();
        memcpyRestoreCalls = 0U;
        memcpyRestoreFailure = 0U;
        memcpyUpdateAllocations = 0U;
        memcpyRestoreTrim = 0U;
        memcpyRestoreDescriptorLength = 1U;
        memcpyReleasedDescriptors.clear();
    }

    void TearDown() override
    {
        CloudV2ControlEnabledLaunchTest::TearDown();
        memcpyRestoreCalls = 0U;
        memcpyRestoreFailure = 0U;
        memcpyUpdateAllocations = 0U;
        memcpyRestoreTrim = 0U;
        memcpyRestoreDescriptorLength = 1U;
        memcpyReleasedDescriptors.clear();
    }

    void CaptureGroup()
    {
        ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);
        Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
        MOCKER_CPP_VIRTUAL(stream->Device_()->Driver_(), &Driver::GetTransWayByAddr)
            .stubs()
            .will(invoke(SelectMemcpyUpdateChannel910B));
        memcpyUpdateChannel910B = 0U;
        MemcpyCaptureArgs capture = {
            {destination_.data(), source_.data(), 160U, RT_MEMCPY_KIND_DEVICE_TO_DEVICE}, nullptr, 64U};
        for (uint64_t offset = 0U; offset < 160U; offset += 64U) {
            const uint64_t size = std::min<uint64_t>(64U, 160U - offset);
            uint64_t actualSize = 0U;
            ASSERT_EQ(
                MemcopyAsync(
                    destination_.data() + offset, destination_.size() - offset, source_.data() + offset, size,
                    RT_MEMCPY_DEVICE_TO_DEVICE, stream, &actualSize, nullptr, nullptr, nullptr, &capture),
                RT_ERROR_NONE);
            ASSERT_EQ(actualSize, size);
        }
        first_ = capture.firstTask;
        ASSERT_NE(first_, nullptr);
        members_ = first_->u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks;
        ASSERT_EQ(members_.size(), 3U);
        FinishCapture();
        ASSERT_TRUE(model_->SupportsFixedTask(first_));
    }

    void SetCount(size_t count)
    {
        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(first_, &params), RT_ERROR_NONE);
        params.memcpyTaskParams.src = replacement_.data();
        params.memcpyTaskParams.count = count;
        ASSERT_EQ(rtModelTaskSetParams(first_, &params), RT_ERROR_NONE);
    }

    void ExpectParameterLaunches(std::initializer_list<uint32_t> launches)
    {
        for (TaskInfo* member : members_) {
            ASSERT_NE(member->updateInfo, nullptr);
            std::queue<TaskUpdateItem> queue;
            auto pending = member->updateInfo->updateQueue;
            while (!pending.empty()) {
                if (pending.front().hasParams) {
                    queue.push(pending.front());
                }
                pending.pop();
            }
            ASSERT_EQ(queue.size(), launches.size());
            for (const uint32_t launch : launches) {
                EXPECT_EQ(queue.front().launchNo, launch);
                queue.pop();
            }
        }
    }

    void ExpectDisabled()
    {
        for (TaskInfo* member : members_) {
            const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(member->stream->GetHostSqeAddrByPos(member->pos));
            EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
            EXPECT_EQ(sqe->phSqe.wr_cqe, 0U);
        }
        EXPECT_FALSE(first_->isEnabled);
    }

    void PreparePcieRestore()
    {
        CaptureGroup();
        for (TaskInfo* member : members_) {
            member->u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
            member->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = true;
        }
        Driver* const driver = first_->stream->Device_()->Driver_();
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
            .stubs()
            .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).stubs().will(invoke(ConvertRestoredMemcpy910B));
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemDestroyAddr).stubs().will(invoke(TrackReleasedMemcpy910B));
        // Build a real PCIe parameter snapshot before Disable, rather than changing only the task's type.
        memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
        rtTaskParams params = {};
        ASSERT_EQ(rtModelTaskGetParams(first_, &params), RT_ERROR_NONE);
        ASSERT_EQ(rtModelTaskSetParams(first_, &params), RT_ERROR_NONE);
        std::vector<void*> dsts;
        std::vector<void*> srcs;
        std::vector<size_t> sizes;
        ASSERT_EQ(PrepareMemcpyTaskUpdate(first_, dsts, srcs, sizes), RT_ERROR_NONE);
        PopCompletedTaskGroupUpdateItems(first_, 1U);
        first_->updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP);
        model_->GetGraphUpdateInfo().updateTask.clear();
        ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
    }

    void DestroyCapturedModel()
    {
        ASSERT_EQ(rtModelDestroy(modelHandle_), RT_ERROR_NONE);
        modelHandle_ = nullptr;
        model_ = nullptr;
    }

    TaskInfo* first_{nullptr};
    std::vector<TaskInfo*> members_;
    std::array<uint8_t, 256> source_{};
    std::array<uint8_t, 256> replacement_{};
    std::array<uint8_t, 256> destination_{};
};

TEST_F(CloudV2MemcpyEnabledLaunchTest, PublicHandlesExposeOnlyOwnerAndToggleAllFragments)
{
    CaptureGroup();
    uint32_t count = 0U;
    ASSERT_EQ(rtModelGetTasks(modelHandle_, nullptr, &count), RT_ERROR_NONE);
    std::vector<rtTask_t> handles(count);
    ASSERT_EQ(rtModelGetTasks(modelHandle_, handles.data(), &count), RT_ERROR_NONE);
    EXPECT_EQ(std::count(handles.begin(), handles.end(), first_), 1);
    for (size_t index = 1U; index < members_.size(); ++index) {
        EXPECT_EQ(std::count(handles.begin(), handles.end(), members_[index]), 0);
    }
    CheckRoundTrip({first_});
    for (TaskInfo* member : members_) {
        const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(member->stream->GetHostSqeAddrByPos(member->pos));
        EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
        EXPECT_EQ(sqe->memcpyAsyncSqe.length, member->u.memcpyAsyncTaskInfo.size);
    }
    ASSERT_GT(members_.size(), 1U);
    EXPECT_EQ(rtModelTaskEnable(members_[1]), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, DisableThenSetDefersParametersUntilEnableAndPadsTail)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    SetCount(80U);
    EXPECT_FALSE(GetLatestTaskEnabled(first_));
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ExpectDisabled();
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
    ExpectParameterLaunches({});
    EXPECT_EQ(first_->u.memcpyAsyncTaskInfo.size, 64U);
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 2U);
    ExpectParameterLaunches({2U});
    EXPECT_TRUE(first_->isEnabled);
    for (size_t index = 0U; index < members_.size(); ++index) {
        ASSERT_FALSE(members_[index]->updateInfo->updateQueue.empty());
        EXPECT_TRUE(members_[index]->updateInfo->updateQueue.back().hasParams);
        EXPECT_EQ(members_[index]->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
        EXPECT_EQ(members_[index]->u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_D2D_SDMA);
        const auto* sqe =
            reinterpret_cast<const rtStarsSqe_t*>(members_[index]->stream->GetHostSqeAddrByPos(members_[index]->pos));
        if (index < 2U) {
            EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
            EXPECT_EQ(sqe->memcpyAsyncSqe.length, index == 0U ? 64U : 16U);
        } else {
            EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
        }
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 3U);
    ExpectParameterLaunches({2U});
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 4U);
    ExpectParameterLaunches({2U});
    SetCount(160U);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 5U);
    ExpectParameterLaunches({2U, 5U});
    PopCompletedTaskGroupUpdateItems(first_, 1U);
    ExpectParameterLaunches({2U, 5U});
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 64U);
    PopCompletedUpdateItems(members_[1], 2U);
    ASSERT_EQ(members_[1]->updateInfo->updateQueue.size(), 3U);
    EXPECT_EQ(members_[1]->updateInfo->updateQueue.front().launchNo, 3U);
    PopCompletedTaskGroupUpdateItems(first_, 2U);
    ExpectParameterLaunches({5U});
    EXPECT_EQ(first_->u.memcpyAsyncTaskInfo.src, replacement_.data());
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 16U);
    EXPECT_EQ(members_[2]->u.memcpyAsyncTaskInfo.size, 0U);
    PopCompletedTaskGroupUpdateItems(first_, 4U);
    ExpectParameterLaunches({5U});
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 16U);
    PopCompletedTaskGroupUpdateItems(first_, 5U);
    ExpectParameterLaunches({});
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 64U);
    EXPECT_EQ(members_[2]->u.memcpyAsyncTaskInfo.size, 32U);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, SetThenDisableDoesNotApplyCachedParameters)
{
    CaptureGroup();
    SetCount(80U);
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ExpectDisabled();
    EXPECT_EQ(first_->u.memcpyAsyncTaskInfo.src, source_.data());
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.src, replacement_.data());
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 80U);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, SlotValidationIsDeferredToPreparation)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    first_->sqeNum = 0U;
    const auto members = GetTaskEnabledUpdateGroup(first_);
    EXPECT_EQ(members, members_);
    EXPECT_EQ(Commit(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    for (TaskInfo* member : members_) {
        ASSERT_NE(member->updateInfo, nullptr);
        EXPECT_TRUE(member->updateInfo->updateQueue.empty());
    }
    first_->sqeNum = 1U;
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, SplitMemsetMemberFailureReportsOwnerTypeAndInternalType)
{
    CaptureGroup();
    auto* const captureInfo = GetMemoryCaptureInfo(*first_);
    ASSERT_NE(captureInfo, nullptr);
    TaskInfo* const member = members_[1];
    ASSERT_EQ(member->taskOwner, static_cast<uint8_t>(TaskOwner::RT_TASK_INNER));
    ASSERT_EQ(GetMemoryCaptureInfo(*member), nullptr);
    const rtTaskType originalType = captureInfo->type;
    const uint8_t originalSqeNum = member->sqeNum;
    ScopeGuard restore([&]() {
        captureInfo->type = originalType;
        member->sqeNum = originalSqeNum;
    });
    // Only the owner retains the public Memset type when 910B splits it into DMA tasks.
    captureInfo->type = RT_TASK_MEMSET;
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    member->sqeNum = 0U;
    const ut::ScopedLogLevel logLevel(1);
    ClearLastDlogRecordLine();
    EXPECT_EQ(Commit(), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(DlogRecordContains("Invalid task SQE mapping for dynamic update"));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "task (task_id=%hu) on stream (stream_id=%d) in model (model_id=%u), internal_task_type=MEMCPY_ASYNC(5)",
        member->id, member->stream->Id_(), model_->Id_())));
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "associated task (member_task_id=%hu) on stream (member_stream_id=%d) in model (model_id=%u) "
        "for owner task (owner_task_id=%hu, owner_task_type=TASK_MEMSET(9)) on stream (owner_stream_id=%d)",
        member->id, member->stream->Id_(), model_->Id_(), first_->id, first_->stream->Id_())));
    EXPECT_FALSE(DlogRecordContains("task_type=TASK_DEFAULT(0), internal_task_type="));
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, CachedEnableDoesNotRevalidateDmaResources)
{
    PreparePcieRestore();
    for (TaskInfo* member : members_) {
        member->u.memcpyAsyncTaskInfo.dmaAddr = {};
        member->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = false;
    }
    MOCKER_CPP_VIRTUAL(first_->stream->Device_()->Driver_(), &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_OFFLINE)));
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    for (TaskInfo* member : members_) {
        EXPECT_EQ(
            memcmp(
                member->stream->GetHostSqeAddrByPos(member->pos), member->updateInfo->latestValidSqe.get(),
                GetTaskSqeBytes(member->sqeNum)),
            0);
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, DisableDoesNotRequireRetainedDmaDescriptorMetadata)
{
    PreparePcieRestore();
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    std::vector<std::shared_ptr<void>> normalBuffers;
    for (TaskInfo* member : members_) {
        normalBuffers.push_back(member->updateInfo->latestValidSqe);
        member->u.memcpyAsyncTaskInfo.dmaAddr = {};
        member->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = false;
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ExpectDisabled();
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    for (size_t index = 0U; index < members_.size(); ++index) {
        const auto* member = members_[index];
        EXPECT_EQ(member->updateInfo->latestValidSqe, normalBuffers[index]);
        const auto& update = member->updateInfo->updateQueue.back();
        EXPECT_EQ(update.launchNo, 3U);
        EXPECT_EQ(update.enabledUpdate, TaskEnabledUpdate::DISABLE);
        EXPECT_FALSE(update.hasParams);
        EXPECT_NE(update.hostSqeBuffer, normalBuffers[index]);
    }
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    for (size_t index = 0U; index < members_.size(); ++index) {
        const auto* member = members_[index];
        EXPECT_EQ(member->updateInfo->updateQueue.back().hostSqeBuffer, normalBuffers[index]);
        EXPECT_EQ(
            memcmp(
                member->stream->GetHostSqeAddrByPos(member->pos), normalBuffers[index].get(),
                GetTaskSqeBytes(member->sqeNum)),
            0);
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, MemcpySetUsesExistingStaticUpdateTypeValidation)
{
    CaptureGroup();
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    SetCount(100U);
    ASSERT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    ASSERT_TRUE(first_->updateInfo->latestParams.isValid);
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 100U);
    EXPECT_TRUE(GetLatestTaskEnabled(first_));
    EXPECT_TRUE(first_->isEnabled);
    for (const CaptureUpdateLayout layout : {CaptureUpdateLayout::UNSELECTED, CaptureUpdateLayout::STATIC}) {
        model_->updateLayout_ = layout;
        bool hasWork = false;
        ASSERT_EQ(model_->PrepareCompactTaskUpdates(hasWork), RT_ERROR_NONE);
        EXPECT_TRUE(hasWork);
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
        EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(first_), 1U);
    }
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    ApiImpl api;
    EXPECT_EQ(api.ModelUpdate(model_), RT_ERROR_MODEL_UPDATE_FAILED);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_TRUE(GetLatestTaskEnabled(first_));
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 100U);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, PendingMemcpyDisableRejectsStaticUpdateAndFaultsModel)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    SetCount(100U);
    MOCKER_CPP(&Stream::ReBuildDriverStreamResource).expects(never());
    ApiImpl api;
    EXPECT_EQ(api.ModelUpdate(model_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.count(first_), 1U);
    EXPECT_FALSE(first_->updateInfo->latestEnabled);
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_EQ(api.ModelTaskEnable(first_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.ModelTaskDisable(first_), RT_ERROR_MODEL_UPDATE_FAILED);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, StaticModeRejectsMemcpyStateAndPendingLaunchRequests)
{
    CaptureGroup();
    SetCount(100U);
    model_->updateLayout_ = CaptureUpdateLayout::STATIC;
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    EXPECT_FALSE(first_->updateInfo->latestEnabled);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().updateTask.size(), 1U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    ApiImpl api;
    EXPECT_EQ(api.ModelUpdate(model_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::STATIC);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, UbDmaDisableRejectsBeforePublishingRequestWithoutFault)
{
    CaptureGroup();
    for (TaskInfo* member : members_) {
        member->u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_UB;
    }
    EXPECT_TRUE(model_->SupportsFixedTask(first_));
    const auto originalStatus = model_->GetCaptureModelStatus();
    ApiImpl api;
    EXPECT_EQ(api.ModelTaskDisable(first_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_TRUE(GetLatestTaskEnabled(first_));
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_EQ(model_->GetCaptureModelStatus(), originalStatus);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_TRUE(model_->GetGraphUpdateInfo().curApplyUpdateTask.empty());
    EXPECT_EQ(GetTaskEnabledUpdateGroup(first_), members_);
    for (TaskInfo* member : members_) {
        EXPECT_EQ(member->updateInfo, nullptr);
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, OversizedParameterPreparationFaultsModel)
{
    CaptureGroup();
    SetCount(193U);
    EXPECT_EQ(Commit(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 193U);
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, DisabledOversizedParametersAreDeferredUntilEnabled)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    SetCount(193U);
    MOCKER_CPP_VIRTUAL(first_->stream->Device_()->Driver_(), &Driver::MemConvertAddr).expects(never());
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ExpectDisabled();
    EXPECT_NE(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 193U);
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 1U);
        EXPECT_FALSE(member->updateInfo->updateQueue.front().hasParams);
        EXPECT_EQ(member->updateInfo->updateQueue.front().enabledUpdate, TaskEnabledUpdate::DISABLE);
    }
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    MOCKER_CPP(&CaptureModel::ExecuteModel).expects(never());
    EXPECT_EQ(Commit(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    // Parameter preparation adopts the requested state; a failure faults the model without rolling it back.
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_TRUE(first_->updateInfo->latestEnabled);
    EXPECT_TRUE(first_->updateInfo->latestParams.isValid);
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 193U);
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE));
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, LegalParametersReplaceDeferredOversizedParameters)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    SetCount(193U);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    SetCount(80U);
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_NE(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_EQ(first_->updateInfo->latestParams.u.memcpyUpdateParams.count, 80U);
    PopCompletedTaskGroupUpdateItems(first_, model_->GetGraphUpdateInfo().launchCnt);
    EXPECT_EQ(members_[0]->u.memcpyAsyncTaskInfo.size, 64U);
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 16U);
    EXPECT_EQ(members_[2]->u.memcpyAsyncTaskInfo.size, 0U);
}

class CloudV2PcieSqeReadbackTest : public CloudV2MemcpyEnabledLaunchTest, public testing::WithParamInterface<bool> {};

TEST_P(CloudV2PcieSqeReadbackTest, FirstDisableCachesConvertedDeviceSqeOrFaultsOnReadFailure)
{
    CaptureGroup();
    for (TaskInfo* member : members_) {
        member->u.memcpyAsyncTaskInfo.copyType = RT_MEMCPY_DIR_D2D_PCIe;
        member->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = true;
        member->u.memcpyAsyncTaskInfo.dmaAddr = {};
        auto* sqe = reinterpret_cast<rtStarsSqe_t*>(member->stream->GetHostSqeAddrByPos(member->pos));
        sqe->pcieDmaSqe.header.type = RT_STARS_SQE_TYPE_PCIE_DMA;
        sqe->pcieDmaSqe.isConverted = 0U;
    }
    Driver* const driver = first_->stream->Device_()->Driver_();
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemConvertAddr).expects(never());
    if (GetParam()) {
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    } else {
        MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync)
            .expects(exactly(3))
            .will(invoke(+[](Driver*, void* dst, uint64_t capacity, const void* src, uint64_t bytes,
                             rtMemcpyKind_t kind, bool, uint32_t) {
                EXPECT_NE(src, nullptr);
                EXPECT_EQ(bytes, sizeof(rtStarsSqe_t));
                EXPECT_EQ(capacity, bytes);
                EXPECT_EQ(kind, RT_MEMCPY_DEVICE_TO_HOST);
                rtStarsSqe_t converted = {};
                converted.pcieDmaSqe.header.type = RT_STARS_SQE_TYPE_PCIE_DMA;
                converted.pcieDmaSqe.isConverted = 1U;
                converted.pcieDmaSqe.sq_tail_ptr = 17U;
                converted.pcieDmaSqe.sq_addr_low = 0x1000U;
                return memcpy_s(dst, capacity, &converted, bytes) == EOK ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE;
            }));
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    EXPECT_EQ(Commit(), GetParam() ? RT_ERROR_DRV_ERR : RT_ERROR_NONE);
    if (GetParam()) {
        EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
        EXPECT_EQ(first_->updateInfo->latestValidSqe, nullptr);
        EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
        return;
    }
    ExpectDisabled();
    for (size_t round = 0U; round < 2U; ++round) {
        ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        for (TaskInfo* member : members_) {
            const auto* cached = static_cast<const rtStarsSqe_t*>(member->updateInfo->latestValidSqe.get());
            ASSERT_NE(cached, nullptr);
            EXPECT_EQ(cached->pcieDmaSqe.isConverted, 1U);
            EXPECT_EQ(cached->pcieDmaSqe.sq_tail_ptr, 17U);
            EXPECT_EQ(memcmp(cached, member->stream->GetHostSqeAddrByPos(member->pos), sizeof(*cached)), 0);
            EXPECT_FALSE(member->updateInfo->updateQueue.back().hasParams);
            EXPECT_TRUE(member->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag);
        }
        ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
        ASSERT_EQ(Commit(), RT_ERROR_NONE);
        ExpectDisabled();
    }
}

INSTANTIATE_TEST_SUITE_P(SuccessAndDriverFailure, CloudV2PcieSqeReadbackTest, testing::Bool());

TEST_F(CloudV2MemcpyEnabledLaunchTest, PcieEnableReusesCachedSqeWithoutConvertingDescriptors)
{
    PreparePcieRestore();
    for (TaskInfo* member : members_) {
        ASSERT_NE(member->updateInfo->latestValidSqe, nullptr);
        const auto* normal = static_cast<const rtStarsSqe_t*>(member->updateInfo->latestValidSqe.get());
        EXPECT_NE(normal->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    }
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
    ExpectParameterLaunches({});
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 2U);
    ExpectParameterLaunches({});
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    for (TaskInfo* member : members_) {
        EXPECT_EQ(member->u.memcpyAsyncTaskInfo.copyType, RT_MEMCPY_DIR_D2D_PCIe);
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 2U);
        EXPECT_FALSE(member->updateInfo->updateQueue.back().hasParams);
        EXPECT_EQ(member->updateInfo->updateQueue.back().enabledUpdate, TaskEnabledUpdate::ENABLE);
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 3U);
    ExpectParameterLaunches({});
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 4U);
    ExpectParameterLaunches({});
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    std::vector<std::weak_ptr<void>> restoredBuffers;
    for (TaskInfo* member : members_) {
        const auto& update = member->updateInfo->updateQueue.back();
        EXPECT_EQ(update.hostSqeBuffer, member->updateInfo->latestValidSqe);
        restoredBuffers.emplace_back(update.hostSqeBuffer);
    }
    memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    SetCount(100U);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 5U);
    EXPECT_EQ(memcpyRestoreCalls, 5U);
    ExpectParameterLaunches({5U});
    std::vector<std::weak_ptr<void>> pendingBuffers;
    for (TaskInfo* member : members_) {
        pendingBuffers.emplace_back(member->updateInfo->updateQueue.back().hostSqeBuffer);
        EXPECT_EQ(member->updateInfo->latestValidSqe, member->updateInfo->updateQueue.back().hostSqeBuffer);
    }
    for (const auto& buffer : restoredBuffers) {
        EXPECT_FALSE(buffer.expired()); // Earlier Enable uploads still retain the replaced cache.
    }
    PopCompletedTaskGroupUpdateItems(first_, 1U);
    ExpectParameterLaunches({5U});
    PopCompletedTaskGroupUpdateItems(first_, 2U);
    ExpectParameterLaunches({5U});
    PopCompletedTaskGroupUpdateItems(first_, 4U);
    ExpectParameterLaunches({5U});
    for (const auto& buffer : restoredBuffers) {
        EXPECT_TRUE(buffer.expired());
    }
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 64U);
    EXPECT_EQ(members_[2]->u.memcpyAsyncTaskInfo.size, 32U);
    for (const auto& buffer : pendingBuffers) {
        EXPECT_FALSE(buffer.expired());
    }
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    PopCompletedTaskGroupUpdateItems(first_, 5U);
    ExpectParameterLaunches({});
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 36U);
    EXPECT_EQ(members_[2]->u.memcpyAsyncTaskInfo.size, 0U);
    EXPECT_EQ(memcpyReleasedDescriptors.size(), 3U);
    for (const auto& buffer : pendingBuffers) {
        EXPECT_FALSE(buffer.expired());
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(memcpyRestoreCalls, 5U);
    ExpectParameterLaunches({});
    for (TaskInfo* member : members_) {
        const auto* host = member->stream->GetHostSqeAddrByPos(member->pos);
        EXPECT_EQ(memcmp(host, member->updateInfo->latestValidSqe.get(), GetTaskSqeBytes(member->sqeNum)), 0);
    }
    DestroyCapturedModel();
    for (const auto& buffer : pendingBuffers) {
        EXPECT_TRUE(buffer.expired());
    }
    ASSERT_EQ(memcpyReleasedDescriptors.size(), 5U);
    for (const auto& entry : memcpyReleasedDescriptors) {
        EXPECT_EQ(entry.second, 1U);
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, SecondPcieParameterFailureRetainsFirstDescriptorUntilDestroy)
{
    PreparePcieRestore();
    memcpyRestoreFailure = memcpyRestoreCalls + 2U;
    SetCount(100U);
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    MOCKER(BatchSendH2DAsyncTask).expects(never());
    MOCKER_CPP(&CaptureModel::ExecuteModel).expects(never());
    EXPECT_EQ(Commit(), RT_ERROR_DRV_ERR);
    EXPECT_EQ(memcpyRestoreCalls, 5U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    // Parameter preparation adopts the requested state; a failure faults the model without rolling it back.
    EXPECT_TRUE(first_->isEnabled);
    EXPECT_TRUE(first_->updateInfo->latestEnabled);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_MODEL_EXE_FAILED);
    ASSERT_EQ(members_[0]->updateInfo->updateQueue.size(), 2U);
    ASSERT_EQ(members_[1]->updateInfo->updateQueue.size(), 1U);
    EXPECT_FALSE(members_[1]->updateInfo->updateQueue.front().hasParams);
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    DestroyCapturedModel();
    ASSERT_EQ(memcpyReleasedDescriptors.size(), 4U);
    for (const auto& entry : memcpyReleasedDescriptors) {
        EXPECT_EQ(entry.second, 1U);
    }
}

class CloudV2MemcpyCacheValidationTest : public CloudV2MemcpyEnabledLaunchTest,
                                         public testing::WithParamInterface<bool> {};

TEST_P(CloudV2MemcpyCacheValidationTest, EnableRejectsMissingCacheWithoutDmaConversion)
{
    PreparePcieRestore();
    const auto validSqe = first_->updateInfo->latestValidSqe;
    TaskUpdateInfo uncachedUpdate{};
    TaskInfo temporaryTask = *first_;
    // Cover missing update metadata and an existing updateInfo with no SQE cache.
    temporaryTask.updateInfo = GetParam() ? nullptr : &uncachedUpdate;
    temporaryTask.u.memcpyAsyncTaskInfo.dmaAddr = {};
    temporaryTask.u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = true;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    EXPECT_EQ(model_->PrepareTaskEnabledUpdate(&temporaryTask, true, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(dsts.empty());
    EXPECT_TRUE(srcs.empty());
    EXPECT_TRUE(sizes.empty());
    EXPECT_TRUE(uncachedUpdate.updateQueue.empty());
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    EXPECT_FALSE(first_->isEnabled);
    EXPECT_EQ(first_->updateInfo->latestValidSqe, validSqe);
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    // Enable copies the valid snapshot and does not attempt the failing conversion again.
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_EQ(memcpyRestoreCalls, 3U);
}

INSTANTIATE_TEST_SUITE_P(MissingUpdateInfoOrSqe, CloudV2MemcpyCacheValidationTest, testing::Bool());

TEST_F(CloudV2MemcpyEnabledLaunchTest, EnableCopyPreparationFailureRetainsCachedSqe)
{
    PreparePcieRestore();
    const auto validSqe = first_->updateInfo->latestValidSqe;
    TaskInfo temporaryTask = *first_;
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    MOCKER(AppendTaskUpdateCopy).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(model_->PrepareTaskEnabledUpdate(&temporaryTask, true, dsts, srcs, sizes), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(memcpyRestoreCalls, 3U);
    EXPECT_EQ(first_->updateInfo->updateQueue.size(), 1U);
    EXPECT_EQ(first_->updateInfo->latestValidSqe, validSqe);
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, FailedPcieParameterPreparationReleasesEveryQueuedDescriptorAndBuffer)
{
    PreparePcieRestore();
    memcpyUpdateChannel910B = RT_MEMCPY_CHANNEL_TYPE_PCIe;
    SetCount(193U);
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    EXPECT_EQ(Commit(), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(memcpyRestoreCalls, 6U);
    std::vector<std::weak_ptr<void>> buffers;
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 2U);
        buffers.emplace_back(member->updateInfo->updateQueue.back().hostSqeBuffer);
        EXPECT_FALSE(buffers.back().expired());
    }
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
    EXPECT_EQ(memcpyRestoreCalls, 6U);
    for (TaskInfo* member : members_) {
        EXPECT_EQ(member->updateInfo->updateQueue.size(), 2U);
    }
    EXPECT_EQ(members_.back()->u.memcpyAsyncTaskInfo.size, 32U);
    DestroyCapturedModel();
    ASSERT_EQ(memcpyReleasedDescriptors.size(), 6U);
    for (const auto& entry : memcpyReleasedDescriptors) {
        EXPECT_EQ(entry.second, 1U);
    }
    for (const auto& buffer : buffers) {
        EXPECT_TRUE(buffer.expired());
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, CompletedPcieDescriptorsTransferOwnershipBeforeDestroy)
{
    PreparePcieRestore();
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    PopCompletedTaskGroupUpdateItems(first_, model_->GetGraphUpdateInfo().launchCnt);
    for (TaskInfo* member : members_) {
        EXPECT_TRUE(member->updateInfo->updateQueue.empty());
        EXPECT_NE(member->u.memcpyAsyncTaskInfo.dmaAddr.phyAddr.src, nullptr);
    }
    EXPECT_TRUE(memcpyReleasedDescriptors.empty());
    DestroyCapturedModel();
    ASSERT_EQ(memcpyReleasedDescriptors.size(), 3U);
    for (const auto& entry : memcpyReleasedDescriptors) {
        EXPECT_EQ(entry.second, 1U);
    }
}

TEST_F(CloudV2MemcpyEnabledLaunchTest, MemberAllocationFailureFaultsModelAndRetainsAllocatedMembers)
{
    CaptureGroup();
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo, nullptr);
    }
    ApiImpl api;
    ASSERT_EQ(api.ModelTaskDisable(first_), RT_ERROR_NONE);
    MOCKER(static_cast<FixedNothrowNew>(&::operator new))
        .expects(exactly(2))
        .will(invoke(FailSecondMemcpyUpdateAllocation));
    EXPECT_EQ(Commit(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(GetLatestTaskEnabled(first_), 0U);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(model_->GetUpdateLayout(), CaptureUpdateLayout::UNSELECTED);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 0U);
    ASSERT_NE(members_[0]->updateInfo, nullptr);
    ASSERT_NE(members_[1]->updateInfo, nullptr);
    EXPECT_EQ(members_[2]->updateInfo, nullptr);
    EXPECT_EQ(members_[1]->updateInfo->latestParams.type, RT_TASK_MEMCPY);
    EXPECT_FALSE(members_[1]->updateInfo->latestParams.isValid);
    EXPECT_TRUE(members_[0]->updateInfo->updateQueue.empty());
    EXPECT_TRUE(members_[1]->updateInfo->updateQueue.empty());
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_EQ(api.ModelTaskEnable(first_), RT_ERROR_INVALID_VALUE);
    GlobalMockObject::verify();
}

namespace {
struct PendingEnabledCopy {
    void* destination;
    const void* source;
    uint64_t bytes;
};
std::vector<PendingEnabledCopy> pendingEnabledCopies;

rtError_t DeferEnabledCopy(
    void* destination, uint64_t capacity, const void* source, uint64_t bytes, rtMemcpyKind_t kind, Stream*,
    uint64_t* realSize, const std::shared_ptr<void>& guard, const rtTaskCfgInfo_t*, const rtD2DAddrCfgInfo_t*)
{
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_GE(capacity, bytes);
    EXPECT_EQ(guard, nullptr);
    pendingEnabledCopies.push_back({destination, source, bytes});
    *realSize = bytes;
    return RT_ERROR_NONE;
}

void CompleteEnabledCopies()
{
    for (const auto& copy : pendingEnabledCopies) {
        EXPECT_EQ(memcpy_s(copy.destination, copy.bytes, copy.source, copy.bytes), EOK);
    }
    pendingEnabledCopies.clear();
}
} // namespace

TEST_F(CloudV2MemcpyEnabledLaunchTest, RefreshPreparationFailurePreservesModelAfterAdvancingLaunchNumber)
{
    CaptureGroup();
    SetCount(80U);
    MOCKER_CPP(&CaptureModel::PrepareExternalEventRefreshInfo)
        .expects(once())
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));
    EXPECT_EQ(Commit(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 1U);
        EXPECT_EQ(member->updateInfo->updateQueue.front().launchNo, 1U);
    }
    EXPECT_EQ(model_->refCount_, 0U);
}

class CloudV2MemcpyExecutionFailureTest : public CloudV2MemcpyEnabledLaunchTest {
protected:
    void MockModelExecution() override
    {
        MOCKER_CPP(&CaptureModel::ExecuteModel).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
    }
};

TEST_F(CloudV2MemcpyExecutionFailureTest, ModelSubmissionFailurePreservesModelAndPreparedRound)
{
    CaptureGroup();
    SetCount(80U);
    EXPECT_EQ(Commit(), RT_ERROR_DRV_ERR);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::UPDATING);
    EXPECT_EQ(model_->CheckExecuteReady(), RT_ERROR_NONE);
    EXPECT_EQ(model_->GetGraphUpdateInfo().launchCnt, 1U);
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 1U);
        EXPECT_EQ(member->updateInfo->updateQueue.front().launchNo, 1U);
    }
    EXPECT_EQ(members_[1]->u.memcpyAsyncTaskInfo.size, 64U);
    EXPECT_EQ(model_->refCount_, 0U);
}

class CloudV2MemcpySubmissionFailureTest : public CloudV2MemcpyEnabledLaunchTest {
protected:
    void MockBatchSubmission() override
    {
        MOCKER(BatchSendH2DAsyncTask)
            .expects(once())
            .will(invoke(+[](void** destinations, const size_t* capacities, void** sources, const size_t* sizes,
                             size_t count, Stream* stream) {
                EXPECT_EQ(count, 3U);
                uint64_t actualSize = 0U;
                EXPECT_EQ(
                    DeferEnabledCopy(
                        destinations[0], capacities[0], sources[0], sizes[0], RT_MEMCPY_HOST_TO_DEVICE, stream,
                        &actualSize, nullptr, nullptr, nullptr),
                    RT_ERROR_NONE);
                return RT_ERROR_DRV_MEMORY;
            }));
    }
};

TEST_F(CloudV2MemcpySubmissionFailureTest, PartialGroupSubmissionFaultsModelAndRetainsAllBuffers)
{
    CaptureGroup();
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ScopeGuard complete([]() { CompleteEnabledCopies(); });
    EXPECT_EQ(Commit(), RT_ERROR_DRV_MEMORY);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_FALSE(first_->isEnabled);
    EXPECT_EQ(GetLatestTaskEnabled(first_), 0U);
    ASSERT_EQ(pendingEnabledCopies.size(), 1U);
    EXPECT_EQ(model_->refCount_, 0U);
    // Failed submission retains update items until outstanding copies have completed.
    std::vector<std::weak_ptr<void>> buffers;
    for (TaskInfo* member : members_) {
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 1U);
        buffers.emplace_back(member->updateInfo->updateQueue.front().hostSqeBuffer);
        EXPECT_FALSE(buffers.back().expired());
    }
    const auto* pendingSqe = static_cast<const rtStarsSqe_t*>(pendingEnabledCopies.front().source);
    EXPECT_EQ(pendingSqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(pendingSqe->phSqe.task_type, TS_TASK_TYPE_NOP);
    for (size_t index = 0U; index < members_.size(); ++index) {
        const TaskInfo* member = members_[index];
        const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(member->stream->GetHostSqeAddrByPos(member->pos));
        EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
    }
    CompleteEnabledCopies();
    PopCompletedTaskGroupUpdateItems(first_, std::numeric_limits<uint32_t>::max());
    for (const auto& buffer : buffers) {
        EXPECT_TRUE(buffer.expired());
    }
    EXPECT_EQ(model_->refCount_, 0U);
}

TEST_F(CloudV2MemcpySubmissionFailureTest, PartialParameterSubmissionRetainsSourcesUntilCopyCompletion)
{
    CaptureGroup();
    SetCount(100U);
    ScopeGuard complete([]() { CompleteEnabledCopies(); });
    EXPECT_EQ(Commit(), RT_ERROR_DRV_MEMORY);
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    ASSERT_EQ(pendingEnabledCopies.size(), 1U);
    std::vector<std::weak_ptr<void>> buffers;
    for (TaskInfo* member : members_) {
        ASSERT_NE(member->updateInfo, nullptr);
        ASSERT_EQ(member->updateInfo->updateQueue.size(), 1U);
        EXPECT_EQ(member->updateInfo->latestValidSqe, member->updateInfo->updateQueue.front().hostSqeBuffer);
        buffers.emplace_back(member->updateInfo->updateQueue.front().hostSqeBuffer);
    }
    for (const auto& buffer : buffers) {
        EXPECT_FALSE(buffer.expired());
    }
    EXPECT_EQ(model_->refCount_, 0U);
    CompleteEnabledCopies();
    PopCompletedTaskGroupUpdateItems(first_, std::numeric_limits<uint32_t>::max());
    for (TaskInfo* member : members_) {
        EXPECT_TRUE(member->updateInfo->updateQueue.empty());
        member->updateInfo->latestValidSqe.reset();
    }
    for (const auto& buffer : buffers) {
        EXPECT_TRUE(buffer.expired());
    }
    EXPECT_EQ(model_->refCount_, 0U);
}

class CloudV2MemcpyBoundaryTest : public CloudV2MemcpyEnabledLaunchTest,
                                  public testing::WithParamInterface<uint64_t> {};

TEST_P(CloudV2MemcpyBoundaryTest, FullGroupLengthAndTailSurviveRepeatedToggle)
{
    CaptureGroup();
    SetCount(GetParam());
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    EXPECT_TRUE(GetLatestTaskEnabled(first_));
    EXPECT_EQ(first_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    if (GetParam() > 64U) {
        const auto* sqe =
            reinterpret_cast<const rtStarsSqe_t*>(members_[1]->stream->GetHostSqeAddrByPos(members_[1]->pos));
        EXPECT_EQ(sqe->memcpyAsyncSqe.length, std::min<uint64_t>(64U, GetParam() - 64U));
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    ExpectDisabled();
    ASSERT_EQ(rtModelTaskEnable(first_), RT_ERROR_NONE);
    ASSERT_EQ(Commit(), RT_ERROR_NONE);
    uint64_t total = 0U;
    for (size_t index = 0U; index < members_.size(); ++index) {
        const uint64_t offset = index * 64U;
        const uint64_t expected = offset < GetParam() ? std::min<uint64_t>(64U, GetParam() - offset) : 0U;
        const auto* sqe =
            reinterpret_cast<const rtStarsSqe_t*>(members_[index]->stream->GetHostSqeAddrByPos(members_[index]->pos));
        if (expected == 0U) {
            EXPECT_EQ(sqe->phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
            EXPECT_EQ(sqe->phSqe.task_type, TS_TASK_TYPE_NOP);
        } else {
            EXPECT_EQ(sqe->memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
            EXPECT_EQ(sqe->memcpyAsyncSqe.length, expected);
        }
        total += expected;
    }
    EXPECT_EQ(total, GetParam());
    EXPECT_TRUE(GetLatestTaskEnabled(first_));
    EXPECT_TRUE(first_->isEnabled);
}

INSTANTIATE_TEST_SUITE_P(
    ZeroFragmentAndCapacity, CloudV2MemcpyBoundaryTest, testing::Values(0U, 1U, 63U, 64U, 65U, 192U));

class CloudV2MemcpyInvalidGroupTest : public CloudV2MemcpyEnabledLaunchTest,
                                      public testing::WithParamInterface<bool> {};

TEST_P(CloudV2MemcpyInvalidGroupTest, MissingGroupPointersFaultBeforeSubmission)
{
    CaptureGroup();
    auto& group = first_->u.memcpyAsyncTaskInfo.memcpyCaptureInfo->splitTasks;
    const auto original = group;
    Stream* const originalStream = members_[1]->stream;
    ScopeGuard restore([&group, original, originalStream]() {
        group = original;
        original[1]->stream = originalStream;
    });
    const bool missingStream = GetParam();
    if (!missingStream) {
        group.clear();
    } else {
        group[1]->stream = nullptr;
    }
    ASSERT_EQ(rtModelTaskDisable(first_), RT_ERROR_NONE);
    EXPECT_EQ(model_->CheckUpdateTask(), RT_ERROR_NONE);
    EXPECT_EQ(Commit(), missingStream ? RT_ERROR_INVALID_VALUE : RT_ERROR_MODEL_EXE_FAILED);
    EXPECT_FALSE(first_->updateInfo->latestEnabled);
    EXPECT_TRUE(model_->GetGraphUpdateInfo().updateTask.empty());
    EXPECT_TRUE(model_->GetGraphUpdateInfo().curApplyUpdateTask.empty());
    EXPECT_EQ(model_->GetCaptureModelStatus(), RtCaptureModelStatus::FAULT);
    EXPECT_EQ(Commit(), RT_ERROR_MODEL_EXE_FAILED);
    for (TaskInfo* member : original) {
        EXPECT_EQ(member->updateInfo != nullptr, missingStream || (member == first_));
    }
}

INSTANTIATE_TEST_SUITE_P(MissingPointers, CloudV2MemcpyInvalidGroupTest, testing::Bool());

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
    item.hasParams = true;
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
    EXPECT_TRUE(updates_.updateQueue.front().hasParams);
    EXPECT_EQ(updates_.latestValidSqe, updates_.updateQueue.front().hostSqeBuffer);
}

TEST_F(DynamicKernelCoverageTest, EnableRestoresLatestParameterSqeAfterParameterItemIsPopped)
{
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(model_->PrepareKernelTaskUpdateInfo(task_, dsts, srcs, sizes), RT_ERROR_NONE);
    const rtStarsSqe_t normal = streamSqe_;
    std::weak_ptr<void> latest = updates_.latestValidSqe;
    PopCompletedUpdateItems(task_, 1U);
    ASSERT_TRUE(updates_.updateQueue.empty());
    EXPECT_FALSE(latest.expired());
    void* const args = task_->u.aicTaskInfo.comm.args;

    model_->GetGraphUpdateInfo().launchCnt = 1U;
    ASSERT_EQ(model_->PrepareTaskEnabledUpdate(task_, false, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(updates_.updateQueue.size(), 1U);
    EXPECT_EQ(updates_.updateQueue.front().enabledUpdate, TaskEnabledUpdate::DISABLE);
    EXPECT_FALSE(updates_.updateQueue.front().hasParams);
    EXPECT_EQ(streamSqe_.phSqe.task_type, TS_TASK_TYPE_NOP);
    EXPECT_EQ(std::memcmp(updates_.latestValidSqe.get(), &normal, sizeof(normal)), 0);
    task_->isEnabled = false; // Adopt the prepared Disable state.
    PopCompletedUpdateItems(task_, 2U);
    EXPECT_TRUE(updates_.updateQueue.empty());
    EXPECT_FALSE(task_->isEnabled);
    EXPECT_EQ(task_->u.aicTaskInfo.comm.args, args);

    model_->GetGraphUpdateInfo().launchCnt = 2U;
    MOCKER(ToConstructSqe).expects(never());
    MOCKER(AllocateTaskSqeBuffer).expects(never());
    ASSERT_EQ(model_->PrepareTaskEnabledUpdate(task_, true, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(updates_.updateQueue.size(), 1U);
    EXPECT_EQ(updates_.updateQueue.front().hostSqeBuffer, updates_.latestValidSqe);
    EXPECT_EQ(srcs.back(), updates_.latestValidSqe.get());
    EXPECT_EQ(std::memcmp(&streamSqe_, &normal, sizeof(normal)), 0);
    task_->isEnabled = true; // Adopt the prepared Enable state.
    PopCompletedUpdateItems(task_, 3U);
    EXPECT_TRUE(updates_.updateQueue.empty());
    EXPECT_TRUE(task_->isEnabled);
    EXPECT_EQ(task_->u.aicTaskInfo.comm.args, args);
    EXPECT_EQ(updates_.latestValidSqe, latest.lock());
}

TEST_F(DynamicKernelCoverageTest, EnableAndParametersShareOneLaunchItemAndRefreshValidSqe)
{
    std::vector<void*> dsts;
    std::vector<void*> srcs;
    std::vector<size_t> sizes;
    ASSERT_EQ(model_->PrepareTaskEnabledUpdate(task_, false, dsts, srcs, sizes), RT_ERROR_NONE);
    task_->isEnabled = false;
    PopCompletedUpdateItems(task_, ++model_->GetGraphUpdateInfo().launchCnt);
    dsts.clear();
    srcs.clear();
    sizes.clear();
    // Enable with pending parameters is prepared entirely by the parameter path.
    ASSERT_EQ(model_->PrepareKernelTaskUpdateInfo(task_, dsts, srcs, sizes), RT_ERROR_NONE);
    ASSERT_EQ(updates_.updateQueue.size(), 1U);
    const auto& item = updates_.updateQueue.front();
    EXPECT_TRUE(item.hasParams);
    EXPECT_EQ(item.enabledUpdate, TaskEnabledUpdate::ENABLE);
    EXPECT_EQ(item.u.kernelInfo.args, &value_);
    EXPECT_EQ(updates_.latestValidSqe, item.hostSqeBuffer);
    EXPECT_EQ(std::memcmp(updates_.latestValidSqe.get(), &streamSqe_, sizeof(streamSqe_)), 0);
}

TEST_F(DynamicKernelCoverageTest, GraphPreparationPreservesEnableWhenUpdatingParameters)
{
    task_->isEnabled = 0U;
    updates_.latestEnabled = true;
    task_->updateFlag = static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_UPDATE);
    auto& graph = model_->GetGraphUpdateInfo();
    graph.updateTask.insert(task_);
    MOCKER(BatchSendH2DAsyncTask).expects(once()).will(returnValue(RT_ERROR_NONE));

    ASSERT_EQ(model_->PrepareGraphUpdateProc(rt_ut::UnwrapOrNull<Stream>(stream_)), RT_ERROR_NONE);
    EXPECT_TRUE(task_->isEnabled);
    EXPECT_EQ(task_->updateFlag, static_cast<uint8_t>(TaskUpdateFlag::RT_TASK_KEEP));
    ASSERT_EQ(updates_.updateQueue.size(), 1U);
    const auto& item = updates_.updateQueue.front();
    EXPECT_TRUE(item.hasParams);
    EXPECT_EQ(item.enabledUpdate, TaskEnabledUpdate::ENABLE);
    EXPECT_EQ(item.launchNo, graph.launchCnt);
    EXPECT_EQ(item.u.kernelInfo.args, &value_);
    EXPECT_EQ(updates_.latestValidSqe, item.hostSqeBuffer);
}

TEST_F(DynamicKernelCoverageTest, StateOnlyRetirementDoesNotReadParameterUnionOrOverwriteAdoptedState)
{
    TaskUpdateItem state = {};
    state.launchNo = 1U;
    state.enabledUpdate = TaskEnabledUpdate::DISABLE;
    state.u.kernelInfo.kernel = reinterpret_cast<Kernel*>(0x1U);
    state.u.kernelInfo.args = reinterpret_cast<void*>(0x2U);
    ASSERT_EQ(EnqueueTaskUpdate(task_, state), RT_ERROR_NONE);
    const auto original = task_->u.aicTaskInfo;
    task_->isEnabled = true; // A later prepared Enable state has already been adopted.
    PopCompletedUpdateItems(task_, 1U);
    EXPECT_TRUE(updates_.updateQueue.empty());
    EXPECT_TRUE(task_->isEnabled);
    EXPECT_EQ(task_->u.aicTaskInfo.kernel, original.kernel);
    EXPECT_EQ(task_->u.aicTaskInfo.comm.args, original.comm.args);
    EXPECT_EQ(task_->type, TS_TASK_TYPE_KERNEL_AICORE);
}

TEST_F(DynamicKernelCoverageTest, LatestSqeCacheIsReleasedWhenTaskUpdateInfoIsDestroyed)
{
    TaskInfo task = {};
    task.stream = task_->stream;
    task.type = TS_TASK_TYPE_MEMCPY;
    task.updateInfo = new TaskUpdateInfo{};
    TaskUpdateItem parameters = {};
    parameters.hasParams = true;
    parameters.launchNo = 1U;
    parameters.hostSqeBuffer = std::make_shared<rtStarsSqe_t>();
    std::weak_ptr<void> latest = parameters.hostSqeBuffer;
    ASSERT_EQ(EnqueueTaskUpdate(&task, parameters), RT_ERROR_NONE);
    parameters.hostSqeBuffer.reset();
    PopCompletedUpdateItems(&task, 1U);
    EXPECT_FALSE(latest.expired());
    TaskUpdateInfoFree(&task);
    EXPECT_TRUE(latest.expired());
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
