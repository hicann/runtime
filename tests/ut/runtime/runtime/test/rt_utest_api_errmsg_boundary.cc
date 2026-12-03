/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "rt_utest_api.hpp"
#include "rt_utest_stub.h"

namespace {
class ApiErrmsgBoundaryTest : public Test {
protected:
    void SetUp() override { MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api_))); }

    void TearDown() override { GlobalMockObject::verify(); }

    ApiDecorator api_{nullptr};
};

struct RangeHandleErrorCase {
    const char* name;
    rtError_t internalError;
    rtError_t publicError;
};

class RangeHandleErrorTest : public ApiErrmsgBoundaryTest, public testing::WithParamInterface<RangeHandleErrorCase> {};

class ModelAbortErrmsgTest : public Test {
protected:
    void SetUp() override
    {
        ASSERT_EQ(rtSetDevice(0), ACL_RT_SUCCESS);
        // Finish CREATE_STREAM tasks before installing mocks or releasing the device.
        ASSERT_EQ(ut::WaitForCurrentDeviceInitialization(), RT_ERROR_NONE);
        ClearLastDlogRecordLine();
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        ClearLastDlogRecordLine();
    }

    ApiDecorator impl_{nullptr};
    ApiErrorDecorator api_{&impl_};
};

struct UnsupportedModelAbortCase {
    bool decoupling;
    bool subModel;
    bool warningEnabled;
    const char* description;
};

class UnsupportedModelAbortTest : public ModelAbortErrmsgTest, public WithParamInterface<UnsupportedModelAbortCase> {};
class SupportedCaptureModelAbortTest : public ModelAbortErrmsgTest, public WithParamInterface<rtError_t> {};
} // namespace

TEST_P(UnsupportedModelAbortTest, ReturnsNotSupportedWithWarningWithoutForwarding)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    ASSERT_EQ(model.Setup(context), RT_ERROR_NONE);
    const auto& param = GetParam();
    if (param.decoupling) {
        model.SetSupportDecouplingEnable();
    }
    if (param.subModel) {
        model.SetSubCaptureModelEnable();
    }
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::ModelAbort).expects(never());
    // Only WARN logs are enabled, so the assertion also guards the log level.
    MOCKER(CheckLogLevel).defaults().will(returnValue(0));
    MOCKER(CheckLogLevel)
        .stubs()
        .with(mockcpp::any(), eq(DLOG_WARN))
        .will(returnValue(static_cast<int>(param.warningEnabled)));
    ClearLastDlogRecordLine();

    EXPECT_EQ(api_.ModelAbort(&model), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        DlogRecordContains(std::string(": ") + param.description + " does not support aborting model"),
        param.warningEnabled);
}

INSTANTIATE_TEST_SUITE_P(
    ModelAbort, UnsupportedModelAbortTest,
    Values(
        UnsupportedModelAbortCase{true, false, true, "ACL Graph"},
        UnsupportedModelAbortCase{false, true, true, "sub ACL Graph"},
        UnsupportedModelAbortCase{true, true, true, "sub ACL Graph"},
        UnsupportedModelAbortCase{true, false, false, "ACL Graph"}));

TEST_P(SupportedCaptureModelAbortTest, ForwardsModelAndPreservesImplementationResult)
{
    Context* const context = Runtime::Instance()->CurrentContext();
    ASSERT_NE(context, nullptr);
    CaptureModel model;
    ASSERT_EQ(model.Setup(context), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::ModelAbort)
        .expects(once())
        .with(eq(static_cast<Model*>(&model)))
        .will(returnValue(GetParam()));

    EXPECT_EQ(api_.ModelAbort(&model), GetParam());
    EXPECT_FALSE(DlogRecordContains("does not support aborting model"));
}

INSTANTIATE_TEST_SUITE_P(ModelAbort, SupportedCaptureModelAbortTest, Values(RT_ERROR_NONE, RT_ERROR_DRV_ERR));

TEST_F(ApiErrmsgBoundaryTest, PhysicalDeviceInfoUnsupportedDoesNotInvokeFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
    int64_t value = -1;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetPhyDeviceInfo)
        .expects(once())
        .with(eq(0U), eq(RT_MODULE_TYPE_SYSTEM), eq(RT_PHY_INFO_TYPE_MASTER_ID), eq(&value))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(
        rtGetPhyDeviceInfo(0U, RT_MODULE_TYPE_SYSTEM, RT_PHY_INFO_TYPE_MASTER_ID, &value),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(value, -1);
}

