/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <chrono>
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#define protected public
#define private public

#include "adx_log.h"
#include "config.h"
#include "runtime/dev.h"
#include "component/adx_server_manager.h"
#include "adx_datadump_server.h"
#include "adx_dump_record.h"
#include "ascend_hal.h"
#include "adx_hdc_device.h"

using namespace Adx;

class ADX_DATADUMP_SERVER_UTEST : public testing::Test {
protected:
    virtual void SetUp() { MOCKER_CPP(&Adx::AdxServerManager::WaitServerInitted).stubs().will(returnValue(true)); }
    virtual void TearDown()
    {
        GlobalMockObject::verify();
        while (Adx::AdxDumpRecord::Instance().GetDumpInitNum() > 0) {
            Adx::AdxDumpRecord::Instance().UpdateDumpInitNum(false);
        }
    }
};

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerInit_And_Uninit)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerReInit_And_ReUninit)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerReInit_And_ReUninit_Two)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 2);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerInit_AdxDumpRecord_Failed)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    MOCKER_CPP(&Adx::AdxDumpRecord::Init).stubs().will(returnValue(-1));
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerInit_CreateRecordProcess_Failed)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    MOCKER_CPP(&Adx::AdxDumpRecord::StartRecord).stubs().will(returnValue(IDE_DAEMON_ERROR));
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

// 线程创建失败负向用例已删除：实现已改用 std::thread（失败在 libstdc++ 内部抛
// system_error，由实现的 try/catch 捕获记日志），创建点不在本二进制的可 mock
// 编译单元内，mockcpp 无法注入。线程创建的正向路径由 Init/UnInit 各用例覆盖，
// 异常防御分支保留在实现内。
// 超时防回归用例（保留 master 侧意图，适配 std::thread 实现）：服务器线程未在
// 时限内完成初始化时，Init 不再静默空转等待 60s，直接快速返回错误。
// 独立 fixture：mockcpp 对同一函数重复 MOCKER 是向既有桩追加序列（先注册的
// 恒先命中），用例内无法覆盖 SetUp 的 WaitServerInitted=true 默认桩（run#8551
// 实测：覆盖不生效、Init 走成功分支）。本用例必须走超时分支，故脱离原 fixture，
// 空桩起步后直接注册 false 桩。
class ADX_DATADUMP_SERVER_TIMEOUT_UTEST : public testing::Test {
protected:
    virtual void SetUp() { MOCKER_CPP(&Adx::AdxServerManager::WaitServerInitted).stubs().will(returnValue(false)); }
    virtual void TearDown()
    {
        GlobalMockObject::verify();
        while (Adx::AdxDumpRecord::Instance().GetDumpInitNum() > 0) {
            Adx::AdxDumpRecord::Instance().UpdateDumpInitNum(false);
        }
    }
};

TEST_F(ADX_DATADUMP_SERVER_TIMEOUT_UTEST, AdxDataDumpServerInit_WaitServerInitted_Timeout)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerInit());
    const std::chrono::milliseconds cost =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);
    EXPECT_LT(cost.count(), 5000);
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerUnInit_RecordUninit_Failed)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    AdxDataDumpServerInit();
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    MOCKER_CPP(&Adx::AdxDumpRecord::UnInit).stubs().will(returnValue(-1)).then(returnValue(IDE_DAEMON_OK));
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, AdxDataDumpServerUnInit_ServerExit_Failed)
{
    MOCKER(rtGetRunMode).stubs().will(returnValue(1));
    AdxDataDumpServerInit();
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);

    MOCKER_CPP(&Adx::AdxServerManager::Exit)
        .stubs()
        .will(returnValue(IDE_DAEMON_ERROR))
        .then(returnValue(IDE_DAEMON_OK));
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, Helper_AdxDataDumpServerReInit_And_ReUninit)
{
    std::string hostPID = "456";
    (void)setenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str(), hostPID.c_str(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 2);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    (void)unsetenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, Helper_AdxDataDumpServerInit_Failed)
{
    MOCKER_CPP(&Adx::AdxDumpRecord::Init).stubs().will(returnValue(-1)).then(returnValue(IDE_DAEMON_OK));

    std::string hostPID = "456";
    (void)setenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str(), hostPID.c_str(), 0);
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    (void)unsetenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, Helper_AdxDataDumpServerUnInit_Failed)
{
    MOCKER_CPP(&Adx::AdxDumpRecord::UnInit).stubs().will(returnValue(-1)).then(returnValue(IDE_DAEMON_OK));

    std::string hostPID = "456";
    (void)setenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str(), hostPID.c_str(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    (void)unsetenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, Helper_AdxDataDumpServerInit_WithoutServer)
{
    std::string hostPID = "456";
    (void)setenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str(), hostPID.c_str(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 1);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    EXPECT_EQ(Adx::AdxDumpRecord::Instance().GetDumpInitNum(), 0);
    (void)unsetenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, Helper_AdxDataDumpServerUnInit_WithoutServer)
{
    MOCKER_CPP(&Adx::AdxServerManager::Exit).stubs().will(returnValue(IDE_DAEMON_ERROR));
    std::string hostPID = "456";
    (void)setenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str(), hostPID.c_str(), 0);
    EXPECT_EQ(IDE_DAEMON_OK, AdxDataDumpServerUnInit());
    (void)unsetenv(IdeDaemon::Common::Config::HELPER_HOSTPID.c_str());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, TimeProcess_FaultDevice)
{
    SharedPtr<AdxDevice> device = std::make_shared<AdxHdcDevice>();
    MOCKER_CPP(&Adx::AdxCommOptManager::GetDevice).stubs().will(returnValue(device));
    AdxServerManager manager;
    manager.TimerProcess();
    EXPECT_EQ(1, manager.faultyDevices_.size());
    manager.TimerProcess();
    EXPECT_EQ(1, manager.faultyDevices_.size());
    manager.TimerProcess();
    EXPECT_EQ(0, manager.faultyDevices_.size());
}

TEST_F(ADX_DATADUMP_SERVER_UTEST, TimeProcess_FaultToNormalDevice)
{
    SharedPtr<AdxDevice> device = std::make_shared<AdxHdcDevice>();
    MOCKER_CPP(&Adx::AdxCommOptManager::GetDevice).stubs().will(returnValue(device));
    MOCKER_CPP(&Adx::AdxServerManager::ServerInit).stubs().will(returnValue(false)).then(returnValue(true));
    AdxServerManager manager;
    manager.TimerProcess();
    EXPECT_EQ(1, manager.faultyDevices_.size());
    manager.TimerProcess();
    EXPECT_EQ(0, manager.faultyDevices_.size());
}
