/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <memory>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#define private public
#define protected public
#include "runtime.hpp"
#undef private
#undef protected

using namespace testing;
using namespace cce::runtime;

class RtUtestRuntimeDfxStub : public testing::Test {
protected:
    void SetUp() override
    {
        rt_ = Runtime::Instance();
        ASSERT_NE(rt_, nullptr);
        rt_->moduleBackupList_.clear();
        rt_->hbmRasThreadRunFlag_ = false;
        rt_->hbmRasProcFlag_ = HBM_RAS_WORKING;
    }

    void TearDown() override
    {
        rt_->moduleBackupList_.clear();
        rt_->hbmRasThreadRunFlag_ = false;
        rt_->hbmRasProcFlag_ = HBM_RAS_WORKING;
        GlobalMockObject::verify();
    }

    Runtime* rt_ = nullptr;
};

TEST_F(RtUtestRuntimeDfxStub, CreateReportRasThread_ReturnsNoneWithoutCreatingThread)
{
    EXPECT_EQ(rt_->CreateReportRasThread(), RT_ERROR_NONE);
    EXPECT_EQ(rt_->hbmRasThread_, nullptr);
}

TEST_F(RtUtestRuntimeDfxStub, DestroyReportRasThread_NoThreadIsNoOp)
{
    EXPECT_EQ(rt_->hbmRasThread_, nullptr);
    rt_->DestroyReportRasThread();
    EXPECT_EQ(rt_->hbmRasThread_, nullptr);
}

TEST_F(RtUtestRuntimeDfxStub, ReportRasRun_DoesNotChangeState)
{
    rt_->hbmRasThreadRunFlag_ = true;

    rt_->ReportRasRun();

    EXPECT_TRUE(rt_->hbmRasThreadRunFlag_.load());
    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_WORKING);
}

TEST_F(RtUtestRuntimeDfxStub, DeleteModuleBackupPoint_ClearsBackupList)
{
    rt_->moduleBackupList_.push_back(std::make_unique<Runtime::ModuleMemInfo>());
    ASSERT_FALSE(rt_->moduleBackupList_.empty());

    rt_->DeleteModuleBackupPoint();

    EXPECT_TRUE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfxStub, DeleteModuleBackupPoint_EmptyListStaysEmpty)
{
    ASSERT_TRUE(rt_->moduleBackupList_.empty());

    rt_->DeleteModuleBackupPoint();

    EXPECT_TRUE(rt_->moduleBackupList_.empty());
}