TEST_F(ApiErrmsgBoundaryTest, PhysicalDeviceInfoOtherErrorStillInvokesFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_DRV_ERR), mockcpp::any());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr)
        .expects(once())
        .with(eq(RT_ERROR_DRV_ERR))
        .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
    int64_t value = -1;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetPhyDeviceInfo)
        .expects(once())
        .with(eq(0U), eq(RT_MODULE_TYPE_SYSTEM), eq(RT_PHY_INFO_TYPE_MASTER_ID), eq(&value))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(
        rtGetPhyDeviceInfo(0U, RT_MODULE_TYPE_SYSTEM, RT_PHY_INFO_TYPE_MASTER_ID, &value),
        ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(value, -1);
}

TEST_F(ApiErrmsgBoundaryTest, DeviceStatusUnsupportedDoesNotInvokeFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
    rtDevStatus_t status = {};
    const rtDevStatus_t originalStatus = status;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetDeviceStatus)
        .expects(once())
        .with(eq(0), eq(&status))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(rtGetDeviceStatus(0, &status), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(status, originalStatus);
}

TEST_F(ApiErrmsgBoundaryTest, DeviceStatusOtherErrorStillInvokesFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_DRV_ERR), mockcpp::any());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr)
        .expects(once())
        .with(eq(RT_ERROR_DRV_ERR))
        .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
    rtDevStatus_t status = {};
    const rtDevStatus_t originalStatus = status;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetDeviceStatus)
        .expects(once())
        .with(eq(0), eq(&status))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(rtGetDeviceStatus(0, &status), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(status, originalStatus);
}

TEST_F(ApiErrmsgBoundaryTest, HdcServerUnsupportedDoesNotInvokeFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
    rtHdcServer_t server = nullptr;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::HdcServerCreate)
        .expects(once())
        .with(eq(0), eq(RT_HDC_SERVICE_TYPE_DMP), eq(&server))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(rtHdcServerCreate(0, RT_HDC_SERVICE_TYPE_DMP, &server), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(server, nullptr);
}

TEST_F(ApiErrmsgBoundaryTest, HdcServerOtherErrorStillInvokesFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_DRV_ERR), mockcpp::any());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr)
        .expects(once())
        .with(eq(RT_ERROR_DRV_ERR))
        .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
    rtHdcServer_t server = nullptr;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::HdcServerCreate)
        .expects(once())
        .with(eq(0), eq(RT_HDC_SERVICE_TYPE_DMP), eq(&server))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(rtHdcServerCreate(0, RT_HDC_SERVICE_TYPE_DMP, &server), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(server, nullptr);
}

TEST_F(ApiErrmsgBoundaryTest, UtilizationUnsupportedDoesNotInvokeFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
    uint8_t utilization = 0xFFU;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetAllUtilizations)
        .expects(once())
        .with(eq(0), eq(RT_UTIL_TYPE_AICORE), eq(&utilization))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(rtGetAllUtilizations(0, RT_UTIL_TYPE_AICORE, &utilization), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(utilization, 0xFFU);
}

TEST_F(ApiErrmsgBoundaryTest, UtilizationOtherErrorStillInvokesFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_DRV_ERR), mockcpp::any());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr)
        .expects(once())
        .with(eq(RT_ERROR_DRV_ERR))
        .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
    uint8_t utilization = 0xFFU;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetAllUtilizations)
        .expects(once())
        .with(eq(0), eq(RT_UTIL_TYPE_AICORE), eq(&utilization))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(rtGetAllUtilizations(0, RT_UTIL_TYPE_AICORE, &utilization), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(utilization, 0xFFU);
}

TEST_F(ApiErrmsgBoundaryTest, ServerIdUnsupportedDoesNotInvokeFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
    uint32_t serverId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetServerIDBySDID)
        .expects(once())
        .with(eq(0U), eq(&serverId))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(rtGetServerIDBySDID(0U, &serverId), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(serverId, UINT32_MAX);
}

