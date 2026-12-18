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
#include <sys/wait.h>
#include <sys/time.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libgen.h>
#include <sys/stat.h>
#include <string>
#include <fstream>
#include <iostream>
#include <sstream>
#include "utils/utils.h"
#include "errno/error_code.h"
#include "ai_drv_dev_api.h"
#include "ai_drv_prof_api.h"
#include "config/config.h"
#include "config_manager.h"
#include "prof_timer.h"
#include "prof_channel_manager.h"
#include "platform/platform.h"
#include "prof_hardware_mem_job.h"
#include "prof_dvpp_job.h"
#include "prof_lpm_job.h"
#include "prof_inter_connection_job.h"
#include "prof_io_job.h"
#include "prof_perf_job.h"
#include "channel_job.h"
#include "uploader_mgr.h"
#include "adprof_collector_proxy.h"

using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::message;
using namespace Analysis::Dvvp::JobWrapper;

namespace {
template <typename BaseJob>
class TestCollectionJobBase : public BaseJob {
public:
    int32_t Process() override { return PROFILING_SUCCESS; }

    int32_t Uninit() override { return PROFILING_SUCCESS; }
};

class TestProfDrvJob : public TestCollectionJobBase<ProfDrvJob> {
public:
    int32_t Init(const std::shared_ptr<CollectionJobCfg> cfg) override
    {
        collectionJobCfg_ = cfg;
        return PROFILING_SUCCESS;
    }

    void InitForTest(const std::shared_ptr<CollectionJobCfg>& cfg) { collectionJobCfg_ = cfg; }

    void AddReaderForTest(
        const std::string& key, int32_t devId, analysis::dvvp::driver::AI_DRV_CHANNEL channelId,
        const std::string& filePath)
    {
        AddReader(key, devId, channelId, filePath);
    }
};

class TestChannelJob : public TestCollectionJobBase<::Dvvp::Collect::JobWrapper::ChannelJob> {
public:
    int32_t Init(const std::shared_ptr<CollectionJobCfg> cfg) override
    {
        cfg_ = cfg;
        return PROFILING_SUCCESS;
    }

    void InitForTest(const std::shared_ptr<CollectionJobCfg>& cfg) { cfg_ = cfg; }

    void AddReaderForTest(int32_t devId, int32_t channelId, const std::string& filePath)
    {
        AddReader(devId, channelId, filePath);
    }
};
} // namespace

class JOB_WRAPPER_PROF_PERIPHERAL_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->jobParams.cores = std::make_shared<std::vector<int>>(0);
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_PERIPHERAL_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::DC_TYPE));
    auto profPeripheralJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPeripheralJob>();
    EXPECT_EQ(PROFILING_FAILED, profPeripheralJob->Init(nullptr));
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profPeripheralJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hostProfiling = false;
    EXPECT_EQ(PROFILING_SUCCESS, profPeripheralJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_PERIPHERAL_JOB_TEST, Process)
{
    GlobalMockObject::verify();
    auto profPeripheralJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPeripheralJob>();
    profPeripheralJob->Init(collectionJobCfg_);

    collectionJobCfg_->comParams->params->nicProfiling = "NIaC";
    EXPECT_EQ(PROFILING_SUCCESS, profPeripheralJob->Process());
    collectionJobCfg_->comParams->params->nicProfiling = "on";
    collectionJobCfg_->comParams->params->dvpp_profiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profPeripheralJob->Process());
    EXPECT_EQ(PROFILING_SUCCESS, profPeripheralJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_PERIPHERAL_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto profPeripheralJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPeripheralJob>();
    collectionJobCfg_->comParams->params->nicProfiling = "on";
    collectionJobCfg_->comParams->params->dvpp_profiling = "on";
    profPeripheralJob->Init(collectionJobCfg_);
    // profPeripheralJob->peripheralIds_.push_back(analysis::dvvp::driver::PROF_CHANNEL_NIC);
    // profPeripheralJob->peripheralIds_.push_back(analysis::dvvp::driver::PROF_CHANNEL_DVPP);
    EXPECT_EQ(PROFILING_SUCCESS, profPeripheralJob->Uninit());
}

