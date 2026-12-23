/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <iostream>
#include <fstream>
#include <algorithm>
#include <climits>
#include <cstring>
#include <thread>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "device_simulator_manager.h"
#include "errno/error_code.h"
#include "msprof_start.h"
#include "../stub/cli_stub.h"
#include "data_manager.h"
#include "platform/platform.h"
#include "job_device_rpc.h"
#include "job_device_soc.h"
#include "utils.h"
#include "hdc_api.h"
#include "dev_mgr_api.h"
#include "devprof_drv_aicpu.h"
#include "data_check.h"

using namespace analysis::dvvp::common::error;
using namespace Analysis::Dvvp::Common::Platform;
using namespace Cann::Dvvp::Test;

static const char RC_LITE_V2_RM_RF[] = "rm -rf ./cliRcLiteV2stest_workspace";
static const char RC_LITE_V2_MKDIR[] = "mkdir ./cliRcLiteV2stest_workspace";
static const char RC_LITE_V2_OUTPUT_DIR[] = "--output=./cliRcLiteV2stest_workspace/output";

TEST(CliRcLiteV2ProfileConfigTest, ConcurrentDevicesKeepIndependentChannelConfigs)
{
    ResetProfileStartConfigForTest();
    constexpr uint32_t channel = 134U;
    const std::vector<uint8_t> config0(48U, 0x11);
    const std::vector<uint8_t> config1(48U, 0x22);

    std::thread device0([&] {
        for (uint32_t i = 0; i < 1000U; ++i) {
            RecordProfileStartConfigForTest(0U, channel, config0.data(), config0.size());
            RecordProfileStartConfigForTest(0U, 140U, config0.data(), config0.size());
            (void)GetProfileStartConfigsForTest();
        }
    });
    std::thread device1([&] {
        for (uint32_t i = 0; i < 1000U; ++i) {
            RecordProfileStartConfigForTest(1U, channel, config1.data(), config1.size());
            RecordProfileStartConfigForTest(1U, 141U, config1.data(), config1.size());
            (void)GetProfileStartConfigsForTest();
        }
    });
    device0.join();
    device1.join();

    const auto configs = GetProfileStartConfigsForTest();
    ASSERT_EQ(4U, configs.size());
    EXPECT_EQ(config0, configs.at({0U, channel}));
    EXPECT_EQ(config1, configs.at({1U, channel}));
    EXPECT_EQ(2U, std::count_if(configs.cbegin(), configs.cend(), [](const auto& config) {
                  return config.first.first == 0U;
              }));
    EXPECT_EQ(2U, std::count_if(configs.cbegin(), configs.cend(), [](const auto& config) {
                  return config.first.first == 1U;
              }));

    ResetProfileStartConfigForTest();
    EXPECT_TRUE(GetProfileStartConfigsForTest().empty());
}

TEST(CliRcLiteV2ProfileConfigTest, SameChannelConfigIsCheckedForBothDevices)
{
    ResetProfileStartConfigForTest();
    constexpr uint32_t channel = analysis::dvvp::driver::PROF_CHANNEL_SOC_PMU;
    const std::vector<uint8_t> expectedConfig = {1U, 2U, 3U, 4U};

    std::thread device0(
        [&] { RecordProfileStartConfigForTest(0U, channel, expectedConfig.data(), expectedConfig.size()); });
    std::thread device1(
        [&] { RecordProfileStartConfigForTest(1U, channel, expectedConfig.data(), expectedConfig.size()); });
    device0.join();
    device1.join();

    const auto configs = GetProfileStartConfigsForTest();
    ASSERT_EQ(2U, configs.size());
    EXPECT_EQ(expectedConfig, configs.at({0U, channel}));
    EXPECT_EQ(expectedConfig, configs.at({1U, channel}));

    ResetProfileStartConfigForTest();
}

