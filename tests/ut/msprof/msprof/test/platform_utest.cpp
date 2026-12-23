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
#include "acl/acl_prof.h"
#include "config/config.h"
#include "config_manager.h"
#include "errno/error_code.h"
#include "message/prof_params.h"
#include "msprofiler_acl_api.h"
#include "platform/platform.h"
#include "prof_acl_mgr.h"
#include "prof_params_adapter.h"
#include "msprofiler_impl.h"
#include "osal.h"
#include "validation/param_validation.h"
#include "cloud_v2_platform.h"
#include "david_platform.h"
#include "david_lite_platform.h"
#include "david_v121_platform.h"
#include "rc_lite_v2_platform_stub.h"
#include "rc_v2_platform_stub.h"
#include "modena_platform.h"
#include "error_manager_stub2.h"

using namespace Analysis::Dvvp::Common::Platform;
using namespace Analysis::Dvvp::Common::Config;
using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::common::config;
using namespace analysis::dvvp::common::validation;
using namespace Dvvp::Collect::Platform;

namespace {
class PLATFORM_UTEST : public testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override
    {
        Msprofiler::Api::ProfAclMgr::instance()->SetModeToOff();
        Msprofiler::Api::ProfAclMgr::instance()->params_ = nullptr;
        Platform::instance()->Uninit();
        GlobalMockObject::verify();
    }
};

TEST_F(PLATFORM_UTEST, Init)
{
    GlobalMockObject::verify();
    auto platform = std::make_shared<Platform>();

    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
}

TEST_F(PLATFORM_UTEST, Uninit)
{
    GlobalMockObject::verify();
    auto platform = std::make_shared<Platform>();

    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
}

TEST_F(PLATFORM_UTEST, PlatformIsRpcSide)
{
    GlobalMockObject::verify();
    auto platform = std::make_shared<Platform>();

    EXPECT_EQ(false, platform->PlatformIsRpcSide());
}

TEST_F(PLATFORM_UTEST, GetPlatform)
{
    GlobalMockObject::verify();
    auto platform = std::make_shared<Platform>();

    EXPECT_EQ(SysPlatformType::INVALID, platform->GetPlatform());
}

#ifndef BUILD_PROFILING_OPEN_PROJECT
TEST_F(PLATFORM_UTEST, NtsFeatureSupportedOnRcV2)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(static_cast<PlatformType>(17)));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
    EXPECT_EQ(true, platform->CheckIfSupport(PLATFORM_TASK_NTS));
    EXPECT_EQ("0x301,0x312,0x315,0x316,0x32e,0x701,0x202,0x203,0x1,0x35", platform->GetNtsEvents("PipeUtilization"));
}
#endif

TEST_F(PLATFORM_UTEST, NtsFeatureNotSupportedOnNonRcV2)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(PlatformType::CHIP_V4_1_0));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
    EXPECT_EQ(false, platform->CheckIfSupport(PLATFORM_TASK_NTS));
}

#ifndef BUILD_PROFILING_OPEN_PROJECT
TEST_F(PLATFORM_UTEST, LlcProfilingSupportedOnRcLiteV2)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(static_cast<PlatformType>(18)));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
    EXPECT_EQ(false, ConfigManager::instance()->IsDriverSupportLlc());
    EXPECT_EQ(true, platform->IsSupportLlcProfiling());
}

TEST_F(PLATFORM_UTEST, LlcProfilingNotSupportedOnModena)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(PlatformType::CHIP_5162A));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
    EXPECT_EQ(false, platform->IsSupportLlcProfiling());
}
#endif

#ifndef BUILD_PROFILING_OPEN_PROJECT
TEST_F(PLATFORM_UTEST, NtsMetricsParamValidationExpandsDefaultEvents)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(static_cast<PlatformType>(17)));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());

    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->devices = "all";
    params->ntsMetrics = "PipeUtilization";

    EXPECT_EQ(true, ParamValidation::instance()->CheckProfilingParams(params));
    EXPECT_EQ("0x301,0x312,0x315,0x316,0x32e,0x701,0x202,0x203,0x1,0x35", params->ntsPmuEvents);
}
#endif

TEST_F(PLATFORM_UTEST, NtsMetricsParamValidationRejectsUnsupportedPlatform)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(PlatformType::CHIP_V4_1_0));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());

    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->devices = "all";
    params->ntsMetrics = "PipeUtilization";

    EXPECT_EQ(false, ParamValidation::instance()->CheckProfilingParams(params));
    EXPECT_TRUE(params->ntsPmuEvents.empty());
}

TEST_F(PLATFORM_UTEST, NtsMetricsParamValidationRejectsRcLiteV2)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(static_cast<PlatformType>(18)));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());
    EXPECT_EQ(false, platform->CheckIfSupport(PLATFORM_TASK_NTS));

    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->devices = "all";
    params->ntsMetrics = "PipeUtilization";

    EXPECT_EQ(false, ParamValidation::instance()->CheckNtsMetricsIsValid(params));
    EXPECT_EQ(false, ParamValidation::instance()->CheckProfilingParams(params));
    EXPECT_TRUE(params->ntsPmuEvents.empty());
}