class JOB_WRAPPER_PROF_DDR_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->jobParams.events->push_back("0x11");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto proDdrJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDdrJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    EXPECT_EQ(PROFILING_FAILED, proDdrJob->Init(collectionJobCfg_));
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    collectionJobCfg_->comParams->params->ddr_interval = 30;
    EXPECT_EQ(PROFILING_FAILED, proDdrJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->ddr_profiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_FAILED, proDdrJob->Init(nullptr));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, proDdrJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proDdrJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDdrJob>();
    proDdrJob->Init(collectionJobCfg_);
    auto poller = std::make_shared<analysis::dvvp::transport::ChannelPoll>();
    MOCKER_CPP(&ProfChannelManager::GetChannelPoller).stubs().will(returnValue(poller));
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, SetPeripheralConfig)
{
    GlobalMockObject::verify();
    unsigned char tmp[100] = {0};
    auto proDdrJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDdrJob>();
    collectionJobCfg_->comParams->params->ddr_profiling = "on";
    proDdrJob->Init(collectionJobCfg_);
    MOCKER(analysis::dvvp::common::utils::Utils::ProfMalloc).stubs().will(returnValue((void*)tmp));
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    collectionJobCfg_->jobParams.events->push_back("master_id");
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->SetPeripheralConfig());
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->SetPeripheralConfig());
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, AddReader)
{
    GlobalMockObject::verify();

    auto proDdrJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDdrJob>();
    EXPECT_NE(nullptr, proDdrJob);
    auto poller = std::make_shared<analysis::dvvp::transport::ChannelPoll>();
    EXPECT_NE(nullptr, poller);
    int dev_id = 0;
    analysis::dvvp::driver::AI_DRV_CHANNEL channel_id = analysis::dvvp::driver::PROF_CHANNEL_AI_CORE;
    std::string file_path = "test";
    proDdrJob->Init(collectionJobCfg_);
    MOCKER_CPP(&ProfChannelManager::GetChannelPoller).stubs().will(returnValue(poller));
    proDdrJob->AddReader("jobId", dev_id, channel_id, file_path);
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, AddReaderNoPoller)
{
    GlobalMockObject::verify();

    TestProfDrvJob profDrvJob;
    const int32_t devId = 0;
    const auto channelId = analysis::dvvp::driver::PROF_CHANNEL_AI_CORE;
    const std::string filePath = "test";

    profDrvJob.InitForTest(collectionJobCfg_);
    MOCKER_CPP(&ProfChannelManager::GetChannelPoller)
        .stubs()
        .will(returnValue(std::shared_ptr<analysis::dvvp::transport::ChannelPoll>(nullptr)));
    profDrvJob.AddReaderForTest("jobId", devId, channelId, filePath);
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, ChannelJobAddReaderNoPoller)
{
    GlobalMockObject::verify();

    TestChannelJob channelJob;
    const int32_t devId = 0;
    const int32_t channelId = analysis::dvvp::driver::PROF_CHANNEL_AI_CORE;
    const std::string filePath = "test";

    channelJob.InitForTest(collectionJobCfg_);
    MOCKER_CPP(&ProfChannelManager::GetChannelPoller)
        .stubs()
        .will(returnValue(std::shared_ptr<analysis::dvvp::transport::ChannelPoll>(nullptr)));
    channelJob.AddReaderForTest(devId, channelId, filePath);
}

TEST_F(JOB_WRAPPER_PROF_DDR_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proDdrJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDdrJob>();
    auto poller = std::make_shared<analysis::dvvp::transport::ChannelPoll>();
    MOCKER_CPP(&ProfChannelManager::GetChannelPoller).stubs().will(returnValue(poller));
    proDdrJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proDdrJob->Uninit());
}

class JOB_WRAPPER_PROF_HBM_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->hbmInterval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_HBM_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profHbmJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHbmJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profHbmJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profHbmJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profHbmJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hbmProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profHbmJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profHbmJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_HBM_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proHbmJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHbmJob>();
    proHbmJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proHbmJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, proHbmJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_HBM_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proHbmJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHbmJob>();
    EXPECT_EQ(PROFILING_FAILED, proHbmJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proHbmJob->Uninit());
}

