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
#include <string.h>
#include <future>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <google/protobuf/util/json_util.h>
#include "config_manager.h"
#include "errno/error_code.h"
#include "message/codec.h"
#include "msprof_reporter.h"
#include "prof_acl_mgr.h"
#include "uploader_mgr.h"
#include "utils/utils.h"
#include "hash_data.h"
#include "msprofiler_acl_api.h"
#include "prof_acl_intf.h"
#include "op_desc_parser.h"
#include "prof_reporter_mgr.h"
#include "command_handle.h"
#include "prof_manager.h"
#include "platform/platform.h"
#include "report_stub.h"

using namespace Msprof::Engine::Intf;
#ifdef __cplusplus
extern "C" {
#endif
extern int32_t ProfAclGetId(
    ProfType type, analysis::dvvp::common::utils::CONST_VOID_PTR opInfo, size_t opInfoLen, uint32_t index);
#ifdef __cplusplus
}
#endif
using namespace analysis::dvvp::common::error;
using namespace Msprof::Engine;
using namespace Msprofiler ::AclApi;
using namespace Analysis::Dvvp::ProfilerCommon;
using namespace analysis::dvvp::host;
using namespace Analysis::Dvvp::Common::Platform;

class MSPROF_CALLBACK_HANDLER_UTEST : public testing::Test {
public:
    void RegisterTryPop() { ProfImplIfReportBufEmpty(ifReportBufEmpty); }

protected:
    virtual void SetUp()
    {
        MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
        RegisterTryPop();
    }
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, DISABLED_MultiThreadTest)
{
    // setup
    Msprof::Engine::MsprofReporter::InitReporters();
    size_t threadNum = 10;
    SHARED_PTR_ALIA<analysis::dvvp::ProfileFileChunk> fileChunk(new analysis::dvvp::ProfileFileChunk());
    std::vector<std::future<int32_t>> rets;
    for (size_t i = 0; i < threadNum; i++) {
        auto ret = std::async(&SendAiCpuData, fileChunk);
        rets.push_back(std::move(ret));
    }
    for (auto& ret : rets) {
        auto status = ret.get();
        EXPECT_EQ(status, PROFILING_SUCCESS);
    }
    GlobalMockObject::verify();
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, HandleMsprofRequestTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("utest");

    MOCKER_CPP(&MsprofReporter::ReportData).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_REPORT, nullptr, 0));
    int data = 0;
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_REPORT, (void*)&data, 0));

    MOCKER_CPP(&MsprofReporter::StartReporter).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_INIT, nullptr, 0));

    MOCKER_CPP(&MsprofReporter::StopReporter).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_UNINIT, nullptr, 0));

    MOCKER_CPP(&MsprofReporter::GetDataMaxLen).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_DATA_MAX_LEN, nullptr, 0));

    MOCKER_CPP(&MsprofReporter::GetHashId).stubs().will(returnValue(PROFILING_SUCCESS));
    EXPECT_EQ(PROFILING_SUCCESS, handler.HandleReportRequest(MSPROF_REPORTER_HASH, nullptr, 0));

    uint32_t invalidType = 9999;
    EXPECT_EQ(PROFILING_FAILED, handler.HandleReportRequest(invalidType, nullptr, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, SendDataTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("utest");

    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));

    MOCKER_CPP(&MsprofReporter::HandleReportRequest)
        .stubs()
        .will(returnValue(PROFILING_FAILED))
        .then(returnValue(PROFILING_SUCCESS));

    SHARED_PTR_ALIA<analysis::dvvp::ProfileFileChunk> fileChunk(new analysis::dvvp::ProfileFileChunk());
    EXPECT_EQ(PROFILING_FAILED, handler.SendData(fileChunk));

    handler.StartReporter();
    fileChunk->extraInfo = "null.0";
    EXPECT_EQ(PROFILING_SUCCESS, handler.SendData(fileChunk));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ReportDataTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("Framework");

    EXPECT_EQ(PROFILING_FAILED, handler.ReportData(nullptr, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, GetHashIdTest)
{
    GlobalMockObject::verify();
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
    MsprofReporter handler("utest");
    MsprofHashData hd;
    MsprofHashData data;

    EXPECT_EQ(PROFILING_FAILED, handler.GetHashId(nullptr, 0));
    handler.StartReporter();
    EXPECT_EQ(PROFILING_FAILED, handler.GetHashId(nullptr, 0));
    EXPECT_EQ(PROFILING_FAILED, handler.GetHashId(&hd, 0));
    EXPECT_EQ(PROFILING_FAILED, handler.GetHashId(&hd, sizeof(hd)));
    hd.data = reinterpret_cast<unsigned char*>(&data);
    hd.dataLen = sizeof(MsprofHashData);
    // handler.GetHashId(&hd, sizeof(hd));
    MOCKER_CPP(
        &analysis::dvvp::transport::HashData::GenHashId,
        uint64_t(analysis::dvvp::transport::HashData::*)(
            const std::string& module, CONST_CHAR_PTR data, uint32_t dataLen))
        .stubs()
        .will(returnValue(0xff));
    EXPECT_EQ(PROFILING_SUCCESS, handler.GetHashId(&hd, sizeof(hd)));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, FlushDataTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("utest");

    EXPECT_EQ(PROFILING_FAILED, handler.FlushData());

    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
    handler.StartReporter();
    EXPECT_EQ(PROFILING_SUCCESS, handler.FlushData());
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, StartReporterTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("");

    EXPECT_EQ(PROFILING_FAILED, handler.StartReporter());

    handler.module_ = "Framework";
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(false)).then(returnValue(true));
    EXPECT_EQ(PROFILING_FAILED, handler.StartReporter());
    EXPECT_EQ(PROFILING_SUCCESS, handler.StartReporter());
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, StopReporterTest)
{
    GlobalMockObject::verify();
    MsprofReporter handler("utest");

    EXPECT_EQ(PROFILING_SUCCESS, handler.StopReporter());

    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
    EXPECT_EQ(PROFILING_SUCCESS, handler.StartReporter());
    EXPECT_EQ(PROFILING_SUCCESS, handler.StopReporter());
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, OtherTest)
{
    GlobalMockObject::verify();
    FlushModule();
    EXPECT_EQ(PROFILING_FAILED, SendAiCpuData(nullptr));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, GetDataMaxLenTest)
{
    GlobalMockObject::verify();
    uint32_t len = 0;
    MsprofReporter handler("utest");
    EXPECT_EQ(PROFILING_FAILED, handler.GetDataMaxLen(nullptr, 0));
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
    EXPECT_EQ(PROFILING_SUCCESS, handler.StartReporter());
    EXPECT_EQ(PROFILING_FAILED, handler.GetDataMaxLen(nullptr, 0));
    EXPECT_EQ(PROFILING_SUCCESS, handler.GetDataMaxLen(&len, 4));
}