TEST_F(PLATFORM_UTEST, NtsMetricsReturnsEmptyBeforePlatformInit)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());

    EXPECT_EQ("", platform->GetNtsEvents("PipeUtilization"));
    EXPECT_EQ(0U, platform->GetAccProfileFixedCoreMask());
}

TEST_F(PLATFORM_UTEST, DefaultPlatformInterfaceNtsMetricsIsEmpty)
{
    Dvvp::Collect::Platform::PlatformInterface platformInterface;

    EXPECT_EQ("", platformInterface.GetNtsEvents("PipeUtilization"));
}

TEST_F(PLATFORM_UTEST, NtsMetricsValidationAcceptsNullAndEmptyParams)
{
    EXPECT_EQ(true, ParamValidation::instance()->CheckNtsMetricsIsValid(nullptr));

    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    EXPECT_EQ(true, ParamValidation::instance()->CheckNtsMetricsIsValid(params));
}

TEST_F(PLATFORM_UTEST, NtsMetricsValidationRejectsEmptyDefaultEvents)
{
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->ntsMetrics = "PipeUtilization";

    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));
    MOCKER_CPP(&Platform::GetNtsEvents).stubs().will(returnValue(std::string()));

    EXPECT_EQ(false, ParamValidation::instance()->CheckNtsMetricsIsValid(params));
}

TEST_F(PLATFORM_UTEST, NtsMetricsValidationAcceptsCustomEventsAndRejectsInvalidInput)
{
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));

    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->ntsMetrics = "Custom:0x301,0x312";
    params->ntsPmuEvents = "0x301,0x312";
    EXPECT_EQ(true, ParamValidation::instance()->CheckNtsMetricsIsValid(params));

    params->ntsMetrics = "TaskTime";
    params->ntsPmuEvents.clear();
    EXPECT_EQ(false, ParamValidation::instance()->CheckNtsMetricsIsValid(params));
}

TEST_F(PLATFORM_UTEST, AclprofSetConfigRejectsInvalidNtsMetricsArgs)
{
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_OPTYPE) + 1, static_cast<int32_t>(ACL_PROF_NTS_METRICS));
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_NTS_METRICS) + 1, static_cast<int32_t>(ACL_PROF_PATH));
    // The host ftrace config types were appended to aclprofConfigType. 17 stays reserved (it was
    // the old ACL_PROF_ARGS_MAX sentinel), so the new types start at ACL_PROF_PATH + 2 and the
    // boundary assertion walks that tail instead of assuming ACL_PROF_ARGS_MAX == ACL_PROF_PATH + 1.
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_PATH) + 1, static_cast<int32_t>(ACL_PROF_FTRACE));
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_FTRACE) + 1, static_cast<int32_t>(ACL_PROF_FTRACE_PERIOD));
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_FTRACE_PERIOD) + 1, static_cast<int32_t>(ACL_PROF_FTRACE_BUFSIZE));
    EXPECT_EQ(static_cast<int32_t>(ACL_PROF_FTRACE_BUFSIZE) + 1, static_cast<int32_t>(ACL_PROF_ARGS_MAX));

    std::string config("PipeUtilization");
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofSetConfig(ACL_PROF_NTS_METRICS, config.c_str(), 0));

    config = "TaskTime";
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofSetConfig(ACL_PROF_NTS_METRICS, config.c_str(), config.size()));
}

TEST_F(PLATFORM_UTEST, ProfParamsAdapterValidatesNtsMetrics)
{
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();

    EXPECT_EQ(
        PROFILING_SUCCESS,
        Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckApiConfigSupport(ACL_PROF_NTS_METRICS));
    EXPECT_EQ(
        PROFILING_SUCCESS, Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckApiConfigIsValid(
                               params, ACL_PROF_NTS_METRICS, "PipeUtilization"));
    EXPECT_EQ("PipeUtilization", params->ntsMetrics);

    params->ntsMetrics.clear();
    EXPECT_EQ(
        PROFILING_SUCCESS, Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckApiConfigIsValid(
                               params, ACL_PROF_NTS_METRICS, "Custom:0x301"));
    EXPECT_EQ("Custom:0x301", params->ntsMetrics);
    EXPECT_EQ("0x301", params->ntsPmuEvents);

    params->ntsMetrics.clear();
    params->ntsPmuEvents.clear();
    EXPECT_EQ(
        PROFILING_FAILED, Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckApiConfigIsValid(
                              params, ACL_PROF_NTS_METRICS, "TaskTime"));
    EXPECT_TRUE(params->ntsMetrics.empty());
    EXPECT_TRUE(params->ntsPmuEvents.empty());
}

