/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <dlfcn.h>
#include <map>
#include <errno.h>
#include <iostream>
#include <stdexcept>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "errno/error_code.h"
#include "ai_drv_dev_api.h"
#include "ai_drv_prof_api.h"
#include "ai_drv_dsmi_api.h"
#include "msprof_drv_api.h"
#include "config_manager.h"
#include "validation/param_validation.h"
#include "utils.h"
#include "platform/platform.h"
#include "../../stub/hdc-log-stub.h"

using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::driver;
using namespace Analysis::Dvvp::Common::Config;
using namespace analysis::dvvp::common::validation;
using namespace analysis::dvvp::common::utils;
using namespace Analysis::Dvvp::Common::Platform;
#define CHANNEL_STR(s) #s

///////////////////////////////////////////////////////////////////
class DRIVER_AI_DRV_API_TEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { Platform::instance()->Uninit(); }
};

namespace {
constexpr uint32_t ACC_PROFILE_DEFAULT_CORE_MASK = 0xFFFFU;
constexpr uint32_t ACC_PROFILE_FIXED_CORE_MASK = 0xFFFFFU;
bool g_smmuDfxConfigFreed = false;

void SmmuDfxProfFreeStub(VOID_PTR& ptr)
{
    free(ptr);
    ptr = nullptr;
    g_smmuDfxConfigFreed = true;
}

int ProfDrvStartNtsTaskStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    EXPECT_EQ(0U, deviceId);
    EXPECT_EQ(static_cast<unsigned int>(analysis::dvvp::driver::PROF_CHANNEL_NTS_TASK), channelId);
    EXPECT_NE(nullptr, startPara);
    EXPECT_EQ(PROF_TS_TYPE, startPara->channel_type);
    EXPECT_EQ(0U, startPara->sample_period);
    EXPECT_EQ(PROFILE_REAL_TIME, startPara->real_time);
    EXPECT_EQ(nullptr, startPara->user_data);
    EXPECT_EQ(0U, startPara->user_data_size);
    return PROF_OK;
}

void CheckNtsPmuStartPara(
    unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara, uint16_t event0, uint16_t event1)
{
    EXPECT_EQ(0U, deviceId);
    EXPECT_EQ(static_cast<unsigned int>(analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU), channelId);
    EXPECT_NE(nullptr, startPara);
    EXPECT_EQ(PROF_TS_TYPE, startPara->channel_type);
    EXPECT_EQ(0U, startPara->sample_period);
    EXPECT_EQ(PROFILE_REAL_TIME, startPara->real_time);
    EXPECT_NE(nullptr, startPara->user_data);
    EXPECT_EQ(sizeof(analysis::dvvp::driver::NTSPMUConfig), startPara->user_data_size);

    const auto* config = static_cast<const analysis::dvvp::driver::NTSPMUConfig*>(startPara->user_data);
    EXPECT_EQ(2U, config->eventNum);
    EXPECT_EQ(event0, config->event[0]);
    EXPECT_EQ(event1, config->event[1]);
}

int ProfDrvStartNtsPmuStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    CheckNtsPmuStartPara(deviceId, channelId, startPara, 0x301U, 0x312U);
    return PROF_OK;
}

int ProfDrvStartNtsPmuDecimalStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    CheckNtsPmuStartPara(deviceId, channelId, startPara, 301U, 312U);
    return PROF_OK;
}

void CheckAccProfileCoreMask(struct prof_start_para* startPara, uint32_t expectedCoreMask)
{
    EXPECT_NE(nullptr, startPara);
    EXPECT_NE(nullptr, startPara->user_data);
    const auto* config = static_cast<const StarsAccProfileConfigT*>(startPara->user_data);
    EXPECT_EQ(expectedCoreMask, config->aiEventCfg[FFTS_PROF_MODE_AIC].coreMask);
    EXPECT_EQ(expectedCoreMask, config->aiEventCfg[FFTS_PROF_MODE_AIV].coreMask);
}

int ProfDrvStartAccProfileCoreMaskStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    EXPECT_EQ(0U, deviceId);
    EXPECT_EQ(static_cast<unsigned int>(PROF_CHANNEL_FFTS_PROFILE_TASK), channelId);
    static uint32_t callCount = 0;
    const uint32_t expectedCoreMask = (callCount++ == 0) ? ACC_PROFILE_DEFAULT_CORE_MASK : ACC_PROFILE_FIXED_CORE_MASK;
    CheckAccProfileCoreMask(startPara, expectedCoreMask);
    return PROF_OK;
}

} // namespace

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceStatusTest)
{
    GlobalMockObject::verify();

    drvStatus_t deviceStatus = DRV_STATUS_COMMUNICATION_LOST;

    MOCKER(drvDeviceStatus)
        .stubs()
        .with(any(), outBoundP(&deviceStatus))
        .will(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(true, analysis::dvvp::driver::DrvGetDeviceStatus(0));
    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetDeviceStatus(0));
    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetDeviceStatus(0));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDevNum)
{
    GlobalMockObject::verify();

    uint32_t num_dev = 0;

    MOCKER(drvGetDevNum)
        .stubs()
        .with(outBoundP(&num_dev))
        .will(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDevNum());
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDevNum());
    EXPECT_EQ((int)num_dev, analysis::dvvp::driver::DrvGetDevNum());
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDevIds)
{
    GlobalMockObject::verify();

    std::vector<int> dev_ids;

    uint32_t num_dev = 0;

    MOCKER(drvGetDevIDs)
        .stubs()
        .with(outBoundP(&num_dev))
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDevIds(0, dev_ids));
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDevIds(1, dev_ids));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDevIds(1, dev_ids));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvPeripheralStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_NIC;
    int prof_sample_period = 10;
    std::string prof_data_file_path = "/path/to/data";

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));
    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.configP = nullptr;
    peripheralCfg.configSize = 0;
    peripheralCfg.profChannel = prof_channel;
    peripheralCfg.profDeviceId = prof_device_id;
    peripheralCfg.profSamplePeriod = prof_sample_period;
    peripheralCfg.profDataFilePath = prof_data_file_path;

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvPeripheralStart(peripheralCfg));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvPeripheralStart(peripheralCfg));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvTscpuStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_TS_CPU;
    peripheralCfg.profSamplePeriod = 10;
    peripheralCfg.profDataFilePath = "/path/to/data";

    std::vector<std::string> prof_events;
    prof_events.push_back("0x11");

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvTscpuStart(peripheralCfg, prof_events));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvTscpuStart(peripheralCfg, prof_events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvAicoreStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_AI_CORE;
    peripheralCfg.profSamplePeriod = 10;
    peripheralCfg.profDataFilePath = "/path/to/data";

    std::vector<std::string> prof_events;
    std::vector<int> prof_cores;
    prof_events.resize(PMU_EVENT_MAX_NUM + 1);
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvAicoreStart(peripheralCfg, prof_cores, prof_events));
    prof_events.clear();

    prof_events.push_back("0x11");
    prof_cores.push_back(0);

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvAicoreStart(peripheralCfg, prof_cores, prof_events));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvAicoreStart(peripheralCfg, prof_cores, prof_events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvAicoreTaskBasedStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_AI_CORE;
    std::vector<std::string> prof_events;
    std::vector<int> prof_cores;
    std::string prof_data_file_path = "/path/to/data";
    prof_events.resize(PMU_EVENT_MAX_NUM + 1);
    EXPECT_EQ(
        PROFILING_FAILED, analysis::dvvp::driver::DrvAicoreTaskBasedStart(prof_device_id, prof_channel, prof_events));
    prof_events.clear();

    prof_events.push_back("0x11");

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(
        PROFILING_FAILED, analysis::dvvp::driver::DrvAicoreTaskBasedStart(prof_device_id, prof_channel, prof_events));

    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvAicoreTaskBasedStart(prof_device_id, prof_channel, prof_events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvAicpuStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_AICPU;
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvAicpuStart(prof_device_id, prof_channel));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvAicpuStart(prof_device_id, prof_channel));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvFftsProfileStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK;
    std::vector<int> prof_cores;
    std::vector<std::string> prof_events;
    std::vector<int> prof_aivCores;
    std::vector<std::string> prof_aivEvents;
    std::string prof_data_file_path = "/path/to/data";

    prof_cores.push_back(0);
    prof_events.push_back("0x8");
    prof_events.push_back("0xa");
    prof_events.push_back("0x9");
    prof_events.push_back("0xb");
    prof_events.push_back("0xc");
    prof_events.push_back("0xd");
    prof_events.push_back("0x54");
    prof_events.push_back("0x55");
    prof_aivCores.push_back(0);
    prof_aivEvents.push_back("0x8");
    prof_aivEvents.push_back("0xa");
    prof_aivEvents.push_back("0x9");
    prof_aivEvents.push_back("0xb");
    prof_aivEvents.push_back("0xc");
    prof_aivEvents.push_back("0xd");
    prof_aivEvents.push_back("0x54");
    prof_aivEvents.push_back("0x55");
    analysis::dvvp::driver::DrvPeripheralProfileCfg drvPeripheralProfileCfg;
    drvPeripheralProfileCfg.profDeviceId = 0;
    drvPeripheralProfileCfg.profChannel = prof_channel;
    drvPeripheralProfileCfg.profSamplePeriod = 10;
    drvPeripheralProfileCfg.profSamplePeriodHi = 10;
    drvPeripheralProfileCfg.cfgMode = 1;
    drvPeripheralProfileCfg.aicMode = 1;
    drvPeripheralProfileCfg.aivMode = 1;

    StarsAccProfileConfigT* configP =
        static_cast<StarsAccProfileConfigT*>(Utils::ProfMalloc(sizeof(StarsAccProfileConfigT)));
    EXPECT_NE(configP, nullptr);
    if (configP == nullptr) {
        return;
    }
    configP->aicScale = 1;
    drvPeripheralProfileCfg.configP = configP;

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(
        PROFILING_FAILED, analysis::dvvp::driver::DrvFftsProfileStart(
                              drvPeripheralProfileCfg, prof_cores, prof_events, prof_aivCores, prof_aivEvents));

    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvFftsProfileStart(
                               drvPeripheralProfileCfg, prof_cores, prof_events, prof_aivCores, prof_aivEvents));
    void* configVoid = static_cast<void*>(configP);
    Utils::ProfFree(configVoid);
    EXPECT_EQ(configVoid, nullptr);
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvAccProfileStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK;
    std::vector<int> prof_cores;
    std::vector<std::string> prof_events;
    std::vector<int> prof_aivCores;
    std::vector<std::string> prof_aivEvents;
    std::string prof_data_file_path = "/path/to/data";

    prof_cores.push_back(0);
    prof_events.push_back("0x8,0xa,0x9,0xb,0xc,0xd,0x54,0x55,0x06,0x07");
    prof_aivCores.push_back(0);
    prof_aivEvents.push_back("0x8,0xa,0x9,0xb,0xc,0xd,0x54,0x55,0x06,0x07");
    analysis::dvvp::driver::DrvPeripheralProfileCfg drvPeripheralProfileCfg;
    drvPeripheralProfileCfg.profDeviceId = 0;
    drvPeripheralProfileCfg.profChannel = prof_channel;
    drvPeripheralProfileCfg.profSamplePeriod = 10;
    drvPeripheralProfileCfg.profSamplePeriodHi = 10;
    drvPeripheralProfileCfg.cfgMode = 1;
    drvPeripheralProfileCfg.aicMode = 1;
    drvPeripheralProfileCfg.aivMode = 1;
    StarsAccProfileConfigT* configP =
        static_cast<StarsAccProfileConfigT*>(Utils::ProfMalloc(sizeof(StarsAccProfileConfigT)));
    configP->aicScale = 1;
    drvPeripheralProfileCfg.configP = configP;
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(
        PROFILING_FAILED, analysis::dvvp::driver::DrvAccProfileStart(
                              drvPeripheralProfileCfg, prof_cores, prof_events, prof_aivCores, prof_aivEvents));

    StarsAccProfileConfigT* configP2 =
        static_cast<StarsAccProfileConfigT*>(Utils::ProfMalloc(sizeof(StarsAccProfileConfigT)));
    configP2->aicScale = 1;
    drvPeripheralProfileCfg.configP = configP2;
    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvAccProfileStart(
                               drvPeripheralProfileCfg, prof_cores, prof_events, prof_aivCores, prof_aivEvents));
    void* configVoid = static_cast<void*>(configP);
    Utils::ProfFree(configVoid);
    EXPECT_EQ(configVoid, nullptr);
    void* configVoid2 = static_cast<void*>(configP2);
    Utils::ProfFree(configVoid2);
    EXPECT_EQ(configVoid2, nullptr);
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvAccProfileStartCoreMask)
{
    GlobalMockObject::verify();

    constexpr int32_t accProfileCoreNum = 16;
    std::vector<int32_t> profCores;
    std::vector<std::string> profEvents = {"0x8"};
    for (int32_t coreId = 0; coreId < accProfileCoreNum; coreId++) {
        profCores.push_back(coreId);
    }

    StarsAccProfileConfigT configP;
    configP.aicScale = 1;
    DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = PROF_CHANNEL_FFTS_PROFILE_TASK;
    peripheralCfg.profSamplePeriod = 10;
    peripheralCfg.profSamplePeriodHi = 10;
    peripheralCfg.cfgMode = 1;
    peripheralCfg.aicMode = 1;
    peripheralCfg.aivMode = 1;
    peripheralCfg.configP = &configP;

    MOCKER(prof_drv_start).stubs().will(invoke(ProfDrvStartAccProfileCoreMaskStub));
    EXPECT_EQ(PROFILING_SUCCESS, DrvAccProfileStart(peripheralCfg, profCores, profEvents, profCores, profEvents));

    peripheralCfg.fixedCoreMask = ACC_PROFILE_FIXED_CORE_MASK;
    EXPECT_EQ(PROFILING_SUCCESS, DrvAccProfileStart(peripheralCfg, profCores, profEvents, profCores, profEvents));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvTsFwStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_TS_FW;
    peripheralCfg.profSamplePeriod = 10;
    peripheralCfg.profDataFilePath = "/path/to/data";

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvTsFwStart(peripheralCfg, nullptr));

    auto profileParams = std::make_shared<analysis::dvvp::message::ProfileParams>();

    profileParams->ts_timeline = "on";
    profileParams->ts_task_track = "on";
    profileParams->ts_cpu_usage = "on";
    profileParams->ai_core_status = "on";
    profileParams->ai_vector_status = "on";
    profileParams->taskTsfw = "on";
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvTsFwStart(peripheralCfg, profileParams));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvTsFwStart(peripheralCfg, profileParams));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStarsSocLogStart)
{
    GlobalMockObject::verify();

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_STARS_SOC_LOG;
    peripheralCfg.profSamplePeriod = 10;
    peripheralCfg.profDataFilePath = "/path/to/data";

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, nullptr));

    auto profileParams = std::make_shared<analysis::dvvp::message::ProfileParams>();

    profileParams->stars_acsq_task = "on";
    profileParams->taskBlock = "on";
    profileParams->sysLp = "on";
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));
}

int ProfDrvStartStarsSocLogDieStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    EXPECT_NE(nullptr, startPara);
    EXPECT_NE(nullptr, startPara->user_data);
    const auto* config = static_cast<const analysis::dvvp::driver::StarsSocLogConfigT*>(startPara->user_data);
    if (channelId == static_cast<unsigned int>(analysis::dvvp::driver::PROF_CHANNEL_STARS_SOC_LOG)) {
        // P die: task-block maps to ffts_block.
        EXPECT_EQ(static_cast<unsigned int>(TS_PROFILE_COMMAND_TYPE_PROFILING_ENABLE), config->ffts_block);
        EXPECT_EQ(0U, config->dvpp_vpc_block);
    } else if (channelId == static_cast<unsigned int>(analysis::dvvp::driver::PROF_CHANNEL_HWTS_LOG)) {
        // F die: task-block maps to dvpp_vpc_block.
        EXPECT_EQ(static_cast<unsigned int>(TS_PROFILE_COMMAND_TYPE_PROFILING_ENABLE), config->dvpp_vpc_block);
        EXPECT_EQ(0U, config->ffts_block);
    }
    return PROF_OK;
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStarsSocLogStartTaskBlockMapsByDie)
{
    GlobalMockObject::verify();

    auto profileParams = std::make_shared<analysis::dvvp::message::ProfileParams>();
    profileParams->taskBlock = "on";

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_STARS_SOC_LOG;
    peripheralCfg.profSamplePeriod = 10;
    MOCKER(prof_drv_start).stubs().will(invoke(ProfDrvStartStarsSocLogDieStub));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));

    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_HWTS_LOG;
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));
}