class CliRcLiteV2Stest : public testing::Test {
protected:
    virtual void SetUp()
    {
        DlStub();
        const ::testing::TestInfo* curTest = ::testing::UnitTest::GetInstance()->current_test_info();
        DataMgr().Init("david", curTest->name());
        optind = 1;
        system(RC_LITE_V2_MKDIR);
        system("touch ./cli");
        EXPECT_EQ(2, SimulatorMgr().CreateDeviceSimulator(2, StPlatformType::RC_LITE_V2_TYPE));
        SimulatorMgr().SetSocSide(SocType::HOST);
    }
    virtual void TearDown()
    {
        GlobalMockObject::verify();
        DevprofDrvAicpu::instance()->isRegister_ = false; // 重置aicpu注册状态，使单进程内能多次注册
        EXPECT_EQ(2, SimulatorMgr().DelDeviceSimulator(2, StPlatformType::RC_LITE_V2_TYPE));
        system(RC_LITE_V2_RM_RF);
        system("rm -rf ./cli");
        DataMgr().UnInit();
        MsprofMgr().UnInit();
    }
    void SetPerfEnv()
    {
        MOCKER(mmWaitPid).stubs().will(returnValue(1));
        std::string perfDataDirStub = "./perf";
        MockPerfDir(perfDataDirStub);
    }
    void DlStub()
    {
        MOCKER(dlopen).stubs().will(invoke(mmDlopen));
        MOCKER(dlsym).stubs().will(invoke(mmDlsym));
        MOCKER(OsalDlopen).stubs().will(invoke(mmDlopen));
        MOCKER(OsalDlsym).stubs().will(invoke(mmDlsym));
        MOCKER(dlclose).stubs().will(invoke(mmDlclose));
        MOCKER(dlerror).stubs().will(invoke(mmDlerror));
    }
};

