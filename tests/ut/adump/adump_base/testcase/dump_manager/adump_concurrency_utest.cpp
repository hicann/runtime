/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "mockcpp/mockcpp.hpp"
#include "dump_manager.h"
#include "utils.h"
#include "adx_dump_record.h"
#include "adx_dump_process.h"
#include "adx_datadump_server.h"

using namespace Adx;

namespace {
static void WaitInterval_stub(uint32_t intervalSec) { (void)intervalSec; }

class StartGate {
public:
    explicit StartGate(int32_t parties) : parties_(parties) {}
    void ReadyAndWait()
    {
        std::unique_lock<std::mutex> lk(mtx_);
        ++ready_;
        cv_.notify_all();
        cv_.wait(lk, [this]() { return ready_ >= parties_; });
    }

private:
    std::mutex mtx_;
    std::condition_variable cv_;
    int32_t parties_;
    int32_t ready_{0};
};

constexpr char kDumpSwitchOnConfig[] = R"({"dump": {"dump_path": "./", "dump_op_switch": "on"}})";

std::mutex g_probeMtx;
std::vector<std::string> g_probeSamples;

int32_t ConcurrencyProbeCallback(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    (void)dumpSwitch;
    if (dumpConfig == nullptr || size <= 0) {
        return 0;
    }
    const std::lock_guard<std::mutex> lk(g_probeMtx);
    g_probeSamples.emplace_back(dumpConfig, static_cast<size_t>(size));
    return 0;
}

int32_t ConcurrencyMessageCallback(const DumpChunk*, int32_t) { return 0; }

constexpr uint32_t kProbeModuleBase = 3000;
} // namespace

#define JSON_BASE ADUMP_BASE_DIR "stub/data/json/"

class AdumpConcurrencyUtest : public testing::Test {
protected:
    void SetUp() override
    {
        MOCKER(DumpResourceSafeMap::WaitInterval).stubs().will(invoke(WaitInterval_stub));
        MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
        // 本组用例每个 TEST_F 都会注册回调，而回调表是进程级单例、Reset() 也不清。
        // 留下 disableCallbackFunc_ 会让后续同一 moduleId 的注册把 DISABLE 回调顶掉成
        // 启用回调，进而污染别的用例（必然顺序下能过只是因为它恰好排在最后）。这里直接复位。
        DumpManager::Instance().enableCallbackFunc_.clear();
        DumpManager::Instance().disableCallbackFunc_.clear();
    }
    void TearDown() override
    {
        DumpManager::Instance().enableCallbackFunc_.clear();
        DumpManager::Instance().disableCallbackFunc_.clear();
        DumpManager::Instance().Reset();
        DumpManager::Instance().opInfoRecordPath_.clear();
        GlobalMockObject::verify();
    }
};

TEST_F(AdumpConcurrencyUtest, Test_AdxDumpRecord_UpdateDumpInitNum_ConcurrentRmwBalance)
{
    constexpr int32_t kPrecharge = 100;
    constexpr int32_t kThreads = 8;
    for (int32_t i = 0; i < kPrecharge; ++i) {
        AdxDumpRecord::Instance().UpdateDumpInitNum(true);
    }
    const int32_t startNum = AdxDumpRecord::Instance().GetDumpInitNum();

    StartGate gate(kThreads);
    std::vector<std::thread> workers;
    for (int32_t t = 0; t < kThreads; ++t) {
        workers.emplace_back([&gate]() {
            gate.ReadyAndWait();
            AdxDumpRecord::Instance().UpdateDumpInitNum(true);
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    EXPECT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), startNum + kThreads);

    for (int32_t i = 0; i < kThreads; ++i) {
        AdxDumpRecord::Instance().UpdateDumpInitNum(false);
    }
    EXPECT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), startNum);
}