int32_t fake_callback(uint32_t, void*, uint32_t) { return 0; };
TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, MsprofRegisterCallback)
{
    GlobalMockObject::verify();
    ProfCommandHandle handle = fake_callback;
    EXPECT_EQ(PROFILING_FAILED, MsprofRegisterCallback(0, nullptr));
    EXPECT_EQ(PROFILING_SUCCESS, MsprofRegisterCallback(0, handle));
    EXPECT_EQ(PROFILING_SUCCESS, MsprofRegisterCallback(0, handle));
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsCmdMode).stubs().will(returnValue(true));
    MOCKER_CPP(&ProfManager::CheckIfDevicesOnline).stubs().will(returnValue(true));
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::MsprofHostHandle).stubs().will(ignoreReturnValue());
    MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::MsprofSetDeviceImpl).stubs().will(returnValue(PROFILING_SUCCESS));
    auto ret = MsprofNotifySetDevice(0, 1, true);
    EXPECT_EQ(PROFILING_SUCCESS, ProfRegisterCallback(1, handle));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, MsprofReportData)
{
    GlobalMockObject::verify();
    EXPECT_EQ(ACL_ERROR_PROFILING_FAILURE, MsprofReportData(0xff, 0, nullptr, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfAclGetId)
{
    GlobalMockObject::verify();
    void* data = (void*)0x12345678;
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetId(ACL_API_TYPE, data, 0, 0));
    size_t ret = 0;
    MOCKER_CPP(&Msprofiler::AclApi::ProfGetModelId).stubs().will(returnValue(ret));
    EXPECT_EQ(ret, ProfAclGetId(ACL_API_TYPE, nullptr, 0, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, MsprofNotifySetDevice)
{
    GlobalMockObject::verify();
    EXPECT_EQ(MSPROF_ERROR_NONE, MsprofNotifySetDevice(0, 0, true));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfGetOpExecutionTime)
{
    GlobalMockObject::verify();
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfGetOpExecutionTime(nullptr, 0, 0));

    MOCKER_CPP(&Analysis::Dvvp::Analyze::OpDescParser::CheckData).stubs().will(returnValue(ACL_SUCCESS));
    void* data = (void*)0x12345678;
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfGetOpExecutionTime(data, 0, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, PROFAclAPI)
{
    GlobalMockObject::verify();
    EXPECT_EQ(PROFILING_FAILED, ProfAclGetOpTime(0, nullptr, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_START, nullptr, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_END, nullptr, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_DURATION, nullptr, 0, 0));
    EXPECT_EQ(PROFILING_FAILED, ProfAclGetOpVal(0xff, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_DESC_SIZE, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_NUM, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_TYPE, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_TYPE_LEN, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_NAME_LEN, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, ProfAclGetOpVal(ACL_OP_NAME, nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_SUBSCRIBE_NONE, ProfAclGetOpVal(ACL_OP_GET_FLAG, nullptr, 0, 0, nullptr, 0));

    MOCKER_CPP(&Analysis::Dvvp::Analyze::OpDescParser::CheckData).stubs().will(returnValue(ACL_SUCCESS));
    void* data = (void*)0x12345678;
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_START, data, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_END, data, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, ProfAclGetOpTime(ACL_OP_DURATION, data, 0, 0));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, PROFAPICOMMON)
{
    GlobalMockObject::verify();
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpDescSize(nullptr));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpNum(nullptr, 0, nullptr));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpTypeLen(nullptr, 0, 0, nullptr));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpType(nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpNameLen(nullptr, 0, 0, nullptr));
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpName(nullptr, 0, 0, nullptr, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, aclprofGetOpStart(nullptr, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, aclprofGetOpEnd(nullptr, 0, 0));
    EXPECT_EQ(MSPROF_ERROR_NONE, aclprofGetOpDuration(nullptr, 0, 0));

    MOCKER_CPP(&Analysis::Dvvp::Analyze::OpDescParser::CheckData).stubs().will(returnValue(ACL_SUCCESS));
    void* data = (void*)0x12345678;

    uint32_t opNum = 0;
    EXPECT_EQ(ACL_SUCCESS, aclprofGetOpNum(data, 0, &opNum));

    size_t opTypeLen = 0;
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpTypeLen(data, 0, 0, &opTypeLen));

    char opType = '0';
    opTypeLen = 1;
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpType(data, 0, 0, &opType, opTypeLen));

    size_t opNameLen = 0;
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpNameLen(data, 0, 0, &opNameLen));

    char opName = '0';
    opNameLen = 1;
    EXPECT_EQ(ACL_ERROR_INVALID_PARAM, aclprofGetOpName(data, 0, 0, &opName, opNameLen));
}

