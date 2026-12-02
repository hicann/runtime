/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under
 * the terms and conditions of CANN Open Software License Agreement Version 2.0
 * (the "License"). Please refer to the License for details. You may not use
 * this file except in compliance with the License. THIS SOFTWARE IS PROVIDED ON
 * AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS
 * FOR A PARTICULAR PURPOSE. See LICENSE in the root of the software repository
 * for the full text of the License.
 */

#include <cstdlib>
#include <memory>
#include <string>
#include <unistd.h>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#include "api_handle_guard.h"
#include "api_impl_kernel_func.hpp"
#include "api_snapshot.hpp"
#include "base_david.hpp"
#include "common/rt_utest_context_reset_helper.hpp"
#include "context_manage.hpp"
#include "elf.hpp"
#include "engine.hpp"
#include "inner_thread_local.hpp"
#include "kernel.hpp"
#include "raw_device.hpp"
#include "runtime/rt.h"

using namespace cce::runtime;
using namespace testing;

class ApiKernelFuncTest : public Test {
protected:
    void TearDown() override { GlobalMockObject::verify(); }
};

// Only the cleanup regression needs a fixture that opens a device.
class ApiKernelFuncDeviceCleanupTest : public ApiKernelFuncTest {
protected:
    void TearDown() override
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        if (ownsDevice_) {
            ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
            ownsDevice_ = false;
        }
    }

    bool ownsDevice_ = false;
};

namespace {
// Address and symbol lookup need a current context without launching device tasks.
class KernelQueryContext final : public Context {
public:
    KernelQueryContext() : Context(nullptr, false)
    {
        queryDevice_.RefreshDevProperties({});
        device_ = &queryDevice_;
        SetState(ContextState::CTX_STATE_ACTIVE);
        ContextManage::InsertContext(this);
        InnerThreadLocalContainer::SetCurCtx(this);
    }

    ~KernelQueryContext() override
    {
        InnerThreadLocalContainer::SetCurCtx(previousContext_, previousInternalAccess_);
        EXPECT_EQ(ContextManage::RemoveContextFromSet(this), RT_ERROR_NONE);
        device_ = nullptr;
    }

private:
    RawDevice queryDevice_{0U};
    Context* const previousContext_ = InnerThreadLocalContainer::GetCurCtx();
    const bool previousInternalAccess_ = InnerThreadLocalContainer::IsInternalContextAccess();
};
} // namespace

TEST_F(ApiKernelFuncTest, QueryFunctionAddressSizeNameAndBinary)
{
    KernelQueryContext context;
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("testFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048U, 1024U, 0U, 0U, 0U);
    kernel.SetKernelLength1(64U);
    kernel.SetKernelLength2(32U);

    void* aicAddr = nullptr;
    void* aivAddr = nullptr;
    EXPECT_EQ(apiKernelFunc.FuncGetAddr(&kernel, &aicAddr, &aivAddr), RT_ERROR_NONE);

    size_t aicSize = 0U;
    size_t aivSize = 0U;
    EXPECT_EQ(apiKernelFunc.FuncGetSize(&kernel, &aicSize, &aivSize), RT_ERROR_NONE);
    EXPECT_EQ(aicSize, 64U);
    EXPECT_EQ(aivSize, 32U);

    char_t name[32] = {};
    EXPECT_EQ(apiKernelFunc.FuncGetName(&kernel, sizeof(name), name), RT_ERROR_NONE);
    EXPECT_STREQ(name, "testFunction");

    Program* binHandle = nullptr;
    EXPECT_EQ(apiKernelFunc.FunctionGetBinary(&kernel, &binHandle), RT_ERROR_NONE);
    EXPECT_EQ(binHandle, &program);
}

TEST_F(ApiKernelFuncTest, QueryFunctionAttribute)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_VECTOR);
    Kernel kernel("testFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_VECTOR, 0U, 0U, 0U, 0U, 0U);

    int64_t attrValue = 0;
    EXPECT_EQ(
        apiKernelFunc.FunctionGetAttribute(
            static_cast<rtFuncHandle>(&kernel), RT_FUNCTION_ATTR_KERNEL_TYPE, &attrValue),
        RT_ERROR_NONE);
    EXPECT_EQ(attrValue, static_cast<int64_t>(RT_KERNEL_ATTR_TYPE_VECTOR));

    kernel.SetSchedMode(RT_SCHEM_MODE_BATCH);
    EXPECT_EQ(
        apiKernelFunc.FunctionGetAttribute(
            static_cast<rtFuncHandle>(&kernel), RT_FUNCTION_ATTR_KERNEL_SCHED_MODE, &attrValue),
        RT_ERROR_NONE);
    EXPECT_EQ(attrValue, static_cast<int64_t>(RT_SCHEM_MODE_BATCH));

    EXPECT_EQ(
        apiKernelFunc.FunctionGetAttribute(static_cast<rtFuncHandle>(&kernel), RT_FUNCTION_ATTR_MAX, &attrValue),
        RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiKernelFuncTest, QueryFunctionAttributeRejectsInvalidKernelType)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("invalidType", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U, 0U, 0U, 0U, 0U);
    kernel.SetKernelAttrType(static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID));

    int64_t attrValue = 0;
    EXPECT_EQ(
        apiKernelFunc.FunctionGetAttribute(&kernel, RT_FUNCTION_ATTR_KERNEL_TYPE, &attrValue), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(attrValue, static_cast<int64_t>(RT_KERNEL_ATTR_TYPE_INVALID));
}