TEST_F(PLATFORM_UTEST, ProfParamsAdapterValidatesNtsMetricsJsonConfig)
{
    NanoJson::Json jsonCfg;
    jsonCfg["nts_metrics"] = "PipeUtilization";
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();

    EXPECT_EQ(
        Msprofiler::Api::ACLJSON_CONFIG_VECTOR.end(), std::find(
                                                          Msprofiler::Api::ACLJSON_CONFIG_VECTOR.begin(),
                                                          Msprofiler::Api::ACLJSON_CONFIG_VECTOR.end(), "nts_metrics"));
    EXPECT_EQ(
        Msprofiler::Api::GEOPTION_CONFIG_VECTOR.end(),
        std::find(
            Msprofiler::Api::GEOPTION_CONFIG_VECTOR.begin(), Msprofiler::Api::GEOPTION_CONFIG_VECTOR.end(),
            "nts_metrics"));
    EXPECT_EQ(MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckAclJsonConfigInvalid(jsonCfg));
    EXPECT_EQ(
        MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckGeOptionConfigInvalid(jsonCfg));
    EXPECT_FALSE(Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckJsonConfig(
        "nts_metrics", jsonCfg["nts_metrics"]));
    EXPECT_EQ(
        PROFILING_SUCCESS,
        Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->HandleJsonConf(jsonCfg, params));
    EXPECT_TRUE(params->ntsMetrics.empty());
    EXPECT_TRUE(params->ntsPmuEvents.empty());

    jsonCfg["nts_metrics"] = "Custom:0x301,0x312";
    EXPECT_FALSE(Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckJsonConfig(
        "nts_metrics", jsonCfg["nts_metrics"]));
    EXPECT_EQ(
        PROFILING_SUCCESS,
        Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->HandleJsonConf(jsonCfg, params));
    EXPECT_TRUE(params->ntsMetrics.empty());
    EXPECT_TRUE(params->ntsPmuEvents.empty());

    jsonCfg["nts_metrics"] = "TaskTime";
    EXPECT_FALSE(Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckJsonConfig(
        "nts_metrics", jsonCfg["nts_metrics"]));
}

TEST_F(PLATFORM_UTEST, CheckJsonConfigSupportRejectsUnsupportedInstrProfilingFreq)
{
    MOCKER_CPP(&Analysis::Dvvp::Common::Config::ConfigManager::GetPlatformType)
        .stubs()
        .will(returnValue(PlatformType::CHIP_CLOUD_V3));
    Platform::instance()->Uninit();
    Platform::instance()->Init();

    MsprofUtestStub::ResetMsprofLastInputErrorCode();
    EXPECT_FALSE(
        Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckJsonConfigSupport("instr_profiling_freq"));
    EXPECT_TRUE(MsprofUtestStub::GetMsprofLastInputErrorCode().empty());
    Platform::instance()->Uninit();
}

TEST_F(PLATFORM_UTEST, CheckJsonConfigSupportAllowsSupportedInstrProfilingFreq)
{
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(true));

    EXPECT_TRUE(
        Analysis::Dvvp::Host::Adapter::ProfParamsAdapter::instance()->CheckJsonConfigSupport("instr_profiling_freq"));
}

TEST_F(PLATFORM_UTEST, CheckAclJsonConfigInvalidReportsConfigErrorForInvalidAicpu)
{
    NanoJson::Json jsonCfg;
    jsonCfg["switch"] = "on";
    jsonCfg["output"] = "prof_path";
    jsonCfg["aicpu"] = "test";
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const std::string) const).stubs().will(returnValue(true));

    MsprofUtestStub::ResetMsprofLastInputErrorCode();
    EXPECT_EQ(MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckAclJsonConfigInvalid(jsonCfg));
    EXPECT_EQ("EK0003", MsprofUtestStub::GetMsprofLastInputErrorCode());
}

TEST_F(PLATFORM_UTEST, CheckAclJsonConfigInvalidReportsConfigErrorForNumericAicpu)
{
    NanoJson::Json jsonCfg;
    jsonCfg["switch"] = "on";
    jsonCfg["output"] = "prof_path";
    jsonCfg["aicpu"] = 123;
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const std::string) const).stubs().will(returnValue(true));

    MsprofUtestStub::ResetMsprofLastInputErrorCode();
    EXPECT_EQ(MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckAclJsonConfigInvalid(jsonCfg));
    EXPECT_EQ("EK0003", MsprofUtestStub::GetMsprofLastInputErrorCode());
}

