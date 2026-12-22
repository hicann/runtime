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
#include "trace_attr.h"
#include "trace_driver_api.h"
#include "ascend_hal.h"
#include <pwd.h>
#include <grp.h>

class TraceAttrUtest : public testing::Test {
protected:
    virtual void SetUp() { system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] Start test case"); }

    virtual void TearDown()
    {
        system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test case");
        GlobalMockObject::verify();
    }

    static void SetUpTestCase() { system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] Start test suite"); }

    static void TearDownTestCase() { system("echo [DBG][TEST][`date +%Y-%m-%d-%H-%M-%S`] End test suite"); }
};

extern "C" {
uint32_t TraceAttrGetPlatform(void);
}
TEST_F(TraceAttrUtest, TraceAttrInit)
{
    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "null", 1);
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_HOST_SIDE, TraceAttrGetPlatform());
    TraceAttrExit();
    unsetenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT");
}

TEST_F(TraceAttrUtest, TraceAttrGetPlatform)
{
    MOCKER(TraceDriverInit).stubs().will(returnValue(TRACE_FAILURE));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_INVALID_VALUE, TraceAttrGetPlatform());
    TraceAttrExit();
}

drvError_t drvGetPlatformInfoStub(uint32_t* info)
{
    *info = 0; // DEVICE_SIDE
    return DRV_ERROR_NONE;
}

TEST_F(TraceAttrUtest, TraceAttrGetPlatformHelperHost)
{
    MOCKER(drvGetDevNum).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_INVALID_VALUE, TraceAttrGetPlatform());
    TraceAttrExit();
}

TEST_F(TraceAttrUtest, TraceAttrHelperDevice)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfoStub));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_DEVICE_SIDE, TraceAttrGetPlatform());
    TraceAttrExit();
}

TEST_F(TraceAttrUtest, TraceAttrGetuidFailed)
{
    MOCKER(getuid).stubs().will(returnValue(INT32_MAX));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_FAILURE, ret);

    TraceAttrExit();
}

// issue #767: general server (pure cpu) scene. dlopen driver fails so platform stays
// invalid; cpu-only trace features must still be supported, only the device side is not.
TEST_F(TraceAttrUtest, AtraceCheckSupported_PureCpu)
{
    MOCKER(TraceDriverInit).stubs().will(returnValue(TRACE_FAILURE));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_INVALID_VALUE, TraceAttrGetPlatform());
    EXPECT_TRUE(AtraceCheckSupported());        // cpu-only features supported
    EXPECT_FALSE(AtraceCheckDeviceSupported()); // device-interacting features not supported
    TraceAttrExit();
}

drvError_t drvGetPlatformInfoHostStub(uint32_t* info)
{
    *info = 1; // HOST_SIDE
    return DRV_ERROR_NONE;
}

drvError_t drvGetDevNumStub(uint32_t* numDev)
{
    *numDev = 1;
    return DRV_ERROR_NONE;
}

// host side with a real npu device: both cpu-only and device-interacting features supported.
TEST_F(TraceAttrUtest, AtraceCheckSupported_Host)
{
    // mock the driver query explicitly instead of relying on the default value in
    // ascend_hal_stub.c, so the host side truth table does not depend on the stub.
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfoHostStub));
    MOCKER(drvGetDevNum).stubs().will(invoke(drvGetDevNumStub));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_HOST_SIDE, TraceAttrGetPlatform());
    EXPECT_TRUE(AtraceCheckSupported());
    EXPECT_TRUE(AtraceCheckDeviceSupported());
    TraceAttrExit();
}

// device side: neither cpu-only nor device-interacting trace features are supported.
TEST_F(TraceAttrUtest, AtraceCheckSupported_Device)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfoStub));
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);

    EXPECT_EQ(PLATFORM_DEVICE_SIDE, TraceAttrGetPlatform());
    EXPECT_FALSE(AtraceCheckSupported());
    EXPECT_FALSE(AtraceCheckDeviceSupported());
    TraceAttrExit();
}

TEST_F(TraceAttrUtest, TestEnvTimeout)
{
    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "180000", 1);
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);
    EXPECT_EQ(180000, TraceGetTimeout());

    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "0", 1);
    ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);
    EXPECT_EQ(0, TraceGetTimeout());

    unsetenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT");
}