class JOB_WRAPPER_PROF_QOS_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->comParams->params->hardware_mem_sampling_interval = 20;
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_QOS_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profQosJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfQosJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    Analysis::Dvvp::Common::Platform::Platform::instance()->ascendHalAdaptor_.LoadApi();
    EXPECT_EQ(PROFILING_FAILED, profQosJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_FAILED, profQosJob->Init(nullptr));
    collectionJobCfg_->comParams->params->qosProfiling = "on";
    EXPECT_EQ(PROFILING_FAILED, profQosJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->qosEventId.push_back(0);
    EXPECT_EQ(PROFILING_SUCCESS, profQosJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profQosJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_QOS_JOB_TEST, SetPeripheralConfig)
{
    GlobalMockObject::verify();
    unsigned char tmp[100] = {0};
    auto profQosJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfQosJob>();
    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    MOCKER(analysis::dvvp::common::utils::Utils::ProfMalloc)
        .stubs()
        .will(returnValue((void*)tmp))
        .then(returnValue((void*)nullptr));

    profQosJob->Init(collectionJobCfg_);
    profQosJob->peripheralCfg_ = peripheralCfg;
    // running success
    EXPECT_EQ(PROFILING_SUCCESS, profQosJob->SetPeripheralConfig());
    // configP is nullptr
    EXPECT_EQ(PROFILING_FAILED, profQosJob->SetPeripheralConfig());
}

TEST_F(JOB_WRAPPER_PROF_QOS_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto profQosJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfQosJob>();
    profQosJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, profQosJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, profQosJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_QOS_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto profQosJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfQosJob>();
    EXPECT_EQ(PROFILING_FAILED, profQosJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, profQosJob->Uninit());
}

class JOB_WRAPPER_PROF_LPM_FREQ_CONV_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->ai_core_lpm = "on";
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_LPM_FREQ_CONV_TEST, Init)
{
    GlobalMockObject::verify();

    auto profFreqConvJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfLpmFreqConvJob>();
    // receive nullptr
    EXPECT_EQ(PROFILING_FAILED, profFreqConvJob->Init(nullptr));
    // is host profiling
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profFreqConvJob->Init(collectionJobCfg_));
    // init failed
    collectionJobCfg_->comParams->params->hostProfiling = false;
    collectionJobCfg_->comParams->params->ai_core_lpm = "off";
    EXPECT_EQ(PROFILING_FAILED, profFreqConvJob->Init(collectionJobCfg_));
    // init success
    collectionJobCfg_->comParams->params->ai_core_lpm = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profFreqConvJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_LPM_FREQ_CONV_TEST, SetPeripheralConfig)
{
    GlobalMockObject::verify();
    unsigned char tmp[100] = {0};
    auto profFreqConvJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfLpmFreqConvJob>();
    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    MOCKER(analysis::dvvp::common::utils::Utils::ProfMalloc)
        .stubs()
        .will(returnValue((void*)tmp))
        .then(returnValue((void*)nullptr));

    profFreqConvJob->Init(collectionJobCfg_);
    profFreqConvJob->peripheralCfg_ = peripheralCfg;
    // running success
    EXPECT_EQ(PROFILING_SUCCESS, profFreqConvJob->SetPeripheralConfig());
    // configP is nullptr
    EXPECT_EQ(PROFILING_FAILED, profFreqConvJob->SetPeripheralConfig());
}

class JOB_WRAPPER_PROF_MEM_APP_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->memInterval = 20;
        collectionJobCfg_->comParams->params->app = "test";
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_MEM_APP_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAppMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(nullptr));
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->memProfiling = "on";
    collectionJobCfg_->comParams->params->appMemProfiling = "";
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->appMemProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_MEM_APP_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAppMemJob>();
    collectionJobCfg_->comParams->params->memProfiling = "on";
    profMemJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_MEM_APP_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAppMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Uninit());
}

