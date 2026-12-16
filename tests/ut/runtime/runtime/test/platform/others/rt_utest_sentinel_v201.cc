/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "driver.hpp"
#include "runtime.hpp"
#include "runtime_tsch_defines.h"

namespace {
using namespace cce::runtime;

template <uint32_t status, drvError_t result = DRV_ERROR_NONE>
drvError_t QueryTsStatusStub(uint32_t deviceId, int type, void* param, size_t paramSize, void* out, size_t* outSize)
{
    EXPECT_EQ(deviceId, 0U);
    EXPECT_EQ(type, TSDRV_CTL_CMD_CTRL_MSG);
    EXPECT_EQ(paramSize, sizeof(tsdrv_ctrl_msg));
    EXPECT_NE(param, nullptr);
    EXPECT_NE(out, nullptr);
    EXPECT_NE(outSize, nullptr);
    if ((param == nullptr) || (out == nullptr) || (outSize == nullptr)) {
        return DRV_ERROR_INVALID_VALUE;
    }
    EXPECT_EQ(*outSize, sizeof(ts_ctrl_msg_body_t));

    const auto* const controlMessage = static_cast<const tsdrv_ctrl_msg*>(param);
    EXPECT_EQ(controlMessage->tsid, static_cast<uint32_t>(RT_TSC_ID));
    EXPECT_EQ(controlMessage->msg_len, sizeof(ts_ctrl_msg_body_t));
    EXPECT_NE(controlMessage->msg, nullptr);
    if (controlMessage->msg == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    const auto* const request = static_cast<const ts_ctrl_msg_body_t*>(controlMessage->msg);
    EXPECT_EQ(request->type, OP_QUERY_TS_STATUS);
    EXPECT_EQ(request->u.query_ts_status_info.ts_id, static_cast<uint32_t>(RT_TSC_ID));

    auto* const response = static_cast<ts_ctrl_msg_body_t*>(out);
    response->type = OP_QUERY_TS_STATUS;
    response->u.query_ts_status_info.status = status;
    *outSize = sizeof(ts_ctrl_msg_body_t);
    return result;
}

class SentinelV201Test : public testing::Test {
protected:
    void SetUp() override
    {
        runtime_ = Runtime::Instance();
        savedSentinelMode_ = runtime_->GetSentinelMode();
    }

    void TearDown() override
    {
        runtime_->SetSentinelMode(savedSentinelMode_);
        GlobalMockObject::verify();
    }

    Runtime* runtime_ = nullptr;
    bool savedSentinelMode_ = false;
};

TEST_F(SentinelV201Test, EnabledTsClearsSentinelMode)
{
    runtime_->SetSentinelMode(true);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<1U>));

    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_FALSE(runtime_->GetSentinelMode());
}

TEST_F(SentinelV201Test, DisabledTsSetsSentinelMode)
{
    runtime_->SetSentinelMode(false);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<0U>));

    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_TRUE(runtime_->GetSentinelMode());
}

TEST_F(SentinelV201Test, NonEnabledTsSetsSentinelMode)
{
    runtime_->SetSentinelMode(false);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<2U>));

    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_TRUE(runtime_->GetSentinelMode());
}

TEST_F(SentinelV201Test, RepeatedQueriesRefreshSentinelMode)
{
    runtime_->SetSentinelMode(false);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<0U>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_TRUE(runtime_->GetSentinelMode());
    GlobalMockObject::verify();

    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<1U>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_FALSE(runtime_->GetSentinelMode());
    GlobalMockObject::verify();

    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<0U>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_ERROR_NONE);
    EXPECT_TRUE(runtime_->GetSentinelMode());
}

TEST_F(SentinelV201Test, QueryFailurePreservesNormalMode)
{
    runtime_->SetSentinelMode(false);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<0U, DRV_ERROR_INVALID_VALUE>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_FALSE(runtime_->GetSentinelMode());
    GlobalMockObject::verify();

    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<0U, DRV_ERROR_NOT_SUPPORT>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_GET_DRV_ERRCODE(DRV_ERROR_NOT_SUPPORT));
    EXPECT_FALSE(runtime_->GetSentinelMode());
}

TEST_F(SentinelV201Test, QueryFailurePreservesSentinelMode)
{
    runtime_->SetSentinelMode(true);
    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<1U, DRV_ERROR_INVALID_VALUE>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    EXPECT_TRUE(runtime_->GetSentinelMode());
    GlobalMockObject::verify();

    MOCKER(halTsdrvCtl).expects(once()).will(invoke(QueryTsStatusStub<1U, DRV_ERROR_NOT_SUPPORT>));
    EXPECT_EQ(GetDrvSentinelMode(), RT_GET_DRV_ERRCODE(DRV_ERROR_NOT_SUPPORT));
    EXPECT_TRUE(runtime_->GetSentinelMode());
}
} // namespace