TEST_F(CliRcLiteV2Stest, CliTaskTime)
{
    // TaskTime
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--task-time=on"};
    std::vector<std::string> dataList = {
        "ffts_profile.data", "stars_soc.data", "ts_track.data", "stars_soc_profile.data"};
    std::vector<std::string> blackDataList = {};
    MsprofMgr().SetDeviceCheckList(dataList, blackDataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
}

TEST_F(CliRcLiteV2Stest, CliTaskBlockOn)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--task-block=on"};
    std::vector<std::string> dataList = {"ffts_profile.data", "stars_soc.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    ASSERT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_BLOCK));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_BLOCK_ON));

    const auto configs = GetProfileStartConfigsForTest();
    const auto aicConfigIt = configs.find({0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK});
    ASSERT_NE(configs.cend(), aicConfigIt);
    ASSERT_EQ(sizeof(analysis::dvvp::driver::StarsAccProfileConfigT), aicConfigIt->second.size());
    analysis::dvvp::driver::StarsAccProfileConfigT aicConfig = {};
    std::memcpy(&aicConfig, aicConfigIt->second.data(), sizeof(aicConfig));
    constexpr uint32_t expectedType = (1U << analysis::dvvp::driver::FFTS_PROF_TYPE_TASK_BASE) |
                                      (1U << analysis::dvvp::driver::FFTS_PROF_TYPE_BLOCK) |
                                      (1U << analysis::dvvp::driver::FFTS_PROF_TYPE_SUBTASK);
    EXPECT_EQ(expectedType, aicConfig.aiEventCfg[analysis::dvvp::driver::FFTS_PROF_MODE_AIC].type);
    EXPECT_EQ(expectedType, aicConfig.aiEventCfg[analysis::dvvp::driver::FFTS_PROF_MODE_AIV].type);

    // CLI --task-block=on keeps block shrink off. This asserts the actual current
    // mapping and does not treat generic block data as proof of first/last block semantics.
    const auto socConfigIt = configs.find({0U, analysis::dvvp::driver::PROF_CHANNEL_STARS_SOC_LOG});
    ASSERT_NE(configs.cend(), socConfigIt);
    ASSERT_EQ(sizeof(analysis::dvvp::driver::StarsSocLogConfigT), socConfigIt->second.size());
    analysis::dvvp::driver::StarsSocLogConfigT socConfig = {};
    std::memcpy(&socConfig, socConfigIt->second.data(), sizeof(socConfig));
    EXPECT_EQ(analysis::dvvp::driver::TS_PROFILE_COMMAND_TYPE_PROFILING_ENABLE, socConfig.ffts_block);
    EXPECT_EQ(0U, socConfig.blockShinkFlag);
}

TEST_F(CliRcLiteV2Stest, CliL2CacheTask)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--aic-metrics=L2Cache"};
    std::vector<std::string> dataList = {"ffts_profile.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
}

// RC Lite V2 declares SOC PMU and inherits HA/SMMU collection through --npu-events.
// The driver receives the HA and SMMU event lists, channel 134 returns samples and
// Runtime writes them to socpmu.data.
TEST_F(CliRcLiteV2Stest, CliNpuEventsCollectHaAndSmmu)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--npu-events=HA:0x1,0x2;SMMU:0x8a,0x8b"};
    const std::vector<std::string> dataList = {"socpmu.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    ASSERT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_SOC_PMU));
    const auto configs = GetProfileStartConfigsForTest();
    const auto configIt = configs.find({0U, analysis::dvvp::driver::PROF_CHANNEL_SOC_PMU});
    ASSERT_NE(configs.cend(), configIt);
    ASSERT_EQ(
        3U * sizeof(analysis::dvvp::driver::SocPmuTlvCfg) + 2U * sizeof(analysis::dvvp::driver::SocPmuConfig),
        configIt->second.size());
    size_t offset = sizeof(analysis::dvvp::driver::SocPmuTlvCfg);
    const analysis::dvvp::driver::SocPmuTlvType expectedTypes[] = {
        analysis::dvvp::driver::SocPmuTlvType::SOC_PMU_HA_CFG, analysis::dvvp::driver::SocPmuTlvType::SOC_PMU_SMMU_CFG};
    for (const auto expectedType : expectedTypes) {
        analysis::dvvp::driver::SocPmuTlvCfg tlv = {};
        analysis::dvvp::driver::SocPmuConfig config = {};
        std::memcpy(&tlv, configIt->second.data() + offset, sizeof(tlv));
        offset += sizeof(tlv);
        std::memcpy(&config, configIt->second.data() + offset, sizeof(config));
        offset += sizeof(config);
        EXPECT_EQ(static_cast<uint16_t>(expectedType), tlv.eventType);
        EXPECT_EQ(sizeof(config), tlv.eventLen);
        EXPECT_EQ(2U, config.eventNum);
        const uint16_t expectedEvents[2] = {
            static_cast<uint16_t>(expectedType == analysis::dvvp::driver::SocPmuTlvType::SOC_PMU_HA_CFG ? 0x1U : 0x8aU),
            static_cast<uint16_t>(expectedType == analysis::dvvp::driver::SocPmuTlvType::SOC_PMU_HA_CFG ? 0x2U : 0x8bU),
        };
        EXPECT_EQ(0, std::memcmp(expectedEvents, config.event, sizeof(expectedEvents)));
    }
}

TEST_F(CliRcLiteV2Stest, CliInstrProfilingCollectAiCorePerfMonitor)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--instr-profiling=on", "--instr-profiling-freq=1000"};
    const std::vector<std::string> dataList = {
        "instr.biu_perf_group0_aic", "instr.biu_perf_group1_aic", "instr.biu_perf_group2_aic"};
    const std::vector<std::string> blackDataList = {
        "instr.biu_perf_group3_aic", "instr.biu_perf_group4_aic", "instr.biu_perf_group5_aic"};
    MsprofMgr().SetDeviceCheckList(dataList, blackDataList);
    ASSERT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_INSTR_PROFILING));
    const auto configs = GetProfileStartConfigsForTest();
    const std::vector<BiuPerfChannelInfo> expectedChannels = {
        {0, 0, 0, 11}, {0, 1, 0, 12},  {0, 2, 0, 13},  {1, 0, 9, 14},  {1, 1, 9, 15},
        {1, 2, 9, 16}, {2, 0, 17, 17}, {2, 1, 17, 18}, {2, 2, 17, 19},
    };
    for (const auto& expectedChannel : expectedChannels) {
        const auto configIt = configs.find({0U, expectedChannel.channelId});
        ASSERT_NE(configs.cend(), configIt);
        ASSERT_EQ(sizeof(analysis::dvvp::driver::BiuProfileConfigT), configIt->second.size());
        analysis::dvvp::driver::BiuProfileConfigT config = {};
        std::memcpy(&config, configIt->second.data(), sizeof(config));
        EXPECT_EQ(Analysis::Dvvp::JobWrapper::BIU_PERF_MONITOR_MODE, config.biuPcSamplingMode);
        EXPECT_EQ(analysis::dvvp::common::config::DEFAULT_BIU_PERF_CYCLE, config.period);
        EXPECT_EQ(expectedChannel.groupNo, config.groupNo);
        EXPECT_EQ(expectedChannel.groupType, config.groupType);
    }
}