class JOB_WRAPPER_PROF_MEM_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->memInterval = 20;
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_MEM_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDevMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(nullptr));
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->memProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_MEM_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDevMemJob>();
    collectionJobCfg_->comParams->params->memProfiling = "on";
    profMemJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_MEM_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDevMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Uninit());
}

class JOB_WRAPPER_PROF_AI_STACK_MEM_JOB_UTEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->memInterval = 20;
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_AI_STACK_MEM_JOB_UTEST, Init)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAiStackMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(nullptr));
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->memProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_AI_STACK_MEM_JOB_UTEST, Process)
{
    GlobalMockObject::verify();

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAiStackMemJob>();
    collectionJobCfg_->comParams->params->memProfiling = "on";
    profMemJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
    MOCKER_CPP(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_AI_STACK_MEM_JOB_UTEST, Uninit)
{
    GlobalMockObject::verify();

    auto profMemJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAiStackMemJob>();
    EXPECT_EQ(PROFILING_FAILED, profMemJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, profMemJob->Uninit());
}

class JOB_WRAPPER_PROF_LLC_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->devIdOnHost = 64;
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_LLC_JOB_TEST, LlcJobInit)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::DC_TYPE));
    auto profLlcJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfLlcJob>();
    // fail to CHECK_JOB_EVENT_PARAM_RET
    collectionJobCfg_->jobParams.events = nullptr;
    EXPECT_EQ(PROFILING_FAILED, profLlcJob->Init(collectionJobCfg_));
    // msprof_llc_profiling is not on
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profLlcJob->Init(collectionJobCfg_));
    // pass
    collectionJobCfg_->comParams->params->msprof_llc_profiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profLlcJob->Init(collectionJobCfg_));
    // hostProfiling is open
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profLlcJob->Init(collectionJobCfg_));
    // platformType is mini scene
    collectionJobCfg_->comParams->params->hostProfiling = false;
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::MINI_TYPE));
    EXPECT_EQ(PROFILING_FAILED, profLlcJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_LLC_JOB_TEST, LlcJobIsGlobalJobLevel)
{
    GlobalMockObject::verify();
    auto profLlcJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfLlcJob>();
    EXPECT_EQ(false, profLlcJob->IsGlobalJobLevel());
}

TEST_F(JOB_WRAPPER_PROF_LLC_JOB_TEST, SetPeripheralConfig)
{
    GlobalMockObject::verify();
    unsigned char tmp[100] = {0};

    MOCKER(analysis::dvvp::common::utils::Utils::ProfMalloc).stubs().will(returnValue((void*)tmp));

    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    collectionJobCfg_->jobParams.events->push_back("read");
    collectionJobCfg_->jobParams.events->push_back("write");
    auto profLlcJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfLlcJob>();
    profLlcJob->Init(collectionJobCfg_);
    collectionJobCfg_->comParams->params->llc_interval = 50;
    analysis::dvvp::driver::DrvPeripheralProfileCfg peripheralCfg;
    profLlcJob->peripheralCfg_ = peripheralCfg;
    profLlcJob->collectionJobCfg_ = collectionJobCfg_;
    EXPECT_EQ(PROFILING_SUCCESS, profLlcJob->SetPeripheralConfig());
}

/* **************************************************************** */
class JOB_WRAPPER_PROF_HSCB_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->devId = 0;
        comParams->devIdOnHost = 0;
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