TEST_F(ApiErrmsgBoundaryTest, ServerIdOtherErrorStillInvokesFallback)
{
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_DRV_ERR), mockcpp::any());
    MOCKER(GetRtExtErrCodeAndSetGlobalErr)
        .expects(once())
        .with(eq(RT_ERROR_DRV_ERR))
        .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
    uint32_t serverId = UINT32_MAX;
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetServerIDBySDID)
        .expects(once())
        .with(eq(0U), eq(&serverId))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(rtGetServerIDBySDID(0U, &serverId), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(serverId, UINT32_MAX);
}

namespace {
class BuffGetInfoRectificationTest : public Test {
protected:
    void TearDown() override { GlobalMockObject::verify(); }

    ApiDecorator impl_{nullptr};
    ApiErrorDecorator api_{&impl_};
    uint32_t input_ = 1U;
    uint32_t output_ = UINT32_MAX;
    uint32_t outputLen_ = sizeof(output_);
};

class BuffGetInfoInvalidTypeTest : public BuffGetInfoRectificationTest, public WithParamInterface<int32_t> {};
class BuffGetInfoValidTypeTest : public BuffGetInfoRectificationTest, public WithParamInterface<rtBuffGetCmdType> {};
class BuffGetInfoNullInputTest : public BuffGetInfoRectificationTest, public WithParamInterface<rtBuffGetCmdType> {};

class ErrmsgApiFallbackTest : public Test, public WithParamInterface<rtError_t> {
protected:
    void SetUp() override
    {
        MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&api_)));
        MOCKER(ApiMbuf::Instance).stubs().will(returnValue(static_cast<ApiMbuf*>(&mbufApi_)));
    }

    void TearDown() override { GlobalMockObject::verify(); }

    rtError_t ExpectConversionWithoutFallback() const
    {
        const rtError_t error = GetParam();
        rtError_t expected = ACL_RT_SUCCESS;
        if ((error == RT_ERROR_FEATURE_NOT_SUPPORT) || (error == RT_ERROR_DRV_NOT_SUPPORT)) {
            expected = ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
        } else if (error != RT_ERROR_NONE) {
            expected = ACL_ERROR_RT_DRV_INTERNAL_ERROR;
        }
        MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
        MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(once()).with(eq(error)).will(returnValue(expected));
        return expected;
    }

    rtError_t ExpectFallback(const bool convertUnsupported = false) const
    {
        const rtError_t error = GetParam();
        if (error == RT_ERROR_NONE) {
            MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
            MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
            return ACL_RT_SUCCESS;
        }
        if ((error == RT_ERROR_FEATURE_NOT_SUPPORT) || (error == RT_ERROR_DRV_NOT_SUPPORT)) {
            MOCKER(ErrorMessageUtils::FuncErrorReason).expects(never());
            if (convertUnsupported) {
                MOCKER(GetRtExtErrCodeAndSetGlobalErr)
                    .expects(once())
                    .with(eq(error))
                    .will(returnValue(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
            } else {
                MOCKER(GetRtExtErrCodeAndSetGlobalErr).expects(never());
            }
            return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;
        }
        MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(error), mockcpp::any());
        MOCKER(GetRtExtErrCodeAndSetGlobalErr)
            .expects(once())
            .with(eq(error))
            .will(returnValue(ACL_ERROR_RT_DRV_INTERNAL_ERROR));
        return ACL_ERROR_RT_DRV_INTERNAL_ERROR;
    }

    ApiDecorator api_{nullptr};
    ApiImplMbuf mbufApi_;
};

class ErrmsgStackFallbackTest : public ErrmsgApiFallbackTest {};

class ErrmsgDriverSourceTest : public Test {
protected:
    void SetUp() override
    {
        MOCKER(CheckLogLevel).stubs().will(returnValue(1));
        ClearLastDlogRecordLine();
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        ClearLastDlogRecordLine();
    }

    void AllowQueueInit() const
    {
        MOCKER(halGetAPIVersion).stubs().will(invoke(SupportedQueueVersion));
        MOCKER(halQueueInit).expects(once()).with(eq(3U)).will(returnValue(DRV_ERROR_NONE));
    }

    static drvError_t SupportedQueueVersion(int* version)
    {
        *version = 0x060000;
        return DRV_ERROR_NONE;
    }

    NpuDriver driver_;
};
} // namespace