TEST_F(PLATFORM_UTEST, CheckGeOptionConfigInvalidReportsInvalidArgumentForInvalidAicpu)
{
    NanoJson::Json jsonCfg;
    jsonCfg["output"] = "prof_path";
    jsonCfg["training_trace"] = "on";
    jsonCfg["task_trace"] = "on";
    jsonCfg["aicpu"] = "test";
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const std::string) const).stubs().will(returnValue(true));

    MsprofUtestStub::ResetMsprofLastInputErrorCode();
    EXPECT_EQ(
        MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckGeOptionConfigInvalid(jsonCfg));
    EXPECT_EQ("EK0001", MsprofUtestStub::GetMsprofLastInputErrorCode());
}

TEST_F(PLATFORM_UTEST, CheckGeOptionConfigInvalidReportsInvalidArgumentForNumericAicpu)
{
    NanoJson::Json jsonCfg;
    jsonCfg["output"] = "prof_path";
    jsonCfg["training_trace"] = "on";
    jsonCfg["task_trace"] = "on";
    jsonCfg["aicpu"] = 123;
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const std::string) const).stubs().will(returnValue(true));

    MsprofUtestStub::ResetMsprofLastInputErrorCode();
    EXPECT_EQ(
        MSPROF_ERROR_CONFIG_INVALID, Msprofiler::Api::ProfAclMgr::instance()->CheckGeOptionConfigInvalid(jsonCfg));
    EXPECT_EQ("EK0001", MsprofUtestStub::GetMsprofLastInputErrorCode());
}

TEST_F(PLATFORM_UTEST, ProfSetConfigReturnsInvalidParamWhenNtsMetricsRejected)
{
    Msprofiler::Api::ProfAclMgr::instance()->mode_ = Msprofiler::Api::WORK_MODE_API_CTRL;
    Msprofiler::Api::ProfAclMgr::instance()->params_ = std::make_shared<analysis::dvvp::message::ProfileParams>();
    MOCKER(&Analysis::Dvvp::Common::Platform::Platform::PlatformIsHelperHostSide).stubs().will(returnValue(false));

    std::string config("TaskTime");
    EXPECT_EQ(
        ACL_ERROR_INVALID_PARAM,
        Msprofiler::AclApi::ProfSetConfig(ACL_PROF_NTS_METRICS, config.c_str(), config.size()));
}

TEST_F(PLATFORM_UTEST, ProfSetConfigRejectsNtsMetricsWhenPlatformUnsupported)
{
    Msprofiler::Api::ProfAclMgr::instance()->mode_ = Msprofiler::Api::WORK_MODE_API_CTRL;
    Msprofiler::Api::ProfAclMgr::instance()->params_ = std::make_shared<analysis::dvvp::message::ProfileParams>();
    MOCKER(&Analysis::Dvvp::Common::Platform::Platform::PlatformIsHelperHostSide).stubs().will(returnValue(false));
    MOCKER_CPP(&Platform::CheckIfSupport, bool(Platform::*)(const PlatformFeature) const)
        .stubs()
        .will(returnValue(false));

    std::string config("PipeUtilization");
    EXPECT_EQ(
        ACL_ERROR_INVALID_PARAM,
        Msprofiler::AclApi::ProfSetConfig(ACL_PROF_NTS_METRICS, config.c_str(), config.size()));
}

TEST_F(PLATFORM_UTEST, ApiStatsFeatureSupportedOnCloudAndDavidPlatforms)
{
    GlobalMockObject::verify();
    CloudV2Platform cloudV2Platform;
    DavidPlatform davidPlatform;
    DavidV121Platform davidV121Platform;

    EXPECT_TRUE(cloudV2Platform.FeatureIsSupport(PLATFORM_API_STATS));
    EXPECT_TRUE(davidPlatform.FeatureIsSupport(PLATFORM_API_STATS));
    EXPECT_TRUE(davidV121Platform.FeatureIsSupport(PLATFORM_API_STATS));
}

TEST_F(PLATFORM_UTEST, TaskPmuResourceNotResetOnlySupportedOnDavidV121)
{
    DavidPlatform davidPlatform;
    DavidLitePlatform davidLitePlatform;
    DavidV121Platform davidV121Platform;

    EXPECT_FALSE(davidPlatform.FeatureIsSupport(PLATFORM_TASK_PMU_RESOURCE_NOT_RESET));
    EXPECT_FALSE(davidLitePlatform.FeatureIsSupport(PLATFORM_TASK_PMU_RESOURCE_NOT_RESET));
    EXPECT_TRUE(davidV121Platform.FeatureIsSupport(PLATFORM_TASK_PMU_RESOURCE_NOT_RESET));
}

TEST_F(PLATFORM_UTEST, DavidLitePlatformKeepsDavidFeaturesAndLimitsDieChannels)
{
    DavidLitePlatform davidLitePlatform;
    EXPECT_TRUE(davidLitePlatform.FeatureIsSupport(PLATFORM_TASK_AIC_METRICS));
    EXPECT_TRUE(davidLitePlatform.FeatureIsSupport(PLATFORM_TASK_CCU_INSTRUTION));
    EXPECT_TRUE(davidLitePlatform.FeatureIsSupport(PLATFORM_TASK_PC_SAMPLING));
    EXPECT_EQ(BIU_PERF_LOWER_GROUP_NUM, davidLitePlatform.GetBiuPerfGroupNum());
    EXPECT_EQ(DAVID_LITE_CCU_DIE_NUM, davidLitePlatform.GetCcuDieNum());
}