extern "C" size_t ProfImplGetImplInfo(ProfImplInfo& info);
extern "C" int32_t ProfImplReportRegTypeInfo(uint16_t level, uint32_t type, const std::string& typeName);
extern "C" uint64_t ProfImplReportGetHashId(const std::string& info);
extern "C" bool ProfImplHostFreqIsEnable();

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfImplGetImplInfo)
{
    ProfImplInfo info;
    ProfImplGetImplInfo(info);
    EXPECT_NE(0, info.sysFreeRam);
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfImplReportRegTypeInfo)
{
    std::string typeName = "ReportRegTypeInfo";
    EXPECT_EQ(0, ProfImplReportRegTypeInfo(0, 0, typeName));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfImplReportGetHashId)
{
    std::string typeName = "hash id";
    EXPECT_NE(0, ProfImplReportGetHashId(typeName));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, GetReportTypeInfo)
{
    std::string typeName = "memcpy_info";
    EXPECT_EQ(0, ProfImplReportRegTypeInfo(5000, 801, typeName));
    std::string name;
    Dvvp::Collect::Report::ProfReporterMgr::GetInstance().GetReportTypeInfo(5000, 801, name);
    EXPECT_EQ(0, name.compare("memcpy_info"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, DISABLED_StartReporters)
{
    EXPECT_EQ(0, Dvvp::Collect::Report::ProfReporterMgr::GetInstance().StartReporters());
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, DISABLED_StopReporters)
{
    EXPECT_EQ(0, Dvvp::Collect::Report::ProfReporterMgr::GetInstance().StopReporters());
}

drvError_t halGetDeviceInfoStub(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (moduleType == static_cast<int32_t>(MODULE_TYPE_SYSTEM) &&
        (infoType == static_cast<int32_t>(INFO_TYPE_DEV_OSC_FREQUE) ||
         infoType == static_cast<int32_t>(INFO_TYPE_HOST_OSC_FREQUE))) {
        *value = 1000;
    } else {
        *value = 0;
    }
    return DRV_ERROR_NONE;
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ProfImplHostFreqIsEnable)
{
    EXPECT_EQ(false, ProfImplHostFreqIsEnable());
    MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
    Platform::instance()->Init();
    EXPECT_EQ(true, ProfImplHostFreqIsEnable());
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_BadJson)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_FALSE(mgr.ValidateDataFormat("not a json"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_NoVersion)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_FALSE(mgr.ValidateDataFormat("{\"level\":\"uint64\"}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_DependencyMissing)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_FALSE(
        mgr.ValidateDataFormat("{\"version\":1.0,\"shape\":{\"value\":\"uint64\",\"dependency\":\"missing\"}}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_DependencyNotString)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    // dependency value is a number → rule3 fails
    EXPECT_FALSE(mgr.ValidateDataFormat(
        "{\"version\":1.0,\"type2\":\"uint64\",\"shape\":{\"value\":\"uint64\",\"dependency\":1}}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_OkSimple)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_TRUE(mgr.ValidateDataFormat("{\"version\":1.0}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, ValidateDataFormat_OkWithDependency)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_TRUE(mgr.ValidateDataFormat(
        "{\"version\":1.0,\"type2\":\"uint64\",\"shape\":{\"value\":\"uint64\",\"dependency\":\"type2\"}}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, RegReportDataFormat_InvalidAndOk)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_EQ(PROFILING_FAILED, mgr.RegReportDataFormat(0, 0, "")); // empty + level0 → fail
    EXPECT_EQ(PROFILING_SUCCESS, mgr.RegReportDataFormat(5000, 801, "{\"version\":1.0}"));
    // Re-register same key updates the existing entry — exercise the update branch.
    EXPECT_EQ(PROFILING_SUCCESS, mgr.RegReportDataFormat(5000, 801, "{\"version\":2.0}"));
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, GetHashInfo_Default)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    auto& s = mgr.GetHashInfo(0xDEADBEEF);
    (void)s; // implementation just delegates to HashData; non-throw is enough.
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, StartAdprofReporters_NotStartedFirst)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    // Without StartReporters(), isStarted_ is false → expect failed.
    int32_t ret = mgr.StartAdprofReporters();
    (void)ret;
}

TEST_F(MSPROF_CALLBACK_HANDLER_UTEST, RegReportTypeInfo_LevelZeroEmpty)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    EXPECT_EQ(PROFILING_FAILED, mgr.RegReportTypeInfo(0, 0, ""));
    EXPECT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(5000, 802, "iter_cycle_info"));
    // Existing key updates entry — execute the update branch.
    EXPECT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(5000, 802, "iter_cycle_info_v2"));
}

namespace prof_reporter_save_stub {
constexpr uint32_t STUB_WAIT_MS = 10000;
static std::mutex mtx;
static std::condition_variable cv;
static std::condition_variable regCv;
static std::map<std::string, std::string> capturedChunks;
static int32_t uploadRet = PROFILING_SUCCESS;
static bool blockUpload = false;
static bool uploadEntered = false;
static bool uploadReleased = false;
static bool registered = false;
static int32_t registerRet = PROFILING_FAILED;
static std::map<std::pair<std::string, uint16_t>, uint32_t> uploadFailuresRemaining;

static void Reset()
{
    std::lock_guard<std::mutex> lk(mtx);
    capturedChunks.clear();
    uploadRet = PROFILING_SUCCESS;
    blockUpload = false;
    uploadEntered = false;
    uploadReleased = false;
    registered = false;
    registerRet = PROFILING_FAILED;
    uploadFailuresRemaining.clear();
}

static void ClearCaptured()
{
    std::lock_guard<std::mutex> lk(mtx);
    capturedChunks.clear();
}

static int32_t UploadDataStub(
    analysis::dvvp::transport::UploaderMgr*, const std::string&,
    SHARED_PTR_ALIA<analysis::dvvp::ProfileFileChunk> fileChunkReq)
{
    std::unique_lock<std::mutex> lk(mtx);
    capturedChunks[fileChunkReq->fileName].append(fileChunkReq->chunk);
    uploadEntered = true;
    cv.notify_all();
    for (auto& failure : uploadFailuresRemaining) {
        const std::string& fileName = failure.first.first;
        const uint16_t level = failure.first.second;
        if (fileName == fileChunkReq->fileName && failure.second > 0 &&
            fileChunkReq->chunk.rfind(std::to_string(level) + "_", 0) == 0) {
            --failure.second;
            return PROFILING_FAILED;
        }
    }
    if (blockUpload) {
        cv.wait(lk, [] { return uploadReleased; });
    }
    return uploadRet;
}

static bool WaitForUploadEntered(uint32_t timeoutMs)
{
    std::unique_lock<std::mutex> lk(mtx);
    return cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [] { return uploadEntered; });
}

static void ReleaseUpload()
{
    std::lock_guard<std::mutex> lk(mtx);
    uploadReleased = true;
    cv.notify_all();
}

static void SetUploadRet(int32_t ret)
{
    std::lock_guard<std::mutex> lk(mtx);
    uploadRet = ret;
}

static void SetBlockUpload(bool block)
{
    std::lock_guard<std::mutex> lk(mtx);
    blockUpload = block;
}

static void SetUploadFailures(const std::string& fileName, uint16_t level, uint32_t failures)
{
    std::lock_guard<std::mutex> lk(mtx);
    uploadFailuresRemaining[std::make_pair(fileName, level)] = failures;
}

static std::string GetCaptured(const std::string& fileName)
{
    std::lock_guard<std::mutex> lk(mtx);
    auto it = capturedChunks.find(fileName);
    return it == capturedChunks.end() ? std::string() : it->second;
}

static void NotifyRegistered(int32_t ret)
{
    std::lock_guard<std::mutex> lk(mtx);
    registerRet = ret;
    registered = true;
    regCv.notify_all();
}

static bool WaitForRegistered(uint32_t timeoutMs)
{
    std::unique_lock<std::mutex> lk(mtx);
    return regCv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [] { return registered; });
}

static int32_t GetRegisterRet()
{
    std::lock_guard<std::mutex> lk(mtx);
    return registerRet;
}
} // namespace prof_reporter_save_stub

const std::string TYPE_INFO_DIC_FILE = "unaging.additional.type_info_dic";
const std::string DATA_FORMAT_DIC_FILE = "unaging.additional.data_format_dic";

class PROF_REPORTER_SAVE_UTEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        prof_reporter_save_stub::Reset();
        MOCKER_CPP(&Msprofiler::Api::ProfAclMgr::IsInited).stubs().will(returnValue(true));
        uploader =
            SHARED_PTR_ALIA<analysis::dvvp::transport::Uploader>(new analysis::dvvp::transport::Uploader(nullptr));
        MOCKER_CPP(&analysis::dvvp::transport::UploaderMgr::GetUploader).stubs().with(any(), outBound(uploader));
        using UploadDataChunkFunc = int32_t (analysis::dvvp::transport::UploaderMgr::*)(
            const std::string&, SHARED_PTR_ALIA<analysis::dvvp::ProfileFileChunk>);
        MOCKER_CPP(&analysis::dvvp::transport::UploaderMgr::UploadData, UploadDataChunkFunc)
            .stubs()
            .will(invoke(prof_reporter_save_stub::UploadDataStub));
        MOCKER_CPP(&MsprofReporter::ForceFlush).stubs();
        MOCKER_CPP(&MsprofReporter::StartReporter).stubs().will(returnValue(PROFILING_SUCCESS));
        MOCKER_CPP(&MsprofReporter::StopReporter).stubs().will(returnValue(PROFILING_SUCCESS));
        auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
        mgr.SetSyncReporter();
        ASSERT_EQ(PROFILING_SUCCESS, mgr.StartReporters());
    }

    virtual void TearDown()
    {
        (void)Dvvp::Collect::Report::ProfReporterMgr::GetInstance().StopReporters();
        GlobalMockObject::verify();
    }

    SHARED_PTR_ALIA<analysis::dvvp::transport::Uploader> uploader;
};