// Runtime master does not register --nts-metrics in its CLI option table, so the request
// is rejected during argument parsing. This case covers that parse-stage regression only.
// Rejection by the platform-capability check is covered by
// PLATFORM_UTEST.NtsMetricsParamValidationRejectsRcLiteV2 and the ACL NTS tests.
TEST_F(CliRcLiteV2Stest, CliNtsMetricsNotSupported)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--nts-metrics=PipeUtilization"};
    EXPECT_EQ(PROFILING_FAILED, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
    EXPECT_FALSE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_NTS));
    const auto configs = GetProfileStartConfigsForTest();
    EXPECT_EQ(0U, configs.count({0U, analysis::dvvp::driver::PROF_CHANNEL_NTS_TASK}));
    EXPECT_EQ(0U, configs.count({0U, analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU}));
    EXPECT_TRUE(Platform::instance()->GetNtsEvents("PipeUtilization").empty());
}

TEST_F(CliRcLiteV2Stest, CliNtsCustomMetricsNotSupported)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--nts-metrics=Custom:0x301,0x312"};
    EXPECT_EQ(PROFILING_FAILED, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
    EXPECT_FALSE(Platform::instance()->CheckIfSupport(PLATFORM_TASK_NTS));
}

// RC Lite V2 inherits the LLC collection flow: --sys-hardware-mem opens
// ProfLlcJob on channel 8 and writes data/llc.data.
TEST_F(CliRcLiteV2Stest, CliSysHardwareMemLlcBandwidth)
{
    std::cout << "[RCLLC] Start --sys-hardware-mem flow: CLI -> ProfLlcJob -> channel 8 -> llc.data" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--sys-hardware-mem=on"};
    const std::vector<std::string> dataList = {"llc.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartBySysMode(static_cast<int32_t>(argv.size()), argv.data()));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_SYS_DEVICE_LLC));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_SYS_DEVICE_QOS));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_SYS_DEVICE_LOW_POWER));
    std::cout << "[RCLLC] Finish: DataCheck passed and platform supports LLC/QoS/low-power" << std::endl;
}

// --sys-hardware-mem also opens accelerator bandwidth collection. Runtime asks
// HAL for the driver stream list, keeps the first eight streams limited by the
// RC Lite V2 monitor number, then sends them through StarsSocQosProfileConfigT.
TEST_F(CliRcLiteV2Stest, CliAcceleratorBandwidthFirstEightStreams)
{
    std::cout << "[RCQoS] Start --sys-hardware-mem flow: HAL stream query -> min(8, 10) -> channel 52 -> "
              << "stars_soc_profile.data" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--sys-hardware-mem=on"};
    const std::vector<std::string> dataList = {"stars_soc_profile.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartBySysMode(static_cast<int32_t>(argv.size()), argv.data()));
    EXPECT_EQ(10U, MsprofMgr().GetQosStreamCountForTest());
    const std::map<uint32_t, std::vector<uint8_t>>& queriedMpamIdsByDevice =
        MsprofMgr().GetQosQueriedMpamIdsByDeviceForTest();
    ASSERT_EQ(1U, queriedMpamIdsByDevice.size());
    for (const auto& iter : queriedMpamIdsByDevice) {
        const std::vector<uint8_t> expectedMpamIds = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
        EXPECT_EQ(expectedMpamIds, iter.second) << "device " << iter.first;
    }
    std::cout << "[RCQoS] Finish: DataCheck passed, HAL returns 10 streams and Runtime keeps first 8" << std::endl;
}

// Low-power profiling is enabled by default and reuses channel 52. The explicit
// 100Hz setting is converted by Runtime to a 10000us period before delivery.
TEST_F(CliRcLiteV2Stest, CliLowPowerProfiling)
{
    std::cout << "[RCLowPower] Start --sys-lp flow: 100Hz -> 10000us -> channel 52 -> "
              << "stars_soc_profile.data" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--sys-lp=on", "--sys-lp-freq=100"};
    const std::vector<std::string> dataList = {"stars_soc_profile.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartBySysMode(static_cast<int32_t>(argv.size()), argv.data()));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_SYS_DEVICE_LOW_POWER));
    EXPECT_TRUE(MsprofMgr().GetLowPowerEnabledForTest());
    EXPECT_EQ(10000, MsprofMgr().GetLowPowerPeriodUsForTest());
    std::cout << "[RCLowPower] Finish: DataCheck passed and period is 10000us" << std::endl;
}

TEST_F(CliRcLiteV2Stest, CliLowPowerFreqOverFlow)
{
    std::cout << "[RCLowPowerOverflow] Start validation flow: 101Hz is rejected by current range [1,100]" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--sys-lp=on", "--sys-lp-freq=101"};
    EXPECT_EQ(PROFILING_FAILED, MsprofMgr().MsprofStartBySysMode(static_cast<int32_t>(argv.size()), argv.data()));
    std::cout << "[RCLowPowerOverflow] Finish: validation failed as expected" << std::endl;
}

// F Die task data reuses channel 45, but is registered by ProfHwtsLogFDieJob
// and written to stars_f_soc.data instead of the normal HWTS file.
TEST_F(CliRcLiteV2Stest, CliFDieTaskTime)
{
    std::cout << "[RCFDieTaskTime] Start --task-time flow: ProfHwtsLogFDieJob -> channel 45 -> "
              << "stars_f_soc.data" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--task-time=on"};
    const std::vector<std::string> dataList = {"stars_f_soc.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(static_cast<int32_t>(argv.size()), argv.data()));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_STARS_F_DIE));
    std::cout << "[RCFDieTaskTime] Finish: DataCheck passed and F-Die feature is enabled" << std::endl;
}

// task-block maps to dvpp_vpc_block in DrvStarsSocLogStart for channel 45 and
// must collect the first/last block data of IO-STARS scheduled DVPP tasks.
TEST_F(CliRcLiteV2Stest, CliFDieTaskBlock)
{
    std::cout << "[RCFDieTaskBlock] Start --task-block flow: ProfHwtsLogFDieJob -> channel 45 -> "
              << "stars_f_soc.data" << std::endl;
    std::vector<const char*> argv = {RC_LITE_V2_OUTPUT_DIR, "--task-block=on"};
    const std::vector<std::string> dataList = {"stars_f_soc.data"};
    MsprofMgr().SetDeviceCheckList(dataList);
    EXPECT_EQ(PROFILING_SUCCESS, MsprofMgr().MsprofStartByAppMode(static_cast<int32_t>(argv.size()), argv.data()));
    EXPECT_TRUE(Platform::instance()->CheckIfSupport(PLATFORM_STARS_F_DIE));
    std::cout << "[RCFDieTaskBlock] Finish: DataCheck passed and F-Die feature is enabled" << std::endl;
}

TEST_F(CliRcLiteV2Stest, CliAivNotSupport)
{
    const char* argv[] = {RC_LITE_V2_OUTPUT_DIR, "--aiv=on"};
    EXPECT_EQ(PROFILING_FAILED, MsprofMgr().MsprofStartByAppMode(sizeof(argv) / sizeof(char*), argv));
}
