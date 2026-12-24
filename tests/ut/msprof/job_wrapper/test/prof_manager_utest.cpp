/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "prof_manager.h"
#include "message.h"
#include <unistd.h>
#include "errno/error_code.h"
#include "msprof_dlog.h"
#include "hdc-log-stub.h"

using namespace analysis::dvvp::host;
using namespace analysis::dvvp::driver;
using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::transport;

class JOB_WRAPPER_PROF_MANAGER_UTEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, Handle_IdeCloudProfileProcess)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&ProfManager::CheckIfDevicesOnline).stubs().will(returnValue(false)).then(returnValue(true));

    MOCKER_CPP(&ProfManager::CheckHandleSuc).stubs().will(returnValue(true)).then(returnValue(false));

    MOCKER_CPP(&ProfManager::ProcessHandleFailed).stubs().will(returnValue(PROFILING_FAILED));

    auto entry = analysis::dvvp::host::ProfManager::instance();
    entry->isInited_ = true;
    EXPECT_EQ(PROFILING_FAILED, entry->Handle(nullptr));

    std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams());
    params->FromString(
        "{\"result_dir\":\"/tmp/\", "
        "\"devices\":\"1\",\"is_cancel\":true,\"profiling_mode\":\"def_mode\",\"host_profiling\":\"false\"}");
    entry->isInited_ = false;
    EXPECT_EQ(PROFILING_FAILED, entry->Handle(params));

    entry->isInited_ = true;
    EXPECT_EQ(PROFILING_FAILED, entry->Handle(params));  // Failed to CheckIfDevicesOnline
    EXPECT_EQ(PROFILING_SUCCESS, entry->Handle(params)); // Success to CheckHandleSuc
    EXPECT_EQ(PROFILING_FAILED, entry->Handle(params));  // Failed to ProcessHandleFailed
}

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, ProcessHandleFailed)
{
    GlobalMockObject::verify();

    std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams());
    auto entry = analysis::dvvp::host::ProfManager::instance();

    params->FromString(
        "{\"result_dir\":\"/tmp/\", \"devices\":\"aa\", \"job_id\":\"cloud\", \"profiling_mode\":\"system-wide\"}");
    EXPECT_EQ(PROFILING_FAILED, entry->ProcessHandleFailed(params));

    params->FromString(
        "{\"result_dir\":\"/tmp/\", \"devices\":\"1\", \"job_id\":\"cloud\", \"profiling_mode\":\"def_mode\"}");
    EXPECT_EQ(PROFILING_SUCCESS, entry->ProcessHandleFailed(params));
}

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, GetParamJsonStrContainsOpType)
{
    std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams());
    params->opType = "MatMul,Index";

    const std::string sampleJson = ProfManager::instance()->GetParamJsonStr(params);
    EXPECT_NE(std::string::npos, sampleJson.find("\"opType\":\"MatMul,Index\""));
}

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, WriteCtrlDataToFileRejectsInvalidData)
{
    GlobalMockObject::verify();
    auto entry = analysis::dvvp::host::ProfManager::instance();
    const std::string ctrlPath = "/tmp/pr7930_invalid_ctrl_data.json";
    (void)remove(ctrlPath.c_str());
    (void)remove((ctrlPath + ".done").c_str());

    ResetLastDlogRecordMsg();
    EXPECT_EQ(PROFILING_FAILED, entry->WriteCtrlDataToFile(ctrlPath, "", 0));
    EXPECT_NE(nullptr, strstr(GetLastDlogRecordMsg(), "Invalid write data for"));
    EXPECT_NE(nullptr, strstr(GetLastDlogRecordMsg(), "dataLen(0 bytes) is invalid"));

    EXPECT_EQ(PROFILING_FAILED, entry->WriteCtrlDataToFile(ctrlPath, "valid data", -1));
    EXPECT_NE(nullptr, strstr(GetLastDlogRecordMsg(), "dataLen(-1 bytes) is invalid"));
    (void)remove(ctrlPath.c_str());
    (void)remove((ctrlPath + ".done").c_str());
}

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, WriteCtrlDataToFileReportsOpenFailure)
{
    GlobalMockObject::verify();
    auto entry = analysis::dvvp::host::ProfManager::instance();
    const std::string missingDir = "/tmp/pr7930_missing_dir";
    const std::string ctrlPath = missingDir + "/ctrl_data.json";

    ResetLastDlogRecordMsg();
    EXPECT_EQ(PROFILING_FAILED, entry->WriteCtrlDataToFile(ctrlPath, "valid data", 10));
    EXPECT_EQ(-1, access(ctrlPath.c_str(), F_OK));
}

TEST_F(JOB_WRAPPER_PROF_MANAGER_UTEST, CheckIfDevicesOnlineReportsInvalidDeviceNumber)
{
    GlobalMockObject::verify();
    auto entry = analysis::dvvp::host::ProfManager::instance();
    std::string statusInfo;
    MOCKER(analysis::dvvp::driver::DrvGetDevNum).stubs().will(returnValue(0));
    EXPECT_FALSE(entry->CheckIfDevicesOnline("1", statusInfo));
    EXPECT_TRUE(statusInfo.empty());
    EXPECT_NE(nullptr, strstr(GetLastDlogRecordMsg(), "Get DevList failed."));
}