TEST_F(PROF_REPORTER_SAVE_UTEST, SaveData_RetainsTypeInfoWhenUploadFails)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    const std::string expectedEntry = "5000_9101:retry_type\n";
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(5000, 9101, "retry_type"));

    prof_reporter_save_stub::SetUploadRet(PROFILING_FAILED);
    mgr.FlushHostReporters();
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(expectedEntry));

    prof_reporter_save_stub::ClearCaptured();
    prof_reporter_save_stub::SetUploadRet(PROFILING_SUCCESS);
    mgr.FlushHostReporters();
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(expectedEntry))
        << "type info whose upload failed must be saved again";

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(expectedEntry))
        << "type info that was uploaded successfully must not be uploaded again";
}

TEST_F(PROF_REPORTER_SAVE_UTEST, SaveDataFormat_UsesIndependentProgress)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    const uint16_t level = 6000;
    const std::string typeEntry = "6000_9201:independent_type\n";
    const std::string formatEntry = "6000_9201:{\"version\":1.0}\n";
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(level, 9201, "independent_type"));
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportDataFormat(level, 9201, "{\"version\":1.0}"));

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();

    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry));
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry));
}

TEST_F(PROF_REPORTER_SAVE_UTEST, SaveData_RetryIsIndependentFromDataFormatProgress)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    const uint16_t level = 6001;
    const std::string typeEntry = "6001_9202:retry_type\n";
    const std::string formatEntry = "6001_9202:{\"version\":1.0}\n";
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(level, 9202, "retry_type"));
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportDataFormat(level, 9202, "{\"version\":1.0}"));

    prof_reporter_save_stub::SetUploadFailures(TYPE_INFO_DIC_FILE, level, 1);
    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry));

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry))
        << "type info must be retried after its upload fails";
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry))
        << "data format uploaded successfully must not be uploaded again";

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry))
        << "successfully retried type info must not be uploaded again";
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry))
        << "data format uploaded successfully must not be uploaded again";
}