TEST_P(BuffGetInfoInvalidTypeTest, ForwardsTypeAndPreservesImplementationError)
{
    const rtBuffGetCmdType type = static_cast<rtBuffGetCmdType>(GetParam());
    const void* expectedInput = &input_;
    void* expectedOutput = &output_;
    const uint32_t expectedSize = static_cast<uint32_t>(sizeof(input_));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::BuffGetInfo)
        .expects(once())
        .with(eq(type), eq(expectedInput), eq(expectedSize), eq(expectedOutput), eq(&outputLen_))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(api_.BuffGetInfo(type, &input_, sizeof(input_), &output_, &outputLen_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(output_, UINT32_MAX);
    EXPECT_EQ(outputLen_, sizeof(output_));
}

INSTANTIATE_TEST_SUITE_P(
    ErrmsgRectification, BuffGetInfoInvalidTypeTest,
    Values(INT32_MIN, -1, static_cast<int32_t>(RT_BUFF_GET_MAX), static_cast<int32_t>(RT_BUFF_GET_MAX) + 1, INT32_MAX));

TEST_P(BuffGetInfoValidTypeTest, ForwardsValidTypeAndPreservesImplementationError)
{
    const void* expectedInput = &input_;
    void* expectedOutput = &output_;
    const uint32_t expectedSize = static_cast<uint32_t>(sizeof(input_));
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::BuffGetInfo)
        .expects(once())
        .with(eq(GetParam()), eq(expectedInput), eq(expectedSize), eq(expectedOutput), eq(&outputLen_))
        .will(returnValue(RT_ERROR_DRV_ERR));

    EXPECT_EQ(api_.BuffGetInfo(GetParam(), &input_, sizeof(input_), &output_, &outputLen_), RT_ERROR_DRV_ERR);
    EXPECT_EQ(output_, UINT32_MAX);
    EXPECT_EQ(outputLen_, sizeof(output_));
}

INSTANTIATE_TEST_SUITE_P(
    ErrmsgRectification, BuffGetInfoValidTypeTest,
    Values(
        RT_BUFF_GET_MBUF_TIMEOUT_INFO, RT_BUFF_GET_MBUF_USE_INFO, RT_BUFF_GET_MBUF_TYPE_INFO,
        RT_BUFF_GET_MBUF_BUILD_INFO));

TEST_P(BuffGetInfoNullInputTest, RejectsNullInputWithoutForwarding)
{
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::BuffGetInfo).expects(never());

    EXPECT_EQ(api_.BuffGetInfo(GetParam(), nullptr, 0U, &output_, &outputLen_), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(output_, UINT32_MAX);
    EXPECT_EQ(outputLen_, sizeof(output_));
}

INSTANTIATE_TEST_SUITE_P(
    ErrmsgRectification, BuffGetInfoNullInputTest,
    Values(
        RT_BUFF_GET_MBUF_TIMEOUT_INFO, RT_BUFF_GET_MBUF_USE_INFO, RT_BUFF_GET_MBUF_TYPE_INFO,
        RT_BUFF_GET_MBUF_BUILD_INFO));

TEST_F(BuffGetInfoRectificationTest, RejectsNullOutputWithoutForwarding)
{
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::BuffGetInfo).expects(never());

    EXPECT_EQ(
        api_.BuffGetInfo(RT_BUFF_GET_MBUF_TIMEOUT_INFO, &input_, sizeof(input_), nullptr, &outputLen_),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(outputLen_, sizeof(output_));
}

TEST_F(BuffGetInfoRectificationTest, RejectsNullOutputLengthWithoutForwarding)
{
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&impl_), &Api::BuffGetInfo).expects(never());

    EXPECT_EQ(
        api_.BuffGetInfo(RT_BUFF_GET_MBUF_TIMEOUT_INFO, &input_, sizeof(input_), &output_, nullptr),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(output_, UINT32_MAX);
}

TEST_P(ErrmsgApiFallbackTest, QueryDevPidPreservesErrorConversionWithoutFallback)
{
    rtBindHostpidInfo_t info = {};
    int32_t devicePid = -1;
    const rtError_t expected = ExpectConversionWithoutFallback();
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::QueryDevPid)
        .expects(once())
        .with(eq(&info), eq(&devicePid))
        .will(returnValue(GetParam()));

    EXPECT_EQ(rtQueryDevPid(&info, &devicePid), expected);
    EXPECT_EQ(devicePid, -1);
}