int ProfDrvStartStarsSocLogTaskBlockOffStub(
    unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    EXPECT_NE(nullptr, startPara);
    EXPECT_NE(nullptr, startPara->user_data);
    const auto* config = static_cast<const analysis::dvvp::driver::StarsSocLogConfigT*>(startPara->user_data);
    EXPECT_EQ(0U, config->ffts_block);
    EXPECT_EQ(0U, config->dvpp_vpc_block);
    return PROF_OK;
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStarsSocLogStartTaskBlockOffSetsNoBlockField)
{
    GlobalMockObject::verify();

    auto profileParams = std::make_shared<analysis::dvvp::message::ProfileParams>();
    profileParams->taskBlock = "off";

    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    peripheralCfg.profDeviceId = 0;
    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_STARS_SOC_LOG;
    peripheralCfg.profSamplePeriod = 10;
    MOCKER(prof_drv_start).stubs().will(invoke(ProfDrvStartStarsSocLogTaskBlockOffStub));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));

    peripheralCfg.profChannel = analysis::dvvp::driver::PROF_CHANNEL_HWTS_LOG;
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStarsSocLogStart(peripheralCfg, profileParams));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_HBM;
    struct prof_start_para data;
    MOCKER(prof_drv_start).stubs().will(returnValue(-10)).then(returnValue(-11)).then(returnValue(PROF_OK));

    EXPECT_EQ(-10, analysis::dvvp::driver::DrvStart(prof_device_id, prof_channel, &data));
    EXPECT_EQ(-11, analysis::dvvp::driver::DrvStart(prof_device_id, prof_channel, &data));
    EXPECT_EQ(PROF_OK, analysis::dvvp::driver::DrvStart(prof_device_id, prof_channel, &data));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartTaskPmuReturns918LogsDedicatedError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER_CPP(&Platform::CheckIfPlatformExist, bool(Platform::*)(void) const).stubs().will(returnValue(true));
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));
    MOCKER(prof_drv_start).stubs().will(returnValue(0x918));
    EXPECT_EQ(0x918, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    const std::string logMsg = GetLastDlogRecordMsg();
    EXPECT_NE(std::string::npos, logMsg.find("device[0]"));
    EXPECT_NE(std::string::npos, logMsg.find("channel[53]"));
    EXPECT_NE(std::string::npos, logMsg.find("ret=0x918"));
    EXPECT_NE(std::string::npos, logMsg.find("Exit all processes before starting task-based PMU collection"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartTaskPmuReturns917LogsMutuallyExclusiveError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER_CPP(&Platform::CheckIfPlatformExist, bool(Platform::*)(void) const).stubs().will(returnValue(true));
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));
    MOCKER(prof_drv_start).stubs().will(returnValue(0x917));
    EXPECT_EQ(0x917, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    const std::string logMsg = GetLastDlogRecordMsg();
    EXPECT_NE(std::string::npos, logMsg.find("device[0]"));
    EXPECT_NE(std::string::npos, logMsg.find("channel[53]"));
    EXPECT_NE(std::string::npos, logMsg.find("ret=0x917"));
    EXPECT_NE(std::string::npos, logMsg.find("sample-based and task-based profiling are mutually exclusive"));
    EXPECT_NE(std::string::npos, logMsg.find("Exit all processes before restarting profiling"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartSamplePmuReturns917LogsMutuallyExclusiveError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER_CPP(&Platform::CheckIfPlatformExist, bool(Platform::*)(void) const).stubs().will(returnValue(true));
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));
    MOCKER(prof_drv_start).stubs().will(returnValue(0x917));
    EXPECT_EQ(0x917, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_SAMPLE, &data));
    const std::string logMsg = GetLastDlogRecordMsg();
    EXPECT_NE(std::string::npos, logMsg.find("device[0]"));
    EXPECT_NE(std::string::npos, logMsg.find("channel[54]"));
    EXPECT_NE(std::string::npos, logMsg.find("ret=0x917"));
    EXPECT_NE(std::string::npos, logMsg.find("sample-based and task-based profiling are mutually exclusive"));
    EXPECT_NE(std::string::npos, logMsg.find("Exit all processes before restarting profiling"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartUninitializedPlatform918DoesNotLogDedicatedError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    Platform::instance()->Uninit();
    MOCKER(prof_drv_start).stubs().will(returnValue(0x918));
    EXPECT_EQ(0x918, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("task-based PMU collection"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartUninitializedPlatform917DoesNotLogMutuallyExclusiveError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    Platform::instance()->Uninit();
    MOCKER(prof_drv_start).stubs().will(returnValue(0x917));
    EXPECT_EQ(0x917, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("mutually exclusive"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartOtherPlatform917DoesNotLogMutuallyExclusiveError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(false));
    MOCKER(prof_drv_start).stubs().will(returnValue(0x917));
    EXPECT_EQ(0x917, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("mutually exclusive"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartOtherChannel917DoesNotLogMutuallyExclusiveError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER(prof_drv_start).stubs().will(returnValue(0x917));
    EXPECT_EQ(0x917, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_HBM, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("mutually exclusive"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartTaskPmuSuccessDoesNotLogDedicatedError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_OK));
    EXPECT_EQ(PROF_OK, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("task-based PMU collection"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartTaskPmuOtherErrorCodeOnlyKeepsExistingBehavior)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    const int32_t existingCodes[] = {-10, -11, 115};

    for (const int32_t code : existingCodes) {
        ResetLastDlogRecordMsg();
        GlobalMockObject::reset();
        MOCKER(prof_drv_start).stubs().will(returnValue(code));
        EXPECT_EQ(code, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
        EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("task-based PMU collection"));
    }
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartOtherPlatform918DoesNotLogDedicatedError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(false));
    MOCKER(prof_drv_start).stubs().will(returnValue(0x918));
    EXPECT_EQ(0x918, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_TASK, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("task-based PMU collection"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStartOtherChannel918DoesNotLogDedicatedError)
{
    GlobalMockObject::verify();
    struct prof_start_para data = {};
    ResetLastDlogRecordMsg();

    MOCKER(prof_drv_start).stubs().will(returnValue(0x918));
    EXPECT_EQ(0x918, DrvStart(0U, analysis::dvvp::driver::PROF_CHANNEL_FFTS_PROFILE_SAMPLE, &data));
    EXPECT_EQ(std::string::npos, std::string(GetLastDlogRecordMsg()).find("task-based PMU collection"));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvStop)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_HBM;

    MOCKER(prof_stop).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvStop(prof_device_id, prof_channel));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvStop(prof_device_id, prof_channel));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvChannelRead)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_HBM;
    unsigned char out_buf[4096];
    uint32_t buf_size = 4096;

    MOCKER(prof_channel_read)
        .stubs()
        .will(returnValue(PROF_ERROR))
        .then(returnValue(64))
        .then(returnValue(PROF_STOPPED_ALREADY));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvChannelRead(prof_device_id, prof_channel, nullptr, 0));

    EXPECT_EQ(
        PROFILING_FAILED, analysis::dvvp::driver::DrvChannelRead(prof_device_id, prof_channel, out_buf, buf_size));

    EXPECT_EQ(64, analysis::dvvp::driver::DrvChannelRead(prof_device_id, prof_channel, out_buf, buf_size));
    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvChannelRead(prof_device_id, prof_channel, out_buf, buf_size));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvChannelPoll)
{
    GlobalMockObject::verify();

    struct prof_poll_info out_buf[2];

    MOCKER(prof_channel_poll).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvChannelPoll(nullptr, 0, 1));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvChannelPoll(out_buf, 2, 1));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvChannelPoll(out_buf, 2, 1));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvProfFlush)
{
    GlobalMockObject::verify();

    uint32_t bufSize = 0;
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvProfFlush(0U, 0U, bufSize));
}
//////////////////////////////////////////////////////////////////////////