#ifndef BUILD_PROFILING_OPEN_PROJECT
TEST_F(JOB_WRAPPER_PROF_HSCB_JOB_TEST, AicpuHscbInit)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::CHIP_CLOUD_V3));
    auto profAicpuHscb = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAicpuHscbJob>();
    // fail to CHECK_JOB_EVENT_PARAM_RET
    collectionJobCfg_->jobParams.events = nullptr;
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->Init(collectionJobCfg_));
    // not in device side
    MOCKER_CPP(&Analysis::Dvvp::Common::Platform::Platform::RunSocSide)
        .stubs()
        .will(returnValue(false))
        .then(returnValue(true));
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    *(collectionJobCfg_->jobParams.events) = {
        "cpu-cycles", "HSCB_BUS_ACCESS_RD_PERCYC", "HSCB_BUS_ACCESS_WR_PERCYC", "HSCB_BUS_REQ_RD", "HSCB_BUS_REQ_WR"};
    collectionJobCfg_->comParams->params->cpu_profiling = "on";
    collectionJobCfg_->comParams->params->hostProfiling = false;
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->Init(collectionJobCfg_));
    // hscb off
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hscb = "on";
    // pass
    EXPECT_EQ(PROFILING_SUCCESS, profAicpuHscb->Init(collectionJobCfg_));
    // hostProfiling is open
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_HSCB_JOB_TEST, AicpuHscbSendData)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::CHIP_CLOUD_V3));
    auto profAicpuHscb = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAicpuHscbJob>();

    std::ofstream outfile;
    outfile.open("./hscb.data.0");
    outfile << "Writing to the file" << std::endl;
    outfile.close();
    collectionJobCfg_->comParams->params->cpu_profiling = "on";
    profAicpuHscb->collectionJobCfg_ = collectionJobCfg_;
    profAicpuHscb->collectionJobCfg_->jobParams.dataPath = "./hscb.data";
    MOCKER_CPP(
        &analysis::dvvp::transport::Uploader::UploadData, int(analysis::dvvp::transport::Uploader::*)(const void*, int))
        .stubs()
        .will(returnValue(PROFILING_SUCCESS));
    profAicpuHscb->SendData();
    std::string profHscb;
    std::vector<std::string> events;
    MOCKER(analysis::dvvp::common::utils::Utils::CreateDir)
        .stubs()
        .will(returnValue(PROFILING_FAILED))
        .then(returnValue(PROFILING_SUCCESS));
    std::string work_path = "/var/log/npu/profiling/0/hscb.data.0";
    MOCKER(analysis::dvvp::common::utils::Utils::CanonicalizePath).stubs().will(returnValue(work_path));
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->GetAicpuHscbCmd(0, events, profHscb));
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->GetAicpuHscbCmd(0, events, profHscb));
}

TEST_F(JOB_WRAPPER_PROF_HSCB_JOB_TEST, AicpuHscbSendDataWhenAdprofStarted)
{
    GlobalMockObject::verify();

    const std::string workDir = "/tmp/jw_hscb_adprof_" + std::to_string(getpid());
    ASSERT_EQ(0, mkdir(workDir.c_str(), 0700));
    const std::string hscbDataFile = workDir + "/hscb.data.0";
    const std::string hscbData = "hscb-data";
    {
        std::ofstream ofs(hscbDataFile);
        ASSERT_TRUE(ofs.is_open());
        ofs << hscbData;
    }

    std::vector<std::shared_ptr<analysis::dvvp::ProfileFileChunk>> reportedChunks;
    auto reportFunc = [&reportedChunks](std::shared_ptr<analysis::dvvp::ProfileFileChunk> chunk) -> int32_t {
        reportedChunks.push_back(chunk);
        return PROFILING_SUCCESS;
    };
    auto adprofStartedFunc = []() -> bool { return true; };
    ASSERT_EQ(PROFILING_SUCCESS, AdprofCollectorProxy::instance()->BindFunction(reportFunc, adprofStartedFunc));

    collectionJobCfg_->comParams->devId = 0;
    collectionJobCfg_->comParams->params->cpu_profiling = "on";
    collectionJobCfg_->comParams->jobCtx->tag = "tag";
    collectionJobCfg_->jobParams.dataPath = workDir + "/hscb.data";
    auto profAicpuHscb = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAicpuHscbJob>();
    profAicpuHscb->collectionJobCfg_ = collectionJobCfg_;
    profAicpuHscb->SendData();

    ASSERT_EQ(PROFILING_SUCCESS, AdprofCollectorProxy::instance()->BindFunction(nullptr, nullptr));
    EXPECT_FALSE(AdprofCollectorProxy::instance()->AdprofStarted());

    ASSERT_GE(reportedChunks.size(), 2u);
    const std::string retFileName = "data/aicpu.hscb.data.tag";
    EXPECT_EQ(retFileName, reportedChunks[0]->fileName);
    EXPECT_NE(std::string::npos, reportedChunks[0]->chunk.find("HscbStartMono:"));
    EXPECT_EQ(reportedChunks[0]->chunk.size(), reportedChunks[0]->chunkSize);
    EXPECT_EQ(retFileName, reportedChunks[1]->fileName);
    EXPECT_EQ(hscbData, reportedChunks[1]->chunk);
    EXPECT_EQ(hscbData.size(), reportedChunks[1]->chunkSize);
    EXPECT_EQ(static_cast<size_t>(-1), reportedChunks[1]->offset);
    EXPECT_EQ(
        static_cast<int32_t>(analysis::dvvp::common::config::PROFILING_IS_FROM_DEVICE), reportedChunks[1]->chunkModule);
    // the reported data file is consumed by SendData
    EXPECT_FALSE(analysis::dvvp::common::utils::Utils::IsFileExist(hscbDataFile));

    EXPECT_EQ(0, rmdir(workDir.c_str()));
}