TEST_F(PLATFORM_UTEST, DavidLitePlatformMatchesDavidFeatures)
{
    DavidPlatform davidPlatform;
    DavidLitePlatform davidLitePlatform;

    for (int feature = PLATFORM_FEATURE_INVALID; feature < PLATFORM_COLLECTOR_TYPES_MAX; ++feature) {
        const auto platformFeature = static_cast<PlatformFeature>(feature);
        EXPECT_EQ(davidPlatform.FeatureIsSupport(platformFeature), davidLitePlatform.FeatureIsSupport(platformFeature))
            << "feature: " << feature;
    }
    EXPECT_EQ(davidPlatform.GetMaxMonitorNumber(), davidLitePlatform.GetMaxMonitorNumber());
    EXPECT_EQ(davidPlatform.GetQosMonitorNumber(), davidLitePlatform.GetQosMonitorNumber());
    EXPECT_EQ(davidPlatform.GetSmmuDFXOffset(), davidLitePlatform.GetSmmuDFXOffset());
    EXPECT_EQ(davidPlatform.GetSmmuDFXRegMask(), davidLitePlatform.GetSmmuDFXRegMask());
    EXPECT_EQ(davidPlatform.GetL2CacheEvents(), davidLitePlatform.GetL2CacheEvents());
}

TEST_F(PLATFORM_UTEST, DavidLitePlatformUsesRequestedGroupRange)
{
    DavidLitePlatform davidLitePlatform;
    const std::vector<uint32_t> groupVector = {0, 1, 2};
    const auto channelInfos = davidLitePlatform.GetBiuPerfChannelInfos(groupVector, BIU_PERF_LOWER_GROUP_NUM);

    EXPECT_EQ(static_cast<size_t>(BIU_PERF_LOWER_GROUP_NUM * INSTR_PROFILING_GROUP_CHANNEL_NUM), channelInfos.size());
    for (const auto& channelInfo : channelInfos) {
        EXPECT_LT(channelInfo.groupId, static_cast<uint32_t>(BIU_PERF_LOWER_GROUP_NUM));
        EXPECT_LT(channelInfo.groupNo, static_cast<uint32_t>(BIU_PERF_LOWER_GROUP_NUM));
    }
}

TEST_F(PLATFORM_UTEST, DavidLitePlatformCanBeCreatedByReflection)
{
    auto platform = PlatformReflection::CreatePlatformClass(CHIP_CLOUD_V3_LITE);
    ASSERT_NE(nullptr, platform);
    EXPECT_EQ(BIU_PERF_LOWER_GROUP_NUM, platform->GetBiuPerfGroupNum());
    EXPECT_EQ(DAVID_LITE_CCU_DIE_NUM, platform->GetCcuDieNum());
}

// 通用服务器场景：libascend_hal.so dlopen 失败时，Platform::Init 不返回失败，
// 置通用服务器标记。覆盖 platform.cpp 的 dlopen 失败分支与 PlatformIsGeneralServer。
TEST_F(PLATFORM_UTEST, InitAsGeneralServerWhenHalLibUnavailable)
{
    GlobalMockObject::verify();
    MOCKER(OsalDlopen).stubs().will(returnValue(static_cast<void*>(nullptr)));
    MOCKER(OsalDlerror).stubs().will(returnValue(static_cast<char*>(nullptr)));

    auto platform = std::make_shared<Platform>();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());       // dlopen 失败不导致 Init 失败
    EXPECT_EQ(true, platform->PlatformIsGeneralServer()); // 置通用服务器标记
}

TEST_F(PLATFORM_UTEST, PlatformIsGeneralServerDefaultFalse)
{
    GlobalMockObject::verify();
    auto platform = std::make_shared<Platform>();
    EXPECT_EQ(false, platform->PlatformIsGeneralServer()); // 默认非通用服务器
}

// 通用服务器场景采集选项白名单：非白名单采集开关（如 ai_core_profiling）开启时报错停止。
TEST_F(PLATFORM_UTEST, GeneralServerWhitelistRejectsDeviceOption)
{
    GlobalMockObject::verify();
    MOCKER(&Analysis::Dvvp::Common::Platform::Platform::PlatformIsGeneralServer).stubs().will(returnValue(true));
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->ai_core_profiling = analysis::dvvp::common::config::MSVP_PROF_ON; // device 侧采集，非白名单
    EXPECT_EQ(MSPROF_ERROR, Msprofiler::Api::ProfAclMgr::instance()->CheckGeneralServerOptionWhitelist(params));
}