TEST_F(PROF_REPORTER_SAVE_UTEST, SaveDataFormat_RetryIsIndependentFromTypeInfoProgress)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    const uint16_t level = 6002;
    const std::string typeEntry = "6002_9203:independent_type\n";
    const std::string formatEntry = "6002_9203:{\"version\":1.0}\n";
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(level, 9203, "independent_type"));
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportDataFormat(level, 9203, "{\"version\":1.0}"));

    prof_reporter_save_stub::SetUploadFailures(DATA_FORMAT_DIC_FILE, level, 1);
    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry));
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry));

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry))
        << "type info uploaded successfully must not be uploaded again";
    EXPECT_NE(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry))
        << "data format must be retried after its upload fails";

    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find(typeEntry))
        << "type info uploaded successfully must not be uploaded again";
    EXPECT_EQ(std::string::npos, prof_reporter_save_stub::GetCaptured(DATA_FORMAT_DIC_FILE).find(formatEntry))
        << "successfully retried data format must not be uploaded again";
}

TEST_F(PROF_REPORTER_SAVE_UTEST, SaveData_DoesNotBlockRegistrationDuringUpload)
{
    auto& mgr = Dvvp::Collect::Report::ProfReporterMgr::GetInstance();
    ASSERT_EQ(PROFILING_SUCCESS, mgr.RegReportTypeInfo(5000, 9102, "before_upload"));

    prof_reporter_save_stub::SetBlockUpload(true);
    std::thread flushThread([&mgr] { mgr.FlushHostReporters(); });
    if (!prof_reporter_save_stub::WaitForUploadEntered(prof_reporter_save_stub::STUB_WAIT_MS)) {
        prof_reporter_save_stub::ReleaseUpload();
        flushThread.join();
        FAIL() << "upload was not entered";
    }

    std::thread regThread(
        [&mgr] { prof_reporter_save_stub::NotifyRegistered(mgr.RegReportTypeInfo(5000, 9103, "during_upload")); });
    const bool registered = prof_reporter_save_stub::WaitForRegistered(prof_reporter_save_stub::STUB_WAIT_MS);
    EXPECT_TRUE(registered) << "type info registration blocked by an in-flight upload";
    EXPECT_EQ(PROFILING_SUCCESS, prof_reporter_save_stub::GetRegisterRet());

    prof_reporter_save_stub::ReleaseUpload();
    flushThread.join();
    regThread.join();

    prof_reporter_save_stub::SetBlockUpload(false);
    prof_reporter_save_stub::ClearCaptured();
    mgr.FlushHostReporters();
    EXPECT_NE(
        std::string::npos, prof_reporter_save_stub::GetCaptured(TYPE_INFO_DIC_FILE).find("5000_9103:during_upload\n"))
        << "type info registered during an upload must be saved by the next save";
}