TEST_F(ApiKernelFuncTest, QueryFunctionParametersRejectsMissingParameterStorage)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("missingParams", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U, 0U, 0U, 0U, 0U);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(1U);
    kernel.SetParamInfos(std::shared_ptr<ElfParamInfo[]>());

    size_t offset = 17U;
    size_t size = 23U;
    EXPECT_EQ(apiKernelFunc.FunctionGetParamInfo(&kernel, 0U, &offset, &size), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(offset, 17U);
    EXPECT_EQ(size, 23U);
}

TEST_F(ApiKernelFuncTest, QueryFunctionParameters)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("testFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U, 0U, 0U, 0U, 0U);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(2U);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[2]);
    paramInfos[0].info.offset = 0U;
    paramInfos[0].info.size = 64U;
    paramInfos[1].info.offset = 64U;
    paramInfos[1].info.size = 128U;
    kernel.SetParamInfos(paramInfos);

    size_t paramCount = 0U;
    EXPECT_EQ(apiKernelFunc.FunctionGetParamCount(&kernel, &paramCount), RT_ERROR_NONE);
    EXPECT_EQ(paramCount, 2U);

    size_t paramOffset = 0U;
    size_t paramSize = 0U;
    EXPECT_EQ(apiKernelFunc.FunctionGetParamInfo(&kernel, 1U, &paramOffset, &paramSize), RT_ERROR_NONE);
    EXPECT_EQ(paramOffset, 64U);
    EXPECT_EQ(paramSize, 128U);
    EXPECT_EQ(apiKernelFunc.FunctionGetParamInfo(&kernel, 2U, &paramOffset, &paramSize), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiKernelFuncTest, QueryAvailableDynamicUbuf)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("testFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U, 0U, 0U, 0U, 0U);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetShareMemSize_(2048U);

    size_t dynamicUbufSize = 0U;
    EXPECT_EQ(apiKernelFunc.FunctionGetAvailDynUbufPerBlock(&kernel, 0U, &dynamicUbufSize), RT_ERROR_NONE);
    EXPECT_EQ(dynamicUbufSize, static_cast<size_t>(RT_SIMT_REMAIN_UB_SIZE - 2048U));
    EXPECT_EQ(apiKernelFunc.FunctionGetAvailDynUbufPerBlock(&kernel, 1U, &dynamicUbufSize), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiKernelFuncDeviceCleanupTest, TearDownReleasesDeviceWithUnreportedMockTask)
{
    const std::string originalStyle = GTEST_FLAG_GET(death_test_style);
    const ScopeGuard restoreStyle([&]() { GTEST_FLAG_SET(death_test_style, originalStyle); });
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    // A synthetic pending entry has no completion. Use an engine owned by this child.
    EXPECT_EXIT(
        {
            alarm(15U);
            const auto checkReset = [&]() {
                ASSERT_EQ(rtSetDevice(0), RT_ERROR_NONE);
                ownsDevice_ = true;
                Runtime* const runtime = Runtime::Instance();
                Context* const context = runtime->CurrentContext();
                ASSERT_NE(context, nullptr);
                RawDevice* const device = dynamic_cast<RawDevice*>(context->Device_());
                ASSERT_NE(device, nullptr);
                Engine* const engine = device->Engine_();
                ASSERT_NE(engine, nullptr);

                engine->AddPendingNum();
                TearDown();

                EXPECT_FALSE(ut::IsPrimaryDeviceActive());
            };
            checkReset();
            ApiSnapshot* const snapshot = Runtime::Instance()->ApiSnapshot_();
            if (snapshot != nullptr) {
                snapshot->StopSnapshotService();
            }
            std::_Exit(HasFailure() ? 1 : 0);
        },
        ExitedWithCode(0), "");
}

TEST_F(ApiKernelFuncTest, GetFunctionBySymbolValidatesAndReportsMissingSymbol)
{
    KernelQueryContext context;
    ApiImplKernelFunc apiKernelFunc;
    int symbol = 0;
    Kernel* kernel = nullptr;

    EXPECT_EQ(apiKernelFunc.GetFunctionBySymbol(nullptr, &kernel), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiKernelFunc.GetFunctionBySymbol(&symbol, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(apiKernelFunc.GetFunctionBySymbol(&symbol, &kernel), RT_ERROR_INVALID_DEVICE_FUNCTION);
}

TEST_F(ApiKernelFuncTest, ConvertFuncToKernelSupportsApiKernelFunc)
{
    ApiImplKernelFunc apiKernelFunc;
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel expectedKernel("testFunction", 0U, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0U, 0U, 0U, 0U, 0U);
    Kernel* symbolKernel = &expectedKernel;
    MOCKER_CPP_VIRTUAL(apiKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .expects(once())
        .with(mockcpp::any(), outBoundP(&symbolKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    int symbol = 0;
    Kernel* kernel = nullptr;
    ApiKernelFunc* const apiInstance = &apiKernelFunc;
    EXPECT_EQ(ConvertFuncToKernel(apiInstance, &symbol, kernel, __func__), RT_ERROR_NONE);
    EXPECT_EQ(kernel, &expectedKernel);
}