TEST_F(DRIVER_AI_DRV_API_TEST, DrvHwtsLogStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_HWTS_LOG;
    int prof_sample_period = 10;
    std::string prof_data_file_path = "/path/to/data";

    GlobalMockObject::verify();

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvHwtsLogStart(prof_device_id, prof_channel));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvHwtsLogStart(prof_device_id, prof_channel));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvFmkDataStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_FMK;
    int prof_sample_period = 10;
    int real_time = 0;
    std::string prof_data_file_path = "/path/to/data";
    std::vector<std::string> prof_events;

    prof_events.push_back("0x5b");

    GlobalMockObject::verify();

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvFmkDataStart(prof_device_id, prof_channel));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvFmkDataStart(prof_device_id, prof_channel));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvL2CacheTaskStart)
{
    GlobalMockObject::verify();

    int prof_device_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL prof_channel = analysis::dvvp::driver::PROF_CHANNEL_L2_CACHE;

    std::string prof_data_file_path = "/path/to/data";
    std::vector<std::string> prof_events;

    prof_events.push_back("0x5b");

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvL2CacheTaskStart(prof_device_id, prof_channel, prof_events));

    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvL2CacheTaskStart(prof_device_id, prof_channel, prof_events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvNtsTaskStartUsesEmptyPayload)
{
    GlobalMockObject::verify();

    MOCKER(prof_drv_start).expects(once()).will(invoke(ProfDrvStartNtsTaskStub));

    EXPECT_EQ(
        PROFILING_SUCCESS, analysis::dvvp::driver::DrvNtsTaskStart(0, analysis::dvvp::driver::PROF_CHANNEL_NTS_TASK));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvNtsPmuStartUsesNtsPayload)
{
    GlobalMockObject::verify();

    std::vector<std::string> events = {"0x301", "0x312"};
    MOCKER(prof_drv_start).expects(once()).will(invoke(ProfDrvStartNtsPmuStub));

    EXPECT_EQ(
        PROFILING_SUCCESS,
        analysis::dvvp::driver::DrvNtsPmuStart(0, analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU, events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvNtsPmuStartAcceptsDecimalEventsWithoutPrefix)
{
    GlobalMockObject::verify();

    std::vector<std::string> events = {"301", "312"};
    MOCKER(prof_drv_start).expects(once()).will(invoke(ProfDrvStartNtsPmuDecimalStub));

    EXPECT_EQ(
        PROFILING_SUCCESS,
        analysis::dvvp::driver::DrvNtsPmuStart(0, analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU, events));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvNtsPmuStartRejectsInvalidEvents)
{
    GlobalMockObject::verify();

    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_OK));

    std::vector<std::string> invalidEvents = {"xyz"};
    EXPECT_EQ(
        PROFILING_FAILED,
        analysis::dvvp::driver::DrvNtsPmuStart(0, analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU, invalidEvents));

    invalidEvents = {"0x10000"};
    EXPECT_EQ(
        PROFILING_FAILED,
        analysis::dvvp::driver::DrvNtsPmuStart(0, analysis::dvvp::driver::PROF_CHANNEL_NTS_PMU, invalidEvents));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDevIdsStr)
{
    GlobalMockObject::verify();

    uint32_t num_dev = 0;
    MOCKER(drvGetDevNum).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvGetDevIDs).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ("", analysis::dvvp::driver::DrvGetDevIdsStr());

    EXPECT_EQ("", analysis::dvvp::driver::DrvGetDevIdsStr());
    EXPECT_EQ("", analysis::dvvp::driver::DrvGetDevIdsStr());
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetPlatformInfo)
{
    GlobalMockObject::verify();
    uint32_t platformInfo = 0;
    MOCKER(drvGetPlatformInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NONE))
        .then(returnValue(MSPROF_HELPER_HOST))
        .then(returnValue(DRV_ERROR_INNER_ERR));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetPlatformInfo(platformInfo));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetPlatformInfo(platformInfo));
    // ret==MSPROF_HELPER_HOST(通用服务器/Helper场景)时驱动未写入platformInfo，
    // DrvGetPlatformInfo 需显式回填为 HOST，避免遗留调用方旧值。
    EXPECT_EQ(analysis::dvvp::driver::PLATFORM_INFO_HOST_FALLBACK, platformInfo);
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetPlatformInfo(platformInfo));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvCheckIfHelperHost)
{
    GlobalMockObject::verify();
    MOCKER(drvGetDevNum).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(MSPROF_HELPER_HOST));

    EXPECT_EQ(false, analysis::dvvp::driver::DrvCheckIfHelperHost());
    EXPECT_EQ(true, analysis::dvvp::driver::DrvCheckIfHelperHost());
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAivNum)
{
    GlobalMockObject::verify();
    uint32_t deviceId = 0;
    int64_t aivNum = 0;
    ConfigManager::instance()->configMap_["type"] = std::to_string(static_cast<uint64_t>(PlatformType::CHIP_V4_1_0));
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_NO_DEVICE));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAivNum(deviceId, aivNum));
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAivNum(deviceId, aivNum));
    ConfigManager::instance()->configMap_["type"] = std::to_string(static_cast<uint64_t>(PlatformType::DC_TYPE));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAivNum(deviceId, aivNum));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetEnvType)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t envType = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetEnvType(deviceId, envType));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetEnvType(deviceId, envType));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetEnvType(deviceId, envType));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetCtrlCpuId)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t ctrlCpuId = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetCtrlCpuId(deviceId, ctrlCpuId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuId(deviceId, ctrlCpuId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuId(deviceId, ctrlCpuId));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetCtrlCpuCoreNum)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t ctrlCpuCoreNum = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetCtrlCpuCoreNum(deviceId, ctrlCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuCoreNum(deviceId, ctrlCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuCoreNum(deviceId, ctrlCpuCoreNum));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetCtrlCpuEndianLittle)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t ctrlCpuEndianLittle = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetCtrlCpuEndianLittle(deviceId, ctrlCpuEndianLittle));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuEndianLittle(deviceId, ctrlCpuEndianLittle));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetCtrlCpuEndianLittle(deviceId, ctrlCpuEndianLittle));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAiCpuCoreNum)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t aiCpuCoreNum = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAiCpuCoreNum(deviceId, aiCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuCoreNum(deviceId, aiCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuCoreNum(deviceId, aiCpuCoreNum));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAiCpuCoreId)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t aiCpuCoreId = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAiCpuCoreId(deviceId, aiCpuCoreId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuCoreId(deviceId, aiCpuCoreId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuCoreId(deviceId, aiCpuCoreId));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAiCpuOccupyBitmap)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t aiCpuOccupyBitmap = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAiCpuOccupyBitmap(deviceId, aiCpuOccupyBitmap));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuOccupyBitmap(deviceId, aiCpuOccupyBitmap));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCpuOccupyBitmap(deviceId, aiCpuOccupyBitmap));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetTsCpuCoreNum)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t tsCpuCoreNum = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetTsCpuCoreNum(deviceId, tsCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetTsCpuCoreNum(deviceId, tsCpuCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetTsCpuCoreNum(deviceId, tsCpuCoreNum));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAiCoreId)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t aiCoreId = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAiCoreId(deviceId, aiCoreId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCoreId(deviceId, aiCoreId));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCoreId(deviceId, aiCoreId));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetAiCoreNum)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    int64_t aiCoreNum = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetAiCoreNum(deviceId, aiCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCoreNum(deviceId, aiCoreNum));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetAiCoreNum(deviceId, aiCoreNum));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceTime)
{
    GlobalMockObject::verify();

    uint32_t deviceId = 0;
    uint64_t startMono = 0;
    uint64_t cntvct = 0;

    MOCKER(halGetDeviceInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDeviceTime(deviceId, startMono, cntvct));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceTime(deviceId, startMono, cntvct));
    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDeviceTime(deviceId, startMono, cntvct));
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceTime(deviceId, startMono, cntvct));
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceMonotonicSuccess)
{
    GlobalMockObject::verify();
    uint64_t startMono = 0;
    int64_t outMono = 123456789;
    MOCKER(halGetDeviceInfo).stubs().with(any(), any(), any(), outBoundP(&outMono)).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceMonotonic(0, startMono));
    EXPECT_EQ(static_cast<uint64_t>(outMono), startMono);
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceMonotonicNotSupportIsNotFatal)
{
    GlobalMockObject::verify();
    uint64_t startMono = 0;
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    // Not supported is logged but must not fail the caller.
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceMonotonic(0, startMono));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceMonotonicFailure)
{
    GlobalMockObject::verify();
    uint64_t startMono = 0;
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDeviceMonotonic(0, startMono));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceCntvctSuccess)
{
    GlobalMockObject::verify();
    uint64_t cntvct = 0;
    int64_t outCntvct = 987654321;
    MOCKER(halGetDeviceInfo).stubs().with(any(), any(), any(), outBoundP(&outCntvct)).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceCntvct(0, cntvct));
    EXPECT_EQ(static_cast<uint64_t>(outCntvct), cntvct);
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceCntvctNotSupportIsNotFatal)
{
    GlobalMockObject::verify();
    uint64_t cntvct = 0;
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceCntvct(0, cntvct));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceCntvctFailure)
{
    GlobalMockObject::verify();
    uint64_t cntvct = 0;
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDeviceCntvct(0, cntvct));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceTimeShouldNotFetchCntvctWhenMonotonicFails)
{
    GlobalMockObject::verify();
    uint64_t startMono = 0;
    uint64_t cntvct = 0;
    // Only one driver call is expected: monotonic fails, cntvct must not be queried.
    MOCKER(halGetDeviceInfo).expects(exactly(1)).will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(PROFILING_FAILED, analysis::dvvp::driver::DrvGetDeviceTime(0, startMono, cntvct));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceCntvctKeepsSuccessLogByDefault)
{
    GlobalMockObject::verify();
    uint64_t cntvct = 0;
    int64_t outCntvct = 666;
    MOCKER(halGetDeviceInfo).stubs().with(any(), any(), any(), outBoundP(&outCntvct)).will(returnValue(DRV_ERROR_NONE));

    ResetLastDlogRecordMsg();
    EXPECT_EQ(PROFILING_SUCCESS, analysis::dvvp::driver::DrvGetDeviceCntvct(0, cntvct));
    EXPECT_NE(std::string::npos, std::string(GetLastDlogRecordMsg()).find("Succeeded to DrvGetDeviceTime cntvct"));
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetHostFreq)
{
    GlobalMockObject::verify();
    int64_t outFreq = 1000;
    std::string freq;
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(any(), any(), any(), outBoundP(&outFreq))
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetHostFreq(freq));
    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetHostFreq(freq));
    EXPECT_EQ(true, analysis::dvvp::driver::DrvGetHostFreq(freq));
    EXPECT_FLOAT_EQ(1.0, std::stof(freq)); // 返回1000Khz在处理完成之后返回1Mhz
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetHostFreqFloatKeepDefaultOnFailure)
{
    GlobalMockObject::verify();
    int64_t outFreq = 1000;
    float freq = 1000.0F;
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(any(), any(), any(), outBoundP(&outFreq))
        .will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetHostFreq(freq));
    EXPECT_FLOAT_EQ(1000.0F, freq);
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetHostFreqFloatSuccess)
{
    GlobalMockObject::verify();
    int64_t outFreq = 2000;
    float freq = 0.0F;
    MOCKER(halGetDeviceInfo).stubs().with(any(), any(), any(), outBoundP(&outFreq)).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(true, analysis::dvvp::driver::DrvGetHostFreq(freq));
    EXPECT_FLOAT_EQ(2.0F, freq);
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvGetDeviceFreq)
{
    GlobalMockObject::verify();
    int64_t outFreq = 1000;
    std::string freq;
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(any(), any(), any(), outBoundP(&outFreq, sizeof(int64_t)))
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetDeviceFreq(0, freq));
    EXPECT_EQ(false, analysis::dvvp::driver::DrvGetDeviceFreq(0, freq));
    EXPECT_EQ(true, analysis::dvvp::driver::DrvGetDeviceFreq(0, freq));
    EXPECT_FLOAT_EQ(1.0, std::stof(freq)); // 返回1000Khz在处理完成之后返回1Mhz
}