TEST_P(ErrmsgApiFallbackTest, BuffConfirmReportsOnlyUnexpectedErrors)
{
    uint64_t buffer = UINT64_MAX;
    const rtError_t expected = ExpectFallback();
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::BuffConfirm)
        .expects(once())
        .with(eq(static_cast<void*>(&buffer)), eq(sizeof(buffer)))
        .will(returnValue(GetParam()));

    EXPECT_EQ(rtBuffConfirm(&buffer, sizeof(buffer)), expected);
    EXPECT_EQ(buffer, UINT64_MAX);
}

TEST_P(ErrmsgApiFallbackTest, BuffGetReportsOnlyUnexpectedErrors)
{
    uint64_t mbuf = 0U;
    uint64_t buffer = UINT64_MAX;
    const rtError_t expected = ExpectFallback();
    MOCKER_CPP_VIRTUAL(static_cast<ApiMbuf*>(&mbufApi_), &ApiMbuf::MbufGet)
        .expects(once())
        .with(eq(static_cast<rtMbufPtr_t>(&mbuf)), eq(static_cast<void*>(&buffer)), eq(sizeof(buffer)))
        .will(returnValue(GetParam()));

    EXPECT_EQ(rtBuffGet(&mbuf, &buffer, sizeof(buffer)), expected);
    EXPECT_EQ(buffer, UINT64_MAX);
}

TEST_P(ErrmsgApiFallbackTest, BuffPutReportsOnlyUnexpectedErrors)
{
    uint64_t mbuf = 0U;
    uint64_t buffer = UINT64_MAX;
    const rtError_t expected = ExpectFallback();
    MOCKER_CPP_VIRTUAL(static_cast<ApiMbuf*>(&mbufApi_), &ApiMbuf::MbufPut)
        .expects(once())
        .with(eq(static_cast<rtMbufPtr_t>(&mbuf)), eq(static_cast<void*>(&buffer)))
        .will(returnValue(GetParam()));

    EXPECT_EQ(rtBuffPut(&mbuf, &buffer), expected);
    EXPECT_EQ(buffer, UINT64_MAX);
}

INSTANTIATE_TEST_SUITE_P(
    ErrmsgRectification, ErrmsgApiFallbackTest, Values(RT_ERROR_NONE, RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_DRV_ERR));

TEST_P(ErrmsgStackFallbackTest, StackQueryReportsOnlyUnexpectedErrors)
{
    PlainProgram program;
    InitEmbeddedInnerHandle<Program>(&program);
    const uint32_t sentinel = 0U;
    const void* stack = &sentinel;
    uint32_t stackSize = UINT32_MAX;
    const rtError_t expected = ExpectFallback(GetParam() == RT_ERROR_FEATURE_NOT_SUPPORT);
    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::GetStackBuffer)
        .expects(once())
        .with(eq(static_cast<rtBinHandle>(&program)), eq(3U), eq(0U), eq(1U), eq(2U), eq(&stack), eq(&stackSize))
        .will(returnValue(GetParam()));

    EXPECT_EQ(rtGetStackBuffer(program.GetInnerHandle(), 3U, 0U, 1U, 2U, &stack, &stackSize), expected);
    EXPECT_EQ(stack, &sentinel);
    EXPECT_EQ(stackSize, UINT32_MAX);
}

INSTANTIATE_TEST_SUITE_P(
    ErrmsgRectification, ErrmsgStackFallbackTest,
    Values(RT_ERROR_NONE, RT_ERROR_FEATURE_NOT_SUPPORT, RT_ERROR_DRV_NOT_SUPPORT, RT_ERROR_DRV_ERR));