TEST_F(JOB_WRAPPER_PROF_HSCB_JOB_TEST, AicpuHscbProcess)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::CHIP_CLOUD_V3));
    MOCKER_CPP(&Analysis::Dvvp::Common::Platform::Platform::RunSocSide).stubs().will(returnValue(true));
    MOCKER(analysis::dvvp::common::utils::Utils::CreateDir)
        .stubs()
        .will(returnValue(PROFILING_FAILED))
        .then(returnValue(PROFILING_SUCCESS));
    MOCKER(analysis::dvvp::common::utils::Utils::ExecCmd).stubs().will(returnValue(PROFILING_SUCCESS));
    collectionJobCfg_->comParams->params->cpu_profiling = "on";
    *(collectionJobCfg_->jobParams.events) = {
        "cpu-cycles", "HSCB_BUS_ACCESS_RD_PERCYC", "HSCB_BUS_ACCESS_WR_PERCYC", "HSCB_BUS_REQ_RD", "HSCB_BUS_REQ_WR"};
    collectionJobCfg_->comParams->devIdOnHost = 0;
    auto profAicpuHscb = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAicpuHscbJob>();
    profAicpuHscb->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, profAicpuHscb->Process());
    EXPECT_EQ(PROFILING_SUCCESS, profAicpuHscb->Process());
    const std::string dir = "AicpuHscbProcess_test";
    std::string cmd = "mkdir " + dir;
    system(cmd.c_str());
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPerfDataDir).stubs().will(returnValue(dir));
    EXPECT_EQ(PROFILING_SUCCESS, profAicpuHscb->Process());
}

TEST_F(JOB_WRAPPER_PROF_HSCB_JOB_TEST, AicpuHscbUninit)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::CHIP_CLOUD_V3));
    MOCKER_CPP(&Analysis::Dvvp::Common::Platform::Platform::RunSocSide).stubs().will(returnValue(true));
    MOCKER(analysis::dvvp::common::utils::Utils::ExecCmd)
        .stubs()
        .will(returnValue(PROFILING_FAILED))
        .then(returnValue(PROFILING_SUCCESS));

    MOCKER(analysis::dvvp::common::utils::Utils::WaitProcess)
        .stubs()
        .will(returnValue(PROFILING_FAILED))
        .then(returnValue(PROFILING_SUCCESS));
    auto profAicpuHscb = std::make_shared<Analysis::Dvvp::JobWrapper::ProfAicpuHscbJob>();
    profAicpuHscb->hscbProcess_ = 1;
    collectionJobCfg_->comParams->params->cpu_profiling = "on";
    collectionJobCfg_->comParams->devIdOnHost = 0;
    *(collectionJobCfg_->jobParams.events) = {
        "cpu-cycles", "HSCB_BUS_ACCESS_RD_PERCYC", "HSCB_BUS_ACCESS_WR_PERCYC", "HSCB_BUS_REQ_RD", "HSCB_BUS_REQ_WR"};
    collectionJobCfg_->jobParams.dataPath = "./hscb.data";
    profAicpuHscb->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_FAILED, profAicpuHscb->Uninit());
    EXPECT_EQ(PROFILING_SUCCESS, profAicpuHscb->Uninit());
}
#endif
/* **************************************************************** */