// 通用服务器场景：libascend_hal.so dlopen 失败，所有驱动接口降级返回，不崩溃。
// 覆盖 MsprofDrvApi 的 EnsureInit dlopen 失败 INFO 分支、LoadDrvApi 句柄为空分支、
// 以及 11 个包装方法的空指针降级分支和 IsDrvLibLoaded。
TEST_F(DRIVER_AI_DRV_API_TEST, MsprofDrvApiGeneralServerNoLib)
{
    GlobalMockObject::verify();
    MOCKER(OsalDlopen).stubs().will(returnValue(static_cast<void*>(nullptr)));
    MOCKER(OsalDlerror).stubs().will(returnValue(static_cast<char*>(nullptr)));

    analysis::dvvp::driver::MsprofDrvApi api;
    EXPECT_EQ(false, api.IsDrvLibLoaded());

    uint32_t num = 0;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.drvGetDevNum(&num));
    uint32_t ids[4] = {0};
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.drvGetDevIDs(ids, 4));
    uint32_t info = 0;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.drvGetPlatformInfo(&info));
    drvStatus_t st = DRV_STATUS_INITING;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.drvDeviceStatus(0, &st));
    int64_t val = 0;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halGetDeviceInfo(0, 0, 0, &val));

    channel_list_t chs;
    (void)memset_s(&chs, sizeof(chs), 0, sizeof(chs));
    EXPECT_EQ(PROF_ERROR, api.ProfDrvGetChannels(0, &chs));
    struct prof_start_para para;
    (void)memset_s(&para, sizeof(para), 0, sizeof(para));
    EXPECT_EQ(PROF_ERROR, api.ProfDrvStart(0, 0, &para));
    EXPECT_EQ(PROF_ERROR, api.ProfStop(0, 0));
    char buf[16] = {0};
    EXPECT_EQ(PROF_ERROR, api.ProfChannelRead(0, 0, buf, sizeof(buf)));
    struct prof_poll_info poll;
    (void)memset_s(&poll, sizeof(poll), 0, sizeof(poll));
    EXPECT_EQ(PROF_ERROR, api.ProfChannelPoll(&poll, 1, 0));
    unsigned int len = 0;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halProfDataFlush(0, 0, &len));

    // drv event 线程路径涉及的 5 个接口（原 prof_drv_event.cpp 直连弱符号，改造遗漏导致空指针
    // coredump），改为经 MsprofDrvApi dlopen 适配层调用；无驱动库时统一降级 DRV_ERROR_NOT_SUPPORT。
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halEschedAttachDevice(0));
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halEschedDettachDevice(0));
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halEschedSubscribeEvent(0, 0, 0, 0ULL));
    struct halQueryDevpidInfo pidInfo;
    (void)memset_s(&pidInfo, sizeof(pidInfo), 0, sizeof(pidInfo));
    pid_t devPid = 0;
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halQueryDevpid(pidInfo, &devPid));
    struct event_info evt;
    (void)memset_s(&evt, sizeof(evt), 0, sizeof(evt));
    EXPECT_EQ(DRV_ERROR_NOT_SUPPORT, api.halEschedWaitEvent(0, 0, 0, 0, &evt));
}