// 通用服务器场景采集选项白名单：仅白名单选项（acl）开启时放行。
TEST_F(PLATFORM_UTEST, GeneralServerWhitelistAllowsHostOption)
{
    GlobalMockObject::verify();
    MOCKER(&Analysis::Dvvp::Common::Platform::Platform::PlatformIsGeneralServer).stubs().will(returnValue(true));
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->acl = analysis::dvvp::common::config::MSVP_PROF_ON; // host 侧 trace，白名单允许
    EXPECT_EQ(MSPROF_ERROR_NONE, Msprofiler::Api::ProfAclMgr::instance()->CheckGeneralServerOptionWhitelist(params));
}

// 非通用服务器场景：白名单校验直接放行（NPU 行为不变）。
TEST_F(PLATFORM_UTEST, WhitelistPassthroughWhenNotGeneralServer)
{
    GlobalMockObject::verify();
    MOCKER(&Analysis::Dvvp::Common::Platform::Platform::PlatformIsGeneralServer).stubs().will(returnValue(false));
    auto params = std::make_shared<analysis::dvvp::message::ProfileParams>();
    params->ai_core_profiling = analysis::dvvp::common::config::MSVP_PROF_ON; // 非白名单，但非通用服务器 -> 放行
    EXPECT_EQ(MSPROF_ERROR_NONE, Msprofiler::Api::ProfAclMgr::instance()->CheckGeneralServerOptionWhitelist(params));
    // params 为空指针时也应放行
    EXPECT_EQ(MSPROF_ERROR_NONE, Msprofiler::Api::ProfAclMgr::instance()->CheckGeneralServerOptionWhitelist(nullptr));
}

// ProfNotifySetDevice：devId 最高位为 1（通用服务器约定）时直接返回，不启动 device 采集 task。
TEST_F(PLATFORM_UTEST, ProfNotifySetDeviceSkipsWhenDevIdHighBitSet)
{
    GlobalMockObject::verify();
    EXPECT_EQ(MSPROF_ERROR_NONE, Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, 0x80000000U, true));
    EXPECT_EQ(MSPROF_ERROR_NONE, Analysis::Dvvp::ProfilerCommon::ProfNotifySetDevice(0, 0x80000001U, false));
}

TEST_F(PLATFORM_UTEST, L2CacheAdaptorAddsSmmuDfxForSupportedPlatform)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(PlatformType::CHIP_CLOUD_V3));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());

    std::string l2Switch = "on";
    std::string l2Events;
    std::string npuEvents;
    platform->L2CacheAdaptor(npuEvents, l2Switch, l2Events);

    EXPECT_EQ("0x00,0x81,0x82,0x83,0x74,0x75", l2Events);
    EXPECT_EQ("HA:0x00,0x81,0x82,0x83,0x74,0x75;SMMU:0x2,0x8a,0x8b,0x8c,0x8d;SMMU_DFX:", npuEvents);
    EXPECT_EQ(std::string::npos, npuEvents.find("NOC:"));
}

TEST_F(PLATFORM_UTEST, L2CacheAdaptorSkipsSmmuDfxForUnsupportedPlatform)
{
    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    MOCKER_CPP(&ConfigManager::GetPlatformType).stubs().will(returnValue(PlatformType::CHIP_CLOUD_V4));
    EXPECT_EQ(PROFILING_SUCCESS, platform->Init());

    std::string l2Switch = "on";
    std::string l2Events;
    std::string npuEvents;
    platform->L2CacheAdaptor(npuEvents, l2Switch, l2Events);

    EXPECT_EQ("0x00,0x81,0x82,0x83,0x74,0x75", l2Events);
    EXPECT_EQ("HA:0x00,0x81,0x82,0x83,0x74,0x75;SMMU:0x2,0x8a,0x8b,0x8c,0x8d", npuEvents);
    EXPECT_EQ(std::string::npos, npuEvents.find("SMMU_DFX:"));
    EXPECT_EQ(std::string::npos, npuEvents.find("NOC:"));
}

TEST_F(PLATFORM_UTEST, RcLiteV2PlatformMetrics)
{
    GlobalMockObject::verify();
    RcLiteV2PlatformStub platform;
    PlatformInterface& platformInterface = platform;
    std::string aicEvent;

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("PipeUtilization", aicEvent));
    EXPECT_EQ("0x501,0x301,0x1,0x701,0x202,0x203,0x34,0x35,0x714", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("Memory", aicEvent));
    EXPECT_EQ("0x400,0x401,0x56f,0x571,0x570,0x572,0x707,0x709", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("MemoryL0", aicEvent));
    EXPECT_EQ("0x304,0x703,0x306,0x705,0x712,0x30a,0x308", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("MemoryUB", aicEvent));
    EXPECT_EQ("0x3,0x5,0x70c,0x206,0x204,0x571,0x572", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("ArithmeticUtilization", aicEvent));
    EXPECT_EQ("0x323,0x324", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("ResourceConflictRatio", aicEvent));
    EXPECT_EQ("0x540,0x556,0x502,0x528", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("L2Cache", aicEvent));
    EXPECT_EQ("0x424,0x425,0x426,0x42a,0x42b,0x42c", aicEvent);

    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("PipelineExecuteUtilization", aicEvent));
    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("ScalarRatio", aicEvent));
    EXPECT_EQ("0x00,0x81,0x82,0x83,0x74,0x75", platform.GetL2CacheEvents());
    EXPECT_EQ(MAX_DAVID_MONITOR_NUM, platform.GetMaxMonitorNumber());
    EXPECT_EQ(MAX_COLLECT_MONITOR_NUM, platformInterface.GetQosMonitorNumber());
}