class JOB_WRAPPER_PROF_HCCS_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->hccsInterval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_HCCS_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHccsJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hccsProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_HCCS_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHccsJob>();
    proJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_HCCS_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfHccsJob>();
    EXPECT_EQ(PROFILING_FAILED, proJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
}

class JOB_WRAPPER_PROF_PCIE_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->pcieInterval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_PCIE_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPcieJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->pcieProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_PCIE_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPcieJob>();
    proJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_PCIE_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfPcieJob>();
    EXPECT_EQ(PROFILING_FAILED, proJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
}

class JOB_WRAPPER_PROF_UB_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->ubInterval = 20;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_UB_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfUbJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->ubProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_UB_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfUbJob>();
    proJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_UB_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfUbJob>();
    EXPECT_EQ(PROFILING_FAILED, proJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
}

class JOB_WRAPPER_PROF_NIC_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->nicInterval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_NIC_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNicJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->nicProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->profiling_mode = "system-wide";
    collectionJobCfg_->comParams->params->nicInterval = 100;
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_NIC_JOB_TEST, Process)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNicJob>();
    proJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_NIC_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNicJob>();
    EXPECT_EQ(PROFILING_FAILED, proJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
}

class JOB_WRAPPER_PROF_DVPP_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->dvpp_sampling_interval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_DVPP_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(Analysis::Dvvp::Common::Config::PlatformType::DC_TYPE));

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDvppJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->dvpp_profiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));

    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

TEST_F(JOB_WRAPPER_PROF_DVPP_JOB_TEST, Process)
{
    GlobalMockObject::verify();
    MOCKER_CPP(
        &Analysis::Dvvp::Common::Platform::Platform::CheckIfSupport,
        bool(Analysis::Dvvp::Common::Platform::Platform::*)(const Dvvp::Collect::Platform::PlatformFeature) const)
        .stubs()
        .will(returnValue(false))
        .then(returnValue(false))
        .then(returnValue(true));

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));

    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDvppJob>();
    proJob->Init(collectionJobCfg_);
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Process());

    MOCKER(&analysis::dvvp::driver::DrvPeripheralStart).stubs().will(returnValue(PROFILING_FAILED));
    EXPECT_EQ(PROFILING_FAILED, proJob->Process());
}

TEST_F(JOB_WRAPPER_PROF_DVPP_JOB_TEST, Uninit)
{
    GlobalMockObject::verify();

    MOCKER_CPP(
        &Analysis::Dvvp::Common::Platform::Platform::CheckIfSupport,
        bool(Analysis::Dvvp::Common::Platform::Platform::*)(const Dvvp::Collect::Platform::PlatformFeature) const)
        .stubs()
        .will(returnValue(true))
        .then(returnValue(true))
        .then(returnValue(false));

    MOCKER_CPP(&analysis::dvvp::driver::DrvChannelsMgr::ChannelIsValid).stubs().will(returnValue(true));
    auto proJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfDvppJob>();
    EXPECT_EQ(PROFILING_FAILED, proJob->Init(collectionJobCfg_));
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
    EXPECT_EQ(PROFILING_SUCCESS, proJob->Uninit());
}

class JOB_WRAPPER_PROF_ROCE_JOB_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        collectionJobCfg_ = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        std::shared_ptr<analysis::dvvp::message::ProfileParams> params(new analysis::dvvp::message::ProfileParams);
        std::shared_ptr<analysis::dvvp::message::JobContext> jobCtx(new analysis::dvvp::message::JobContext);
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg_->comParams = comParams;
        collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
        collectionJobCfg_->comParams->params->roceInterval = 30;
        collectionJobCfg_->jobParams.events->push_back("write");
        collectionJobCfg_->jobParams.events->push_back("read");
    }
    virtual void TearDown() { collectionJobCfg_.reset(); }

public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg_;
};