TEST_F(TraceAttrUtest, TestEnvTimeout_InvalidValue)
{
    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "180001", 1);
    auto ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);
    EXPECT_EQ(0, TraceGetTimeout());

    setenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT", "-1", 1);
    ret = TraceAttrInit();
    EXPECT_EQ(TRACE_SUCCESS, ret);
    EXPECT_EQ(0, TraceGetTimeout());

    unsetenv("ASCEND_LOG_DEVICE_FLUSH_TIMEOUT");
}

TEST_F(TraceAttrUtest, TestEnvGidUnset)
{
    unsetenv("ASCEND_LOG_GID");
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(getgid(), TraceAttrGetGid());
    TraceAttrExit();
}

TEST_F(TraceAttrUtest, TestEnvGidValid)
{
    const std::string gid = std::to_string(getegid());
    setenv("ASCEND_LOG_GID", gid.c_str(), 1);
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(static_cast<uint32_t>(getegid()), TraceAttrGetGid());
    TraceAttrExit();
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestEnvGidInvalid)
{
    const char* values[] = {"", "abc", "-1", "4294967295", "4294967296", "12x"};
    for (const char* value : values) {
        setenv("ASCEND_LOG_GID", value, 1);
        EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
        EXPECT_EQ(getgid(), TraceAttrGetGid()) << "value=" << value;
        TraceAttrExit();
    }
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestEnvGidNotGroupMember)
{
    MOCKER(geteuid).stubs().will(returnValue(1000));
    MOCKER(getgroups).stubs().will(returnValue(0));
    setenv("ASCEND_LOG_GID", "4294967294", 1);
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(getgid(), TraceAttrGetGid());
    TraceAttrExit();
    unsetenv("ASCEND_LOG_GID");
}

static int32_t GetGroupsSupplementaryStub(int size, gid_t* list)
{
    if ((list != nullptr) && (size > 0)) {
        list[0] = 60000;
    }
    return 1;
}

TEST_F(TraceAttrUtest, TestEnvGidSupplementaryGroup)
{
    const gid_t supplementaryGid = 60000;
    MOCKER(geteuid).stubs().will(returnValue(1000));
    MOCKER(getgroups).stubs().will(invoke(GetGroupsSupplementaryStub));

    const std::string gid = std::to_string(supplementaryGid);
    setenv("ASCEND_LOG_GID", gid.c_str(), 1);
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(supplementaryGid, TraceAttrGetGid());
    TraceAttrExit();
    GlobalMockObject::verify();
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestEnvGidRootArbitrary)
{
    MOCKER(geteuid).stubs().will(returnValue(0));
    setenv("ASCEND_LOG_GID", "4294967294", 1);
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(4294967294U, TraceAttrGetGid());
    TraceAttrExit();
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestEnvGidGroupListMallocFailed)
{
    MOCKER(geteuid).stubs().will(returnValue(1000));
    MOCKER(getgroups).stubs().will(returnValue(1));
    setenv("ASCEND_LOG_GID", "4294967294", 1);
    MOCKER(AdiagMalloc).stubs().will(returnValue((void*)NULL));
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(getgid(), TraceAttrGetGid());
    TraceAttrExit();
    GlobalMockObject::verify();
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestEnvGidGroupListFailed)
{
    MOCKER(geteuid).stubs().will(returnValue(1000));
    setenv("ASCEND_LOG_GID", "4294967294", 1);
    MOCKER(getgroups).stubs().will(returnValue(-1));
    EXPECT_EQ(TRACE_SUCCESS, TraceAttrInit());
    EXPECT_EQ(getgid(), TraceAttrGetGid());
    TraceAttrExit();
    GlobalMockObject::verify();
    unsetenv("ASCEND_LOG_GID");
}

TEST_F(TraceAttrUtest, TestGlobalAttr)
{
    TraceGlobalAttr attr = {1, 32, 100};
    EXPECT_EQ(TRACE_FAILURE, TraceSetGlobalAttr(nullptr));
    EXPECT_EQ(TRACE_SUCCESS, TraceSetGlobalAttr(&attr));
    EXPECT_EQ(1, TraceAttrGetSaveMode());
    EXPECT_EQ(32, TraceAttrGetGlobalDevId());
    EXPECT_EQ(100, TraceAttrGetGlobalPid());
}