// NPU 场景：libascend_hal.so 加载成功，符号解析命中，包装方法调用到底层实现。
// 覆盖 EnsureInit dlopen 成功分支、LoadApi 全部 dlsym、IsDrvLibLoaded true、
// 各包装方法直通分支，以及析构时 OsalDlclose 分支。
TEST_F(DRIVER_AI_DRV_API_TEST, MsprofDrvApiLibLoadedPath)
{
    GlobalMockObject::verify();

    {
        analysis::dvvp::driver::MsprofDrvApi api;
        EXPECT_EQ(true, api.IsDrvLibLoaded()); // 桩 mmDlopen 对 libascend_hal.so 返回非空句柄

        uint32_t num = 0;
        EXPECT_EQ(DRV_ERROR_NONE, api.drvGetDevNum(&num)); // 桩 drvGetDevNum 置 *num=1 返回 0
        EXPECT_EQ(1U, num);

        // 覆盖 prof channel 包装方法直通分支（桩已注册对应符号）
        channel_list_t chs;
        (void)memset_s(&chs, sizeof(chs), 0, sizeof(chs));
        (void)api.ProfDrvGetChannels(0, &chs);
    } // api 析构，句柄非空 -> OsalDlclose 分支
}

// 覆盖 ai_drv_dsmi_api.cpp：DrvGeAicFrq / DrvGeAivFrq 经 MsprofDrvApi::halGetDeviceInfo 取频率。
TEST_F(DRIVER_AI_DRV_API_TEST, DrvDsmiFrequency)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(PlatformType::CLOUD_TYPE));
    int64_t outFreq = 1500;
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(any(), any(), any(), outBoundP(&outFreq, sizeof(int64_t)))
        .will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ("1500", Analysis::Dvvp::Driver::DrvGeAicFrq(0));
    EXPECT_EQ("1500", Analysis::Dvvp::Driver::DrvGeAivFrq(0));

    // deviceId < 0 走默认频率分支
    (void)Analysis::Dvvp::Driver::DrvGeAicFrq(-1);
    (void)Analysis::Dvvp::Driver::DrvGeAivFrq(-1);
    int64_t f = 0;
    EXPECT_EQ(PROFILING_FAILED, Analysis::Dvvp::Driver::DrvGetAicoreInfo(-1, f));

    const int64_t expectedFreq = 1500;
    EXPECT_EQ(PROFILING_SUCCESS, Analysis::Dvvp::Driver::DrvGetAicoreInfo(0, f));
    EXPECT_EQ(expectedFreq, f);
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvCopySocPmuSmmuDFXParamHandlesAllocFailureAndOverflow)
{
    GlobalMockObject::verify();
    g_smmuDfxConfigFreed = false;
    MOCKER_CPP(&Platform::GetSmmuDFXOffset).stubs().will(returnValue(0x0E78U));
    MOCKER_CPP(&Platform::GetSmmuDFXRegMask).stubs().will(returnValue(0x3FFFFFFFU));

    std::vector<uint8_t> config(sizeof(SocPmuTlvCfg), 0);
    size_t configPos = sizeof(SocPmuTlvCfg);
    const std::vector<uint8_t> originalConfig = config;

    MOCKER(Utils::ProfMalloc).stubs().will(returnValue(static_cast<void*>(nullptr)));
    DrvCopySocPmuSmmuDFXParam(config.data(), config.size(), configPos);
    EXPECT_EQ(sizeof(SocPmuTlvCfg), configPos);
    EXPECT_EQ(originalConfig, config);
    GlobalMockObject::verify();

    const size_t cfgSize = sizeof(SocPmuSmmuDFXConfig) + sizeof(smmuDFXEventConfig);
    std::vector<uint8_t> smallConfig(sizeof(SocPmuTlvCfg) + cfgSize - 1, 0xA5);
    configPos = sizeof(SocPmuTlvCfg);
    const std::vector<uint8_t> originalSmallConfig = smallConfig;
    void* dfxConfig = malloc(cfgSize);
    ASSERT_NE(nullptr, dfxConfig);
    (void)memset_s(dfxConfig, cfgSize, 0, cfgSize);
    MOCKER(Utils::ProfMalloc).stubs().will(returnValue(dfxConfig));
    MOCKER(Utils::ProfFree).stubs().will(invoke(SmmuDfxProfFreeStub));
    DrvCopySocPmuSmmuDFXParam(smallConfig.data(), smallConfig.size(), configPos);
    EXPECT_TRUE(g_smmuDfxConfigFreed);
    EXPECT_EQ(sizeof(SocPmuTlvCfg), configPos);
    EXPECT_EQ(originalSmallConfig, smallConfig);
    GlobalMockObject::verify();
}