TEST_F(ErrmsgDriverSourceTest, MbufGetFailureIncludesDriverCodeAndRequestedSize)
{
    uint64_t mbuf = 0U;
    uint64_t buffer = UINT64_MAX;
    MOCKER(halBuffGet)
        .expects(once())
        .with(eq(reinterpret_cast<Mbuf*>(&mbuf)), eq(static_cast<void*>(&buffer)), eq(sizeof(buffer)))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(driver_.MbufGet(&mbuf, &buffer, sizeof(buffer)), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(buffer, UINT64_MAX);
    EXPECT_TRUE(DlogRecordContains("Call driver api halBuffGet failed"));
    EXPECT_TRUE(DlogRecordContains("drvRetCode=" + std::to_string(DRV_ERROR_INVALID_VALUE)));
    EXPECT_TRUE(DlogRecordContains("size=8(bytes)"));
}

TEST_F(ErrmsgDriverSourceTest, MbufGetSuccessDoesNotReportFailure)
{
    uint64_t mbuf = 0U;
    uint64_t buffer = UINT64_MAX;
    MOCKER(halBuffGet).expects(once()).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(driver_.MbufGet(&mbuf, &buffer, sizeof(buffer)), RT_ERROR_NONE);
    EXPECT_FALSE(DlogRecordContains("halBuffGet failed"));
}

TEST_F(ErrmsgDriverSourceTest, QueueQueryFailureIncludesOperationAndDeviceId)
{
    AllowQueueInit();
    MOCKER(halQueueQuery)
        .expects(once())
        .with(eq(3U), eq(QUEUE_QUERY_MAX_IOVEC_NUM), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(driver_.MemQueueInit(3), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_TRUE(DlogRecordContains("halQueueQuery failed while querying the maximum IOV count"));
    EXPECT_TRUE(DlogRecordContains("drvRetCode=" + std::to_string(DRV_ERROR_INVALID_VALUE)));
    EXPECT_TRUE(DlogRecordContains("drvDevId=3"));
}

TEST_F(ErrmsgDriverSourceTest, QueueQueryUnsupportedRemainsCompatible)
{
    AllowQueueInit();
    MOCKER(halQueueQuery)
        .expects(once())
        .with(eq(3U), eq(QUEUE_QUERY_MAX_IOVEC_NUM), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(driver_.MemQueueInit(3), RT_ERROR_NONE);
    EXPECT_FALSE(DlogRecordContains("halQueueQuery failed"));
    EXPECT_TRUE(DlogRecordContains("get max queue cnt"));
}

TEST_F(ApiErrmsgBoundaryTest, ForwardsRangeHandleArgumentsToApi)
{
    int fd = -1;
    const struct {
        void* ptr;
        size_t size;
        rtMemRangeHandleType handleType;
        uint64_t flags;
        void* handle;
    } inputs[] = {
        {nullptr, 0U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 7U, nullptr},
        {reinterpret_cast<void*>(UINTPTR_MAX), 4097U, RT_MEM_RANGE_HANDLE_TYPE_MAX, 1ULL << 32U, &fd},
    };
    // This fixture substitutes Api; parameter validation belongs to ApiErrorDecorator.
    for (const auto& input : inputs) {
        MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::MemGetHandleForAddressRange)
            .expects(once())
            .with(eq(input.ptr), eq(input.size), eq(input.handleType), eq(input.flags), eq(input.handle))
            .will(returnValue(RT_ERROR_NONE));
        EXPECT_EQ(
            rtMemGetHandleForAddressRange(input.ptr, input.size, input.handleType, input.flags, input.handle),
            ACL_RT_SUCCESS);
        EXPECT_EQ(fd, -1);
    }
}

TEST_P(RangeHandleErrorTest, ConvertsRangeHandleDriverErrorsWithoutWritingOutput)
{
    const auto& input = GetParam();
    void* const ptr = reinterpret_cast<void*>(0x1000U);
    int fd = -1;
    const auto handleType = RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD;
    SCOPED_TRACE(input.name);

    MOCKER_CPP_VIRTUAL(static_cast<Api*>(&api_), &Api::MemGetHandleForAddressRange)
        .expects(once())
        .with(eq(ptr), eq(size_t{4096}), eq(handleType), eq(uint64_t{0}), eq(static_cast<void*>(&fd)))
        .will(returnValue(input.internalError));

    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd), input.publicError);
    EXPECT_EQ(fd, -1);
}

INSTANTIATE_TEST_SUITE_P(
    DriverErrors, RangeHandleErrorTest,
    testing::Values(
        RangeHandleErrorCase{"invalid value", RT_ERROR_INVALID_VALUE, ACL_ERROR_RT_PARAM_INVALID},
        RangeHandleErrorCase{"driver input", RT_ERROR_DRV_INPUT, ACL_ERROR_RT_PARAM_INVALID},
        RangeHandleErrorCase{"unsupported feature", RT_ERROR_FEATURE_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT},
        RangeHandleErrorCase{"unsupported driver", RT_ERROR_DRV_NOT_SUPPORT, ACL_ERROR_RT_FEATURE_NOT_SUPPORT}));
