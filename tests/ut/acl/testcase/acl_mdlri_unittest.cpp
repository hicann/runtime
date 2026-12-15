/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <string>
#include <cassert>
#include <iostream>

#include "acl/acl.h"
#include "common/log_inner.h"
#include "acl/acl_rt.h"
#include "acl_rt_impl_base.h"

#include "set_device_vxx.h"
#include "runtime/dev.h"
#include "runtime/stream.h"
#include "runtime/context.h"
#include "runtime/event.h"
#include "runtime/mem.h"
#include "runtime/kernel.h"
#include "runtime/base.h"
#include "runtime/config.h"
#include "acl/acl_rt_allocator.h"
#include "acl_stub.h"
#define private public
#include "aclrt_impl/init_callback_manager.h"
#undef private

#include <gtest/gtest.h>
#include <gmock/gmock.h>

using namespace testing;
using namespace std;
using namespace acl;

class UTEST_ACL_Modelri : public testing::Test {
protected:
    void SetUp() override
    {
        MockFunctionTest::aclStubInstance().ResetToDefaultMock();
        ON_CALL(MockFunctionTest::aclStubInstance(), GetPlatformResWithLock(_, _)).WillByDefault(Return(true));
    }
    void TearDown() override { Mock::VerifyAndClear((void*)(&MockFunctionTest::aclStubInstance())); }
};

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureBegin)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclmdlRICaptureMode mode = ACL_MODEL_RI_CAPTURE_MODE_GLOBAL;
    auto ret = aclmdlRICaptureBegin(stream, mode);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamBeginCapture(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureBegin(stream, mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamBeginCapture(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureBegin(stream, mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureGetInfo)
{
    aclrtStream stream = (aclrtStream)0x01;
    auto ret = aclmdlRICaptureGetInfo(stream, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);
    aclmdlRICaptureStatus status = ACL_MODEL_RI_CAPTURE_STATUS_NONE;
    aclmdlRI modelRI = nullptr;
    ret = aclmdlRICaptureGetInfo(stream, &status, &modelRI);
    EXPECT_EQ(ret, ACL_SUCCESS);
    EXPECT_EQ(status, ACL_MODEL_RI_CAPTURE_STATUS_ACTIVE);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamGetCaptureInfo(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureGetInfo(stream, &status, &modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureEnd)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclmdlRI modelRI = nullptr;
    auto ret = aclmdlRICaptureEnd(stream, &modelRI);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamEndCapture(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureEnd(stream, &modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamEndCapture(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureEnd(stream, &modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIDebugPrint)
{
    aclmdlRI modelRI = (aclmdlRI)0x02;
    auto ret = aclmdlRIDebugPrint(modelRI);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelDebugDotPrint(_))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIDebugPrint(modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIDebugJsonPrint)
{
    aclmdlRI modelRI = (aclmdlRI)0x02;
    auto ret = aclmdlRIDebugJsonPrint(modelRI, "graph_dump.json", 0);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelDebugJsonPrint(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIDebugJsonPrint(modelRI, "graph_dump.json", 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelDebugJsonPrint(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRIDebugJsonPrint(modelRI, "graph_dump.json", 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureThreadExchangeMode)
{
    aclmdlRICaptureMode mode = ACL_MODEL_RI_CAPTURE_MODE_GLOBAL;
    auto ret = aclmdlRICaptureThreadExchangeMode(&mode);
    EXPECT_EQ(mode, ACL_MODEL_RI_CAPTURE_MODE_RELAXED);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtThreadExchangeCaptureMode(_))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureThreadExchangeMode(&mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtThreadExchangeCaptureMode(_))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureThreadExchangeMode(&mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIDestroy_CaptureModel)
{
    aclmdlRI modelRI = (aclmdlRI)0x02;
    auto ret = aclmdlRIDestroy(modelRI);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelDestroy(_)).WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIDestroy(modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIExecuteAsync_CaptureModel)
{
    aclmdlRI modelRI = (aclmdlRI)0x02;
    aclrtStream stream = (aclrtStream)0x01;
    auto ret = aclmdlRIExecuteAsync(modelRI, stream);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelExecute(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIExecuteAsync(modelRI, stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureTaskGrpBegin)
{
    aclrtStream stream = (aclrtStream)0x01;
    auto ret = aclmdlRICaptureTaskGrpBegin(stream);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamBeginTaskGrp(_))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureTaskGrpBegin(stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamBeginTaskGrp(_))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureTaskGrpBegin(stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureTaskGrpEnd)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclrtTaskGrp handle = nullptr;
    auto ret = aclmdlRICaptureTaskGrpEnd(stream, &handle);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamEndTaskGrp(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureTaskGrpEnd(stream, &handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamEndTaskGrp(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureTaskGrpEnd(stream, &handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureTaskUpdateBegin)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclrtTaskGrp handle = (aclrtTaskGrp)0x02;
    auto ret = aclmdlRICaptureTaskUpdateBegin(stream, handle);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamBeginTaskUpdate(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureTaskUpdateBegin(stream, handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamBeginTaskUpdate(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureTaskUpdateBegin(stream, handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureTaskUpdateEnd)
{
    aclrtStream stream = (aclrtStream)0x01;
    auto ret = aclmdlRICaptureTaskUpdateEnd(stream);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamEndTaskUpdate(_))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureTaskUpdateEnd(stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsStreamEndTaskUpdate(_))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureTaskUpdateEnd(stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIGetStreams)
{
    aclmdlRI modelRI = (aclmdlRI)0x01;
    aclrtStream streams = nullptr;
    uint32_t numStreams = 0;
    auto ret = aclmdlRIGetStreams(modelRI, &streams, &numStreams);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelGetStreams(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIGetStreams(modelRI, &streams, &numStreams);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIGetTasksByStream)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclmdlRITask tasks = nullptr;
    uint32_t numTasks = 0;
    auto ret = aclmdlRIGetTasksByStream(stream, &tasks, &numTasks);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamGetTasks(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIGetTasksByStream(stream, &tasks, &numTasks);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamGetTasks(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRIGetTasksByStream(stream, &tasks, &numTasks);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIGetTasks)
{
    int modelToken = 0;
    aclmdlRI modelRI = &modelToken; // Only the fully mocked ACL forwarding layer uses this token.
    aclmdlRITask task = nullptr;
    uint32_t numTasks = 1U;
    const aclError results[] = {
        ACL_SUCCESS, ACL_ERROR_RT_PARAM_INVALID, ACL_ERROR_RT_FEATURE_NOT_SUPPORT,
        ACL_ERROR_RT_INSUFFICIENT_INPUT_ARRAY};
    for (const auto result : results) {
        EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelGetTasks(modelRI, &task, &numTasks))
            .WillOnce(Return(result));
        EXPECT_EQ(aclmdlRIGetTasks(modelRI, &task, &numTasks), result);
    }
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIGetTasksQueryCount)
{
    int modelToken = 0;
    aclmdlRI modelRI = &modelToken;
    uint32_t numTasks = 0U;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelGetTasks(modelRI, nullptr, &numTasks))
        .WillOnce(DoAll(SetArgPointee<2>(5U), Return(ACL_SUCCESS)));
    EXPECT_EQ(aclmdlRIGetTasks(modelRI, nullptr, &numTasks), ACL_SUCCESS);
    EXPECT_EQ(numTasks, 5U);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIGetTasksOutputHandles)
{
    int modelToken = 0;
    int taskTokens[2] = {};
    aclmdlRI modelRI = &modelToken;
    aclmdlRITask tasks[3] = {};
    rtTask_t expected[3] = {&taskTokens[0], &taskTokens[1], nullptr};
    uint32_t numTasks = 3U;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelGetTasks(modelRI, tasks, &numTasks))
        .WillOnce(DoAll(SetArrayArgument<1>(expected, expected + 3), SetArgPointee<2>(2U), Return(ACL_SUCCESS)));
    EXPECT_EQ(aclmdlRIGetTasks(modelRI, tasks, &numTasks), ACL_SUCCESS);
    EXPECT_EQ(numTasks, 2U);
    for (size_t i = 0U; i < 3U; ++i) {
        EXPECT_EQ(tasks[i], expected[i]);
    }
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetType)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    aclmdlRITaskType type{};
    auto ret = aclmdlRITaskGetType(task, &type);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtTaskGetType(_, _)).WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRITaskGetType(task, &type);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclrtTaskGetSeqId)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    uint32_t id;
    auto ret = aclmdlRITaskGetSeqId(task, &id);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtTaskGetSeqId(_, _)).WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRITaskGetSeqId(task, &id);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetParams)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    aclmdlRITaskParams params;
    auto ret = aclmdlRITaskGetParams(task, &params);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetParams(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRITaskGetParams(task, &params);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetParams(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRITaskGetParams(task, &params);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetParamsNewTaskPayload)
{
    aclmdlRITask task = reinterpret_cast<aclmdlRITask>(0x01);
    aclmdlRITaskParams params = {};
    void* const dst = reinterpret_cast<void*>(0x1000U);
    void* const src = reinterpret_cast<void*>(0x2000U);
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetParams(task, _))
        .WillOnce(Invoke([dst, src](rtTask_t, rtTaskParams* const runtimeParams) {
            runtimeParams->type = RT_TASK_MEMCPY_2D;
            runtimeParams->memcpy2DTaskParams.dst = dst;
            runtimeParams->memcpy2DTaskParams.src = src;
            runtimeParams->memcpy2DTaskParams.dpitch = 128U;
            runtimeParams->memcpy2DTaskParams.spitch = 256U;
            runtimeParams->memcpy2DTaskParams.width = 32U;
            runtimeParams->memcpy2DTaskParams.height = 4U;
            runtimeParams->memcpy2DTaskParams.kind = RT_MEMCPY_KIND_HOST_TO_DEVICE;
            return RT_ERROR_NONE;
        }));

    EXPECT_EQ(aclmdlRITaskGetParams(task, &params), ACL_SUCCESS);
    EXPECT_EQ(params.type, ACL_MODEL_RI_TASK_MEMCPY_2D);
    EXPECT_EQ(params.memcpy2DTaskParams.dst, dst);
    EXPECT_EQ(params.memcpy2DTaskParams.src, src);
    EXPECT_EQ(params.memcpy2DTaskParams.dpitch, 128U);
    EXPECT_EQ(params.memcpy2DTaskParams.spitch, 256U);
    EXPECT_EQ(params.memcpy2DTaskParams.width, 32U);
    EXPECT_EQ(params.memcpy2DTaskParams.height, 4U);
    EXPECT_EQ(params.memcpy2DTaskParams.kind, ACL_MEMCPY_HOST_TO_DEVICE);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskSetParams)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    aclmdlRITaskParams params;
    auto ret = aclmdlRITaskSetParams(task, &params);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskSetParams(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRITaskSetParams(task, &params);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskSetParams(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRITaskSetParams(task, &params);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIKernelTaskGetAttribute)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    aclrtLaunchKernelAttrId attrId = ACL_RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE;
    aclrtLaunchKernelAttrValue attrValue;
    auto ret = aclmdlRIKernelTaskGetAttribute(task, attrId, &attrValue);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelKernelTaskGetAttribute(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIKernelTaskGetAttribute(task, attrId, &attrValue);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskDisable)
{
    aclmdlRITask task = (aclmdlRITask)0x01;
    auto ret = aclmdlRITaskDisable(task);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskDisable(_))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRITaskDisable(task);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskDisable(_))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRITaskDisable(task);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskEnable)
{
    uint32_t taskStorage = 0U;
    aclmdlRITask task = &taskStorage;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskEnable(task)).WillOnce(Return(RT_ERROR_NONE));
    EXPECT_EQ(aclmdlRITaskEnable(task), ACL_SUCCESS);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskEnableInvalidTask)
{
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskEnable(nullptr))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    EXPECT_EQ(aclmdlRITaskEnable(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskEnableRuntimeErrors)
{
    uint32_t taskStorage = 0U;
    aclmdlRITask task = &taskStorage;
    for (const auto error : {ACL_ERROR_RT_PARAM_INVALID, ACL_ERROR_RT_FEATURE_NOT_SUPPORT}) {
        SCOPED_TRACE(error);
        EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskEnable(task)).WillOnce(Return(error));
        EXPECT_EQ(aclmdlRITaskEnable(task), error);
    }
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetEnabled)
{
    uint32_t taskStorage = 0U;
    aclmdlRITask task = &taskStorage;
    uint32_t isEnabled = 0U;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetEnabled(task, &isEnabled))
        .WillOnce(DoAll(SetArgPointee<1>(1U), Return(RT_ERROR_NONE)));
    EXPECT_EQ(aclmdlRITaskGetEnabled(task, &isEnabled), ACL_SUCCESS);
    EXPECT_EQ(isEnabled, 1U);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetEnabledInvalidParams)
{
    uint32_t taskStorage = 0U;
    aclmdlRITask task = &taskStorage;
    uint32_t isEnabled = 9U;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetEnabled(nullptr, &isEnabled))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    EXPECT_EQ(aclmdlRITaskGetEnabled(nullptr, &isEnabled), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(isEnabled, 9U);
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetEnabled(task, nullptr))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    EXPECT_EQ(aclmdlRITaskGetEnabled(task, nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRITaskGetEnabledOutputAndErrors)
{
    int token = 0;
    aclmdlRITask task = &token;
    uint32_t enabled = 9U;
    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetEnabled(task, &enabled))
        .WillOnce(DoAll(SetArgPointee<1>(0U), Return(RT_ERROR_NONE)));
    EXPECT_EQ(aclmdlRITaskGetEnabled(task, &enabled), ACL_SUCCESS);
    EXPECT_EQ(enabled, 0U);
    for (const auto error : {ACL_ERROR_RT_PARAM_INVALID, ACL_ERROR_RT_FEATURE_NOT_SUPPORT}) {
        enabled = 9U;
        EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelTaskGetEnabled(task, &enabled)).WillOnce(Return(error));
        EXPECT_EQ(aclmdlRITaskGetEnabled(task, &enabled), error);
        EXPECT_EQ(enabled, 9U);
    }
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIUpdate)
{
    aclmdlRI modelRI = (aclmdlRI)0x01;
    auto ret = aclmdlRIUpdate(modelRI);
    EXPECT_EQ(ret, ACL_SUCCESS);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelUpdate(_)).WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIUpdate(modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelUpdate(_))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRIUpdate(modelRI);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICondHandleCreate)
{
    aclmdlRI modelRI = (aclmdlRI)0x01;
    aclmdlRICondHandle handle = nullptr;
    aclmdlRICondHandleFlag flag = ACL_MODEL_RI_COND_HANDLE_ASSIGN_DEFAULT;
    auto ret = aclmdlRICondHandleCreate(modelRI, 0, flag, &handle);
    EXPECT_EQ(ret, ACL_SUCCESS);

    ret = aclmdlRICondHandleCreate(nullptr, 0, flag, &handle);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRICondHandleCreate(modelRI, 0, flag, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelCondHandleCreate(_, _, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICondHandleCreate(modelRI, 0, flag, &handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelCondHandleCreate(_, _, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICondHandleCreate(modelRI, 0, flag, &handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICondHandleGetCondPtr)
{
    aclmdlRICondHandle handle = (aclmdlRICondHandle)0x01;
    uint64_t* ptr = nullptr;
    auto ret = aclmdlRICondHandleGetCondPtr(handle, &ptr);
    EXPECT_EQ(ret, ACL_SUCCESS);

    ret = aclmdlRICondHandleGetCondPtr(nullptr, &ptr);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRICondHandleGetCondPtr(handle, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelCondHandleGetCondPtr(_, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICondHandleGetCondPtr(handle, &ptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtModelCondHandleGetCondPtr(_, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICondHandleGetCondPtr(handle, &ptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRIAddCondTask)
{
    aclmdlRICondHandle condHandle = (aclmdlRICondHandle)0x01;
    aclmdlRI modelRIArray[2] = {(aclmdlRI)0x02, (aclmdlRI)0x03};
    aclmdlRICondTaskParams params = {};
    params.handle = condHandle;
    params.type = ACL_MODEL_RI_COND_TYPE_IF;
    params.size = 2;
    params.modelRIArray = modelRIArray;
    aclrtStream stream = (aclrtStream)0x01;
    auto ret = aclmdlRIAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, ACL_SUCCESS);

    ret = aclmdlRIAddCondTask(params, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamAddCondTask(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRIAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamAddCondTask(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRIAddCondTask(params, stream, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRICaptureToModelRIBegin)
{
    aclrtStream stream = (aclrtStream)0x01;
    aclmdlRI modelRI = (aclmdlRI)0x02;
    aclmdlRICaptureMode mode = ACL_MODEL_RI_CAPTURE_MODE_GLOBAL;
    auto ret = aclmdlRICaptureToModelRIBegin(stream, modelRI, mode);
    EXPECT_EQ(ret, ACL_SUCCESS);

    ret = aclmdlRICaptureToModelRIBegin(nullptr, modelRI, mode);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRICaptureToModelRIBegin(stream, nullptr, mode);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamBeginCaptureToModel(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRICaptureToModelRIBegin(stream, modelRI, mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtStreamBeginCaptureToModel(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRICaptureToModelRIBegin(stream, modelRI, mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(UTEST_ACL_Modelri, TestaclmdlRISetAttribute)
{
    aclmdlRI modelRI = (aclmdlRI)0x01;
    int32_t schMode = RT_MDL_SCH_EXCLUSIVE;
    auto ret = aclmdlRISetAttribute(modelRI, ACL_MDL_ATTR_SCH_MODE_INT32, &schMode);
    EXPECT_EQ(ret, ACL_SUCCESS);

    ret = aclmdlRISetAttribute(nullptr, ACL_MDL_ATTR_SCH_MODE_INT32, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRISetAttribute(modelRI, ACL_MDL_ATTR_SCH_MODE_INT32, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRISetAttribute(modelRI, ACL_MDL_ATTR_RESERVED, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    ret = aclmdlRISetAttribute(modelRI, static_cast<aclrtModelAttr>(ACL_MDL_ATTR_RESERVED + 1), &schMode);
    EXPECT_EQ(ret, ACL_ERROR_INVALID_PARAM);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsSetModelAttr(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_PARAM_INVALID));
    ret = aclmdlRISetAttribute(modelRI, ACL_MDL_ATTR_SCH_MODE_INT32, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    EXPECT_CALL(MockFunctionTest::aclStubInstance(), rtsSetModelAttr(_, _, _))
        .WillOnce(Return(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    ret = aclmdlRISetAttribute(modelRI, ACL_MDL_ATTR_SCH_MODE_INT32, &schMode);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}