TEST_F(PLATFORM_UTEST, RcLiteV2PlatformFeatures)
{
    GlobalMockObject::verify();
    RcLiteV2PlatformStub platform;

    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_SWITCH));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_ASCENDCL));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_RUNTIME_API));
    // lite v2支持AICPU采集特性，msprof --aicpu开关仍隐藏（与扩展仓实现一致）
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_AICPU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_HCCL));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_L2_CACHE_REG));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_L2_CACHE_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_BLOCK));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_INSTR_PROFILING));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_SOC_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_SYS_DEVICE_LOW_POWER));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_SYS_DEVICE_QOS));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_SYS_MEM_SERVICEFLOW));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_STARS_QOS));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_MC2));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_AICPU_HCCL));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_ACLAPI_SETDEVICE_ENABLE));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_FWK));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_RUNTIME));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_NTS));
    EXPECT_EQ("", platform.GetNtsEvents("PipeUtilization"));
}

TEST_F(PLATFORM_UTEST, RcLiteV2PlatformReflection)
{
    GlobalMockObject::verify();
    auto platform = PlatformReflection::CreatePlatformClass(static_cast<PlatformTypeEnum>(18));
    ASSERT_NE(nullptr, platform);

    std::string aicEvent;
    EXPECT_EQ(PROFILING_SUCCESS, platform->GetAiPmuMetrics("L2Cache", aicEvent));
    EXPECT_EQ("0x424,0x425,0x426,0x42a,0x42b,0x42c", aicEvent);
    EXPECT_EQ(BIU_PERF_HIGHER_GROUP_NUM, platform->GetBiuPerfGroupNum());
    EXPECT_EQ("", platform->GetNtsEvents("PipeUtilization"));
}

TEST_F(PLATFORM_UTEST, RcLiteV2BiuPerfUsesEighteenCoreGroups)
{
    RcLiteV2PlatformStub platform;
    const std::vector<uint32_t> groupVector = {0, 9, 17};
    const auto channelInfos = platform.GetBiuPerfChannelInfos(groupVector, BIU_PERF_LOWER_GROUP_NUM);
    ASSERT_EQ(static_cast<size_t>(BIU_PERF_LOWER_GROUP_NUM * INSTR_PROFILING_GROUP_CHANNEL_NUM), channelInfos.size());
    const std::vector<BiuPerfChannelInfo> expected = {
        {0, 0, 0, 11}, {0, 1, 0, 12},  {0, 2, 0, 13},  {1, 0, 9, 14},  {1, 1, 9, 15},
        {1, 2, 9, 16}, {2, 0, 17, 17}, {2, 1, 17, 18}, {2, 2, 17, 19},
    };
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(expected[i], channelInfos[i]);
    }
}

TEST_F(PLATFORM_UTEST, RcLiteV2BiuPerfRejectsEmptyGroupVector)
{
    RcLiteV2PlatformStub platform;
    EXPECT_TRUE(platform.GetBiuPerfChannelInfos({}, BIU_PERF_LOWER_GROUP_NUM).empty());
    EXPECT_EQ("", platform.GetNtsEvents("UnknownNtsMetrics"));
}

TEST_F(PLATFORM_UTEST, ModenaPlatformMetrics)
{
    GlobalMockObject::verify();
    ModenaPlatform platform;
    std::string aicEvent;

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("PipeUtilization", aicEvent));
    EXPECT_EQ("0x501,0x301,0x1,0x701,0x202,0x203,0x710,0x35", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("Memory", aicEvent));
    EXPECT_EQ("0x400,0x401,0x56f,0x570", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("MemoryUB", aicEvent));
    EXPECT_EQ("0x3,0x5,0x204,0x206,0x571,0x572", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("ArithmeticUtilization", aicEvent));
    EXPECT_EQ("0x32c,0x32d", aicEvent);

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("ResourceConflictRatio", aicEvent));
    EXPECT_EQ("0x540,0x556", aicEvent);

    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("L2Cache", aicEvent));
    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("MemoryL0", aicEvent));
    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("MemoryAccess", aicEvent));
    EXPECT_EQ(PROFILING_FAILED, platform.GetAiPmuMetrics("PipeStallCycle", aicEvent));
    EXPECT_EQ(MAX_COLLECT_MONITOR_NUM, platform.GetMaxMonitorNumber());
}