TEST_F(DRIVER_AI_DRV_API_TEST, DrvSocPmuTaskStartWithSmmuDFX)
{
    GlobalMockObject::verify();
    constexpr uint32_t SUPPORT_SMMU_DFX_API_VERSION =
        static_cast<uint32_t>(Analysis::Dvvp::Common::Platform::SMMU_DFX_API_VERSION);

    // Part A: driver supports SMMU DFX — exercises the full pack/copy path.
    MOCKER_CPP(&Platform::DrvGetApiVersion).stubs().will(returnValue(SUPPORT_SMMU_DFX_API_VERSION));
    MOCKER_CPP(&Platform::GetSmmuDFXOffset).stubs().will(returnValue(0x0E78U));
    MOCKER_CPP(&Platform::GetSmmuDFXRegMask).stubs().will(returnValue(0x3FFFFFFFU));
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_ERROR)).then(returnValue(PROF_OK));

    std::string events = "SMMU_DFX:";
    EXPECT_EQ(PROFILING_FAILED, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));
    EXPECT_EQ(PROFILING_SUCCESS, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));

    // Mixed events: HA + SMMU_DFX + SMMU — all three TLV segments packed.
    events = "HA:0x00,0x81;SMMU_DFX:;SMMU:0x2,0x8a";
    EXPECT_EQ(PROFILING_SUCCESS, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));
    GlobalMockObject::verify();

    // Part B: old driver does not support SMMU DFX — segment silently dropped.
    MOCKER_CPP(&Platform::DrvGetApiVersion).stubs().will(returnValue(SUPPORT_SMMU_DFX_API_VERSION - 1));
    MOCKER(prof_drv_start).stubs().will(returnValue(PROF_OK));

    events = "SMMU_DFX:";
    EXPECT_EQ(PROFILING_SUCCESS, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));
    GlobalMockObject::verify();
}

namespace {
void CheckSocPmuHaLimits(const struct prof_start_para* startPara)
{
    EXPECT_EQ(2U * sizeof(SocPmuTlvCfg) + sizeof(SocPmuConfig), startPara->user_data_size);

    const auto* tlv =
        reinterpret_cast<const SocPmuTlvCfg*>(static_cast<const uint8_t*>(startPara->user_data) + sizeof(SocPmuTlvCfg));
    EXPECT_EQ(static_cast<uint16_t>(SocPmuTlvType::SOC_PMU_HA_CFG), tlv->eventType);
    EXPECT_EQ(sizeof(SocPmuConfig), tlv->eventLen);

    const auto* config = reinterpret_cast<const SocPmuConfig*>(tlv + 1);
    EXPECT_EQ(PMU_EVENT_MAX_NUM, config->eventNum);
    for (uint32_t i = 0; i < PMU_EVENT_MAX_NUM; ++i) {
        EXPECT_EQ(static_cast<uint16_t>(i + 1), config->event[i]);
    }
}

void CheckSocPmuNocLimits(const struct prof_start_para* startPara)
{
    EXPECT_EQ(2U * sizeof(SocPmuTlvCfg) + sizeof(SocPmuNocConfig), startPara->user_data_size);

    const auto* tlv =
        reinterpret_cast<const SocPmuTlvCfg*>(static_cast<const uint8_t*>(startPara->user_data) + sizeof(SocPmuTlvCfg));
    EXPECT_EQ(static_cast<uint16_t>(SocPmuTlvType::SOC_PMU_NOC_CFG), tlv->eventType);
    EXPECT_EQ(sizeof(SocPmuNocConfig), tlv->eventLen);

    const auto* config = reinterpret_cast<const SocPmuNocConfig*>(tlv + 1);
    EXPECT_EQ(PMU_EVENT_NOC_MAX_NUM, config->nocNum);
    for (uint32_t i = 0; i < PMU_EVENT_NOC_MAX_NUM; ++i) {
        EXPECT_EQ(static_cast<uint16_t>(i + 1), config->nocEvent[i]);
    }
}

int ProfDrvStartSocPmuLimitsStub(unsigned int deviceId, unsigned int channelId, struct prof_start_para* startPara)
{
    EXPECT_EQ(0U, deviceId);
    EXPECT_EQ(static_cast<unsigned int>(PROF_CHANNEL_SOC_PMU), channelId);
    EXPECT_NE(nullptr, startPara);
    EXPECT_EQ(PROF_TS_TYPE, startPara->channel_type);
    if (startPara->user_data_size == 2U * sizeof(SocPmuTlvCfg) + sizeof(SocPmuConfig)) {
        CheckSocPmuHaLimits(startPara);
    } else {
        CheckSocPmuNocLimits(startPara);
    }
    return PROF_OK;
}
} // namespace

TEST_F(DRIVER_AI_DRV_API_TEST, DrvSocPmuTaskStartLimitsFixedEventArrays)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Platform::DrvGetApiVersion)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(Analysis::Dvvp::Common::Platform::SMMU_DFX_API_VERSION)));

    // HA/SMMU and NOC configs use fixed arrays. Inputs longer than the arrays are truncated to
    // PMU_EVENT_MAX_NUM and PMU_EVENT_NOC_MAX_NUM respectively instead of overwriting the stack.
    std::string events = "HA:0x1,0x2,0x3,0x4,0x5,0x6,0x7,0x8,0x9,0xa";
    MOCKER(prof_drv_start).stubs().will(invoke(ProfDrvStartSocPmuLimitsStub));
    EXPECT_EQ(PROFILING_SUCCESS, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));

    events = "NOC:0x1,0x2,0x3,0x4,0x5,0x6";
    EXPECT_EQ(PROFILING_SUCCESS, DrvSocPmuTaskStart(0, PROF_CHANNEL_SOC_PMU, events));
    GlobalMockObject::verify();
}