TEST_F(JOB_WRAPPER_PROF_ROCE_JOB_TEST, Init)
{
    GlobalMockObject::verify();

    auto profJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfRoceJob>();
    collectionJobCfg_->jobParams.events = nullptr;
    profJob->Init(collectionJobCfg_);
    collectionJobCfg_->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(nullptr));
    collectionJobCfg_->jobParams.events->push_back("write");
    collectionJobCfg_->jobParams.events->push_back("read");
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->roceProfiling = "on";
    EXPECT_EQ(PROFILING_SUCCESS, profJob->Init(collectionJobCfg_));
    collectionJobCfg_->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, profJob->Init(collectionJobCfg_));
}

class JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST : public testing::Test {
public:
    std::shared_ptr<Analysis::Dvvp::JobWrapper::CollectionJobCfg> collectionJobCfg;
    int samplingInterval = 20;

protected:
    virtual void SetUp()
    {
        collectionJobCfg = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCfg>();
        auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
        auto jobCtx = std::make_shared<analysis::dvvp::message::JobContext>();
        auto comParams = std::make_shared<Analysis::Dvvp::JobWrapper::CollectionJobCommonParams>();
        comParams->params = params;
        comParams->jobCtx = jobCtx;
        collectionJobCfg->comParams = comParams;
        collectionJobCfg->jobParams.events = std::make_shared<std::vector<std::string>>(0);
    }

    virtual void TearDown() { collectionJobCfg.reset(); }
};

TEST_F(JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST, InitWillReturnFailedWhenHostProfilingIsTrue)
{
    GlobalMockObject::verify();

    auto netDevStatJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNetDevStatJob>();

    collectionJobCfg->comParams->params->io_profiling = analysis::dvvp::common::config::MSVP_PROF_ON;
    collectionJobCfg->comParams->params->io_sampling_interval = samplingInterval;
    collectionJobCfg->comParams->params->hostProfiling = true;
    EXPECT_EQ(PROFILING_FAILED, netDevStatJob->Init(collectionJobCfg));
}

TEST_F(JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST, InitWillReturnFailedWhenCollectionJobCfgIsNullptr)
{
    GlobalMockObject::verify();

    auto netDevStatJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNetDevStatJob>();

    EXPECT_EQ(PROFILING_FAILED, netDevStatJob->Init(nullptr));
}

TEST_F(JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST, InitWillReturnFailedWhenIoProfilingIsOff)
{
    GlobalMockObject::verify();

    auto netDevStatJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNetDevStatJob>();

    collectionJobCfg->comParams->params->io_profiling = analysis::dvvp::common::config::MSVP_PROF_OFF;
    collectionJobCfg->comParams->params->io_sampling_interval = samplingInterval;
    EXPECT_EQ(PROFILING_FAILED, netDevStatJob->Init(collectionJobCfg));
}

TEST_F(JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST, InitWillReturnSuccessWhenIoProfilingIsOn)
{
    GlobalMockObject::verify();

    auto netDevStatJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNetDevStatJob>();

    collectionJobCfg->comParams->params->io_profiling = analysis::dvvp::common::config::MSVP_PROF_ON;
    collectionJobCfg->comParams->params->io_sampling_interval = samplingInterval;
    EXPECT_EQ(PROFILING_SUCCESS, netDevStatJob->Init(collectionJobCfg));
}

TEST_F(JOB_WRAPPER_PROF_NETDEV_STAT_JOB_TEST, ProcessWillReturnSuccessWhenDevIdIsDefaultHostId)
{
    GlobalMockObject::verify();

    auto netDevStatJob = std::make_shared<Analysis::Dvvp::JobWrapper::ProfNetDevStatJob>();

    collectionJobCfg->comParams->params->io_profiling = analysis::dvvp::common::config::MSVP_PROF_ON;
    collectionJobCfg->comParams->params->io_sampling_interval = samplingInterval;
    uint32_t devId = DEFAULT_HOST_ID;
    collectionJobCfg->comParams->devId = devId;
    EXPECT_EQ(PROFILING_SUCCESS, netDevStatJob->Init(collectionJobCfg));
    EXPECT_EQ(PROFILING_SUCCESS, netDevStatJob->Process());
}