TEST_F(PLATFORM_UTEST, ModenaPlatformFeatures)
{
    GlobalMockObject::verify();
    ModenaPlatform platform;

    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_AU_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_PU_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_MEMORY_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_MEMORYUB_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_RCR_PMU));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_TRACE));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_METRICS));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_SWITCH));
    EXPECT_EQ(true, platform.FeatureIsSupport(PLATFORM_TASK_AIC_METRICS));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_L2_CACHE_REG));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_L2_CACHE_PMU));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_MEMORYL0_PMU));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_MEMORY_ACCESS_PMU));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_PSC_PMU));
    EXPECT_EQ(false, platform.FeatureIsSupport(PLATFORM_TASK_BLOCK));
}

TEST_F(PLATFORM_UTEST, ModenaPlatformReflection)
{
    GlobalMockObject::verify();
    auto platform = PlatformReflection::CreatePlatformClass(CHIP_5162A);
    ASSERT_NE(nullptr, platform);

    std::string aicEvent;
    EXPECT_EQ(PROFILING_SUCCESS, platform->GetAiPmuMetrics("PipeUtilization", aicEvent));
    EXPECT_EQ("0x501,0x301,0x1,0x701,0x202,0x203,0x710,0x35", aicEvent);
    EXPECT_EQ(PROFILING_FAILED, platform->GetAiPmuMetrics("L2Cache", aicEvent));
}

TEST_F(PLATFORM_UTEST, DavidV121PlatformL2CacheMetrics)
{
    GlobalMockObject::verify();
    DavidV121Platform platform;
    std::string aicEvent;

    EXPECT_EQ(PROFILING_SUCCESS, platform.GetAiPmuMetrics("L2Cache", aicEvent));
    EXPECT_EQ("0x424,0x425,0x426,0x42a,0x42b,0x42c", aicEvent);
    EXPECT_EQ("0x00,0x81,0x82,0x83,0x74,0x75", platform.GetL2CacheEvents());
}

TEST_F(PLATFORM_UTEST, DavidV121PlatformReflectionL2CacheMetrics)
{
    GlobalMockObject::verify();
    auto platform = PlatformReflection::CreatePlatformClass(CHIP_CLOUD_V4);
    ASSERT_NE(nullptr, platform);

    std::string aicEvent;
    EXPECT_EQ(PROFILING_SUCCESS, platform->GetAiPmuMetrics("L2Cache", aicEvent));
    EXPECT_EQ("0x424,0x425,0x426,0x42a,0x42b,0x42c", aicEvent);
    EXPECT_EQ("0x00,0x81,0x82,0x83,0x74,0x75", platform->GetL2CacheEvents());
}

TEST_F(PLATFORM_UTEST, SmmuDFXOffsetAndRegMask)
{
    GlobalMockObject::verify();

    PlatformInterface platformInterface;
    EXPECT_EQ(0U, platformInterface.GetSmmuDFXOffset());
    EXPECT_EQ(0U, platformInterface.GetSmmuDFXRegMask());

    CloudV2Platform cloudV2Platform;
    EXPECT_EQ(0x0E78U, cloudV2Platform.GetSmmuDFXOffset());
    EXPECT_EQ(0x3FFFFFFFU, cloudV2Platform.GetSmmuDFXRegMask());

    DavidPlatform davidPlatform;
    EXPECT_EQ(0x0E78U, davidPlatform.GetSmmuDFXOffset());
    EXPECT_EQ(0x3FFFFFFFU, davidPlatform.GetSmmuDFXRegMask());

    auto platform = Platform::instance();
    EXPECT_EQ(PROFILING_SUCCESS, platform->Uninit());
    EXPECT_EQ(0U, platform->GetSmmuDFXOffset());
    EXPECT_EQ(0U, platform->GetSmmuDFXRegMask());
}

TEST_F(PLATFORM_UTEST, RcV2PlatformBiuPerfChannelInfos)
{
    GlobalMockObject::verify();
    RcV2PlatformStub platform;

    std::vector<uint32_t> groupVector = {0, 1, 2, 3, 4, 5};
    auto channelInfos = platform.GetBiuPerfChannelInfos(groupVector, static_cast<uint32_t>(groupVector.size()));

    ASSERT_EQ(4U, channelInfos.size());
    const std::vector<BiuPerfChannelInfo> expected = {
        {0, 0, 0, 11},
        {2, 0, 2, 17},
        {3, 0, 3, 20},
        {5, 0, 5, 26},
    };
    for (size_t i = 0; i < expected.size(); i++) {
        EXPECT_EQ(expected[i], channelInfos[i]);
    }
}
} // namespace