TEST_F(AdumpConcurrencyUtest, Test_AdxDataDumpServer_ConcurrentInitUnInit)
{
    MOCKER(&AdxDumpRecord::HasStartedServer).stubs().will(returnValue(true));
    MOCKER(&AdxDumpRecord::CanShutdownServer).stubs().will(returnValue(false));
    DumpManager::Instance().StopDataDumpServer();
    ASSERT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), 0);

    constexpr int32_t kPrecharge = 50;
    constexpr int32_t kThreads = 4;
    for (int32_t i = 0; i < kPrecharge; ++i) {
        AdxDumpRecord::Instance().UpdateDumpInitNum(true);
    }

    StartGate gate(kThreads);
    std::vector<std::thread> workers;
    for (int32_t t = 0; t < kThreads; ++t) {
        workers.emplace_back([&gate]() {
            gate.ReadyAndWait();
            (void)AdxDataDumpServerInit();
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    EXPECT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), kPrecharge + kThreads);

    for (int32_t i = 0; i < kThreads; ++i) {
        (void)AdxDataDumpServerUnInit();
    }
    EXPECT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), kPrecharge);
    DumpManager::Instance().StopDataDumpServer();
    EXPECT_EQ(AdxDumpRecord::Instance().GetDumpInitNum(), 0);
}

TEST_F(AdumpConcurrencyUtest, Test_DumpConfigInfo_ConcurrentUpdate_SnapshotIntegrity)
{
    MOCKER(&AdxDumpRecord::HasStartedServer).stubs().will(returnValue(true));
    MOCKER(&AdxDumpRecord::CanShutdownServer).stubs().will(returnValue(false));
    DumpManager::Instance().StopDataDumpServer();

    const std::string dumpSwitchOnConfig(kDumpSwitchOnConfig);
    const std::string statsDumpConfig = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ASSERT_FALSE(statsDumpConfig.empty());
    ASSERT_NE(dumpSwitchOnConfig, statsDumpConfig);
    ASSERT_EQ(
        DumpManager::Instance().SetDumpConfig(dumpSwitchOnConfig.c_str(), dumpSwitchOnConfig.size()), ADUMP_SUCCESS);

    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(2003, ConcurrencyProbeCallback, ConcurrencyProbeCallback),
        ADUMP_SUCCESS);

    const std::string dumpPath = "./llt_conc_dump_args";
    system("rm -rf ./llt_conc_dump_args");
    {
        const std::lock_guard<std::mutex> lk(g_probeMtx);
        g_probeSamples.clear();
    }

    int32_t cfgWriterRet = ADUMP_FAILED;
    StartGate gate(2);
    std::thread cfgWriter([&]() {
        gate.ReadyAndWait();
        cfgWriterRet = DumpManager::Instance().SetDumpConfig(statsDumpConfig.c_str(), statsDumpConfig.size());
    });
    std::thread argsCaller([&]() {
        gate.ReadyAndWait();
        (void)DumpManager::Instance().StartDumpArgs(dumpPath);
    });
    cfgWriter.join();
    argsCaller.join();
    EXPECT_EQ(cfgWriterRet, ADUMP_SUCCESS);
    (void)DumpManager::Instance().StopDumpArgs();
    (void)DumpManager::Instance().UnSetDumpConfig();
    DumpManager::Instance().StopDataDumpServer();

    int32_t badSamples = 0;
    int32_t totalSamples = 0;
    {
        const std::lock_guard<std::mutex> lk(g_probeMtx);
        totalSamples = static_cast<int32_t>(g_probeSamples.size());
        for (const auto& sample : g_probeSamples) {
            if (sample != dumpSwitchOnConfig && sample != statsDumpConfig) {
                ++badSamples;
            }
        }
        g_probeSamples.clear();
    }
    EXPECT_GT(totalSamples, 0);
    EXPECT_EQ(badSamples, 0);

    DumpManager::Instance().opInfoRecordPath_.clear();
    system("rm -rf ./llt_conc_dump_args");
}

TEST_F(AdumpConcurrencyUtest, Test_AdxDumpProcess_ConcurrentRegisterUnregisterGet)
{
    using Callback = int32_t (*)(const DumpChunk*, int32_t);
    std::atomic<int32_t> badReads{0};

    StartGate gate(2);
    std::thread writerThread([&]() {
        gate.ReadyAndWait();
        AdxDumpProcess::Instance().MessageCallbackRegister(ConcurrencyMessageCallback);
        AdxDumpProcess::Instance().MessageCallbackUnRegister();
    });
    std::thread readerThread([&]() {
        gate.ReadyAndWait();
        std::function<int32_t(const DumpChunk*, int32_t)> callback = AdxDumpProcess::Instance().GetCallbackFun();
        if (!callback) {
            return; // 读者可能先于注册拿到锁，此时为空是合法结果
        }
        // 非空则必须是注册的那个回调本体，且调用成功
        if (callback.target<Callback>() == nullptr || *callback.target<Callback>() != ConcurrencyMessageCallback ||
            callback(nullptr, 0) != 0) {
            ++badReads;
        }
    });
    writerThread.join();
    readerThread.join();
    EXPECT_EQ(badReads.load(), 0);

    // 契约冒烟（确定性校验，避免上面非空分支被跳过时用例退化为空断言）
    EXPECT_FALSE(AdxDumpProcess::Instance().IsRegistered());
    AdxDumpProcess::Instance().MessageCallbackRegister(ConcurrencyMessageCallback);
    EXPECT_TRUE(AdxDumpProcess::Instance().IsRegistered());
    std::function<int32_t(const DumpChunk*, int32_t)> callback = AdxDumpProcess::Instance().GetCallbackFun();
    ASSERT_TRUE(callback);
    EXPECT_EQ(callback(nullptr, 0), 0);
    AdxDumpProcess::Instance().MessageCallbackUnRegister();
    EXPECT_FALSE(AdxDumpProcess::Instance().IsRegistered());
    EXPECT_FALSE(static_cast<bool>(AdxDumpProcess::Instance().GetCallbackFun()));
}

TEST_F(AdumpConcurrencyUtest, Test_RegisterCallback_ConcurrentWithStartStopDumpArgs)
{
    MOCKER(&AdxDumpRecord::HasStartedServer).stubs().will(returnValue(true));
    MOCKER(&AdxDumpRecord::CanShutdownServer).stubs().will(returnValue(false));
    DumpManager::Instance().StopDataDumpServer();

    const std::string dumpSwitchOnConfig(kDumpSwitchOnConfig);
    ASSERT_EQ(
        DumpManager::Instance().SetDumpConfig(dumpSwitchOnConfig.c_str(), dumpSwitchOnConfig.size()), ADUMP_SUCCESS);
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(2003, ConcurrencyProbeCallback, ConcurrencyProbeCallback),
        ADUMP_SUCCESS);

    const std::string dumpPath = "./llt_conc_reg_cb";
    system("rm -rf ./llt_conc_reg_cb");
    {
        const std::lock_guard<std::mutex> lk(g_probeMtx);
        g_probeSamples.clear();
    }

    int32_t regRet = ADUMP_FAILED;
    StartGate gate(2);
    std::thread regThread([&]() {
        gate.ReadyAndWait();
        regRet = DumpManager::Instance().RegisterCallback(
            kProbeModuleBase, ConcurrencyProbeCallback, ConcurrencyProbeCallback);
    });
    std::thread argsThread([&]() {
        gate.ReadyAndWait();
        (void)DumpManager::Instance().StartDumpArgs(dumpPath);
    });
    regThread.join();
    argsThread.join();
    EXPECT_EQ(regRet, ADUMP_SUCCESS);
    (void)DumpManager::Instance().StopDumpArgs();
    (void)DumpManager::Instance().UnSetDumpConfig();
    DumpManager::Instance().StopDataDumpServer();

    int32_t badSamples = 0;
    int32_t totalSamples = 0;
    {
        const std::lock_guard<std::mutex> lk(g_probeMtx);
        totalSamples = static_cast<int32_t>(g_probeSamples.size());
        for (const auto& sample : g_probeSamples) {
            if (sample != dumpSwitchOnConfig) {
                ++badSamples;
            }
        }
        g_probeSamples.clear();
    }

    EXPECT_GT(totalSamples, 0);
    EXPECT_EQ(badSamples, 0);

    DumpManager::Instance().opInfoRecordPath_.clear();
    system("rm -rf ./llt_conc_reg_cb");
}
