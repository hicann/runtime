/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <atomic>
#include <fstream>
#include <functional>
#include <thread>
#include "mockcpp/mockcpp.hpp"
#include "dump_manager.h"
#include "utils.h"
#include "common/thread.h"
#include "component/adx_server_manager.h"
#include "rts/rts_snapshot.h"
#include "adx_dump_record.h"
#include "dump_stream_info.h"
#include "dump_exception_stub.h"
#include "operator_dumper.h"
#include "runtime_stub.h"
#include "dump_op_cache.h"
#include "dump_param_pool.h"
#include "adx_datadump_server.h"

using namespace Adx;

static uint32_t GetOpExecuteTimeOut()
{
    uint32_t timeout = 0U;
    (void)rtGetOpExecuteTimeoutV2(&timeout);
    return timeout;
}

static void WaitInterval_stub(uint32_t intervalSec) { (void)intervalSec; }

#define JSON_BASE ADUMP_BASE_DIR "stub/data/json/"
class DumpManagerUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        MOCKER(DumpResourceSafeMap::WaitInterval).stubs().will(invoke(WaitInterval_stub));
        MOCKER(Thread::CreateDetachTaskWithDefaultStack).stubs().will(returnValue(EN_OK));
        MOCKER_CPP(&Adx::AdxServerManager::WaitServerInitted).stubs().will(returnValue(true));
        MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
    }
    virtual void TearDown()
    {
        DumpManager::Instance().Reset();
        // 关 dump 不再清登记缓存（见 Test_M4_UnSetDumpConfig_KeepsRegisteredEntries），
        // 用例间自行复位，避免条目残留污染后续断言。
        DumpOpCache::Instance().Clear();
        // 恢复默认算子超时时间，避免污染其他用例
        (void)rtSetOpExecuteTimeOutWithMs(18U * 60U * 1000U);
        // Reset() 不清理超时调整状态，这里手动复位，避免泄漏到其他用例
        DumpManager::Instance().opTimeoutModified_ = false;
        DumpManager::Instance().originOpExecuteTimeOut_ = 0U;
        GlobalMockObject::verify();
    }
};

// 服务线程等待超时后必须回到未启动态：否则 dumpInitNum_ 仍为 0，下次 Init 不会走
// HasStartedServer 早退，会再起一个服务线程并再等一轮，每失败一轮还多留一个服务线程。
//
// 用裸 TEST 而不是 DumpManagerUtest 夹具：该夹具的 SetUp 里已经把 WaitServerInitted
// 桩成 true，mockcpp 对同一函数先注册先匹配，用例内再桩 false 不生效（GlobalMockObject
// ::reset() 也不行——它会把桩整体清掉，AdxDataDumpServerInit 反而真的把服务线程起起来
// 并初始化成功）。裸 TEST 没有夹具 SetUp，本用例的桩是唯一一份，判定确定。
TEST(DumpManagerTimeoutRollbackTest, Test_DataDumpServerInit_TimeoutRollsBackToNotStarted)
{
    MOCKER(&AdxDumpRecord::HasStartedServer).stubs().will(returnValue(false));
    MOCKER(&AdxDumpRecord::Init).stubs().will(returnValue(static_cast<int32_t>(IDE_DAEMON_OK)));
    MOCKER(&AdxDumpRecord::StartRecord).stubs().will(returnValue(static_cast<int32_t>(IDE_DAEMON_OK)));
    MOCKER_CPP(&Adx::AdxServerManager::WaitServerInitted).stubs().will(returnValue(false));
    // 超时分支内部按 UnInit 的收尾顺序回滚：先停 manager 再停 record
    MOCKER_CPP(&Adx::AdxServerManager::Exit).expects(once()).will(returnValue(static_cast<int32_t>(IDE_DAEMON_OK)));
    MOCKER(&AdxDumpRecord::UnInit).expects(once()).will(returnValue(static_cast<int32_t>(IDE_DAEMON_OK)));

    // 断言主体是上面两条 expects(once())：超时分支必须按 UnInit 的收尾顺序真的回滚。
    // 返回错误码只是表层结论——旧实现同样返回错误码，区别正在于有没有回滚。
    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDataDumpServerInit());

    // 裸 TEST 没有夹具 TearDown，自己收尾，避免桩与 manager 状态泄漏到后续用例
    DumpManager::Instance().Reset();
    GlobalMockObject::verify();
}

TEST_F(DumpManagerUtest, Test_SetDumpConfig)
{
    int32_t ret = DumpManager::Instance().SetDumpConfig(nullptr, 0);
    EXPECT_EQ(ret, ADUMP_FAILED);

    ret = DumpManager::Instance().SetDumpConfig("", 0);
    EXPECT_EQ(ret, ADUMP_FAILED);

    std::string invalidConfigData = ReadFileToString(JSON_BASE "common/bad_path.json");
    ret = DumpManager::Instance().SetDumpConfig(invalidConfigData.c_str(), invalidConfigData.size());
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);

    std::string validConfigData = ReadFileToString(JSON_BASE "common/only_path.json");
    ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_UnSetDumpConfig)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    MOCKER(&DumpSetting::Init).stubs().will(returnValue(ADUMP_FAILED));
    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_FAILED);
}

// datadump 使能时，当前算子超时时间小于阈值，应延长至阈值并备份原值；关闭时恢复
TEST_F(DumpManagerUtest, Test_AdjustAndRestoreOpExecuteTimeOut)
{
    (void)rtSetOpExecuteTimeOutWithMs(300U); // 小于阈值
    DumpManager::Instance().opTimeoutModified_ = false;
    DumpManager::Instance().originOpExecuteTimeOut_ = 0U;

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, true);
    EXPECT_EQ(DumpManager::Instance().originOpExecuteTimeOut_, 300U);
    EXPECT_EQ(GetOpExecuteTimeOut(), OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS);

    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, false);
    EXPECT_EQ(GetOpExecuteTimeOut(), 300U);
}

// datadump 使能时，当前算子超时时间不小于阈值，不修改也不备份
TEST_F(DumpManagerUtest, Test_AdjustOpExecuteTimeOut_NoNeed)
{
    (void)rtSetOpExecuteTimeOutWithMs(OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS + 100U); // 不小于阈值
    DumpManager::Instance().opTimeoutModified_ = false;
    DumpManager::Instance().originOpExecuteTimeOut_ = 0U;

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, false);
    EXPECT_EQ(GetOpExecuteTimeOut(), OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS + 100U);

    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    // 未修改则关闭时不恢复，超时时间保持不变
    EXPECT_EQ(GetOpExecuteTimeOut(), OP_EXECUTE_TIMEOUT_FOR_DATADUMP_MS + 100U);
}

// 获取算子超时时间失败时，调整失败导致使能失败，不备份
TEST_F(DumpManagerUtest, Test_AdjustOpExecuteTimeOut_GetFailed)
{
    MOCKER(rtGetOpExecuteTimeoutV2).stubs().will(returnValue(static_cast<rtError_t>(1)));
    (void)rtSetOpExecuteTimeOutWithMs(300U);
    DumpManager::Instance().opTimeoutModified_ = false;

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_FAILED);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, false);

    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

// 调整时设置算子超时失败，使能失败，应保持未修改状态，不备份原值
TEST_F(DumpManagerUtest, Test_AdjustOpExecuteTimeOut_SetFailed)
{
    (void)rtSetOpExecuteTimeOutWithMs(300U); // 小于阈值
    DumpManager::Instance().opTimeoutModified_ = false;
    DumpManager::Instance().originOpExecuteTimeOut_ = 0U;
    // 设置超时失败，Adjust 应在设置阶段提前返回
    MOCKER(rtSetOpExecuteTimeOutWithMs).stubs().will(returnValue(static_cast<rtError_t>(1)));

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_FAILED);
    // 设置失败时不应标记已修改，也不应备份原值
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, false);
    EXPECT_EQ(DumpManager::Instance().originOpExecuteTimeOut_, 0U);

    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

// 恢复时设置算子超时失败，应保持已修改状态，以便下次关闭时重试
TEST_F(DumpManagerUtest, Test_RestoreOpExecuteTimeOut_SetFailed)
{
    (void)rtSetOpExecuteTimeOutWithMs(300U); // 小于阈值
    DumpManager::Instance().opTimeoutModified_ = false;
    DumpManager::Instance().originOpExecuteTimeOut_ = 0U;

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, true);
    EXPECT_EQ(DumpManager::Instance().originOpExecuteTimeOut_, 300U);

    // 关闭时恢复超时失败，UnSetDumpConfig 应返回失败，并保持已修改状态以便下次关闭时重试
    MOCKER(rtSetOpExecuteTimeOutWithMs).stubs().will(returnValue(static_cast<rtError_t>(1)));
    ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_FAILED);
    EXPECT_EQ(DumpManager::Instance().opTimeoutModified_, true);
    EXPECT_EQ(DumpManager::Instance().originOpExecuteTimeOut_, 300U);
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_WithCapture_Success)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    int64_t data[1024];
    for (int i = 0; i < 1024; i++) {
        data[i] = 0;
    }

    std::vector<TensorInfoV2> tensors;
    TensorInfoV2 tensor;
    tensor.tensorAddr = reinterpret_cast<int64_t*>(data);
    tensor.tensorSize = 1024;
    tensor.placement = TensorPlacement::kOnDeviceHbm;
    tensor.type = TensorType::INPUT;
    tensors.push_back(tensor);

    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);

    std::string mainStreamKey = "1_1";
    auto dumpInfoBefore = DumpResourceSafeMap::Instance().get(mainStreamKey);
    if (dumpInfoBefore != nullptr) {
        DumpResourceSafeMap::Instance().remove(mainStreamKey);
    }

    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    auto dumpInfo = DumpResourceSafeMap::Instance().get(mainStreamKey);
    if (dumpInfo != nullptr) {
        EXPECT_EQ(dumpInfo->opType, "Add");
        EXPECT_EQ(dumpInfo->opName, "add_op");
        EXPECT_EQ(dumpInfo->streamId, 1);
        EXPECT_EQ(dumpInfo->taskId, 1);
        EXPECT_EQ(dumpInfo->deviceId, 0);
        EXPECT_GE(dumpInfo->dumpNumber, 0);
        EXPECT_GE(dumpInfo->timestamp, 0);
        DumpResourceSafeMap::Instance().EnqueueCleanup(mainStreamKey);
    }
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_CaptureRegistersModelCbOnce)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    int64_t data[1024] = {0};
    std::vector<TensorInfoV2> tensors;
    TensorInfoV2 tensor;
    tensor.tensorAddr = reinterpret_cast<int64_t*>(data);
    tensor.tensorSize = 1024;
    tensor.placement = TensorPlacement::kOnDeviceHbm;
    tensor.type = TensorType::INPUT;
    tensors.push_back(tensor);

    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);
    // 全链路覆盖 IsEnableDumpOperatorWithCapture → RegisterModelDestroyCallback：
    // 捕获态由桩置 ACTIVE，model 句柄非空走真实注册路径（非幂等短路）。
    static rtModel_t captureModel = reinterpret_cast<rtModel_t>(0x2000);
    ResetStubModelDestroyRegister();
    SetStubCaptureModel(captureModel);
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_ACTIVE, 0U);

    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    // 同图多次算子：注册按 (model,fn) 去重——runtime 实际只收到一次
    ret = DumpManager::Instance().DumpOperatorV2("Mul", "mul_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 1U);

    // 图销毁：回调擦除占位，句柄复用可重注册
    InvokeStubModelDestroyCallback();
    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 2U);

    SetStubCaptureModel(nullptr);
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_ACTIVE, 0U);
    ResetStubModelDestroyRegister();
    DumpManager::Instance().UnSetDumpConfig();
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_WithCapture_NullStream)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    std::vector<TensorInfoV2> tensors;
    rtStream_t stream = nullptr;
    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_FAILED);
}

TEST_F(DumpManagerUtest, Test_GetDumpInfoFromMap_CreateNew)
{
    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;

    DumpInfoParams params = {"test_key_123", inputTensors, outputTensors, "Add", "test_op", 0, 0, 0, 0, 0, ""};
    int32_t ret = GetDumpInfoFromMap(params);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    auto dumpInfo = DumpResourceSafeMap::Instance().get("test_key_123");
    EXPECT_NE(dumpInfo, nullptr);
    EXPECT_EQ(dumpInfo->mainStreamKey, "test_key_123");
    EXPECT_EQ(dumpInfo->opType, "Add");
    EXPECT_EQ(dumpInfo->opName, "test_op");

    DumpResourceSafeMap::Instance().EnqueueCleanup("test_key_123");
    DumpResourceSafeMap::Instance().waitAndClear();
}

TEST_F(DumpManagerUtest, Test_GetDumpInfoFromMap_ReuseExisting)
{
    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;

    DumpInfoParams params1 = {"test_key_456", inputTensors, outputTensors, "Add", "test_op", 0, 0, 0, 0, 0, ""};
    int32_t ret1 = GetDumpInfoFromMap(params1);
    ASSERT_EQ(ret1, ADUMP_SUCCESS);

    auto dumpInfo1 = DumpResourceSafeMap::Instance().get("test_key_456");
    ASSERT_NE(dumpInfo1, nullptr);

    DumpInfoParams params2 = {"test_key_456", inputTensors, outputTensors, "Mul", "test_op2", 0, 0, 0, 0, 0, ""};
    int32_t ret2 = GetDumpInfoFromMap(params2);
    EXPECT_EQ(ret2, ADUMP_SUCCESS);

    auto dumpInfo2 = DumpResourceSafeMap::Instance().get("test_key_456");
    EXPECT_EQ(dumpInfo1.get(), dumpInfo2.get());
    EXPECT_EQ(dumpInfo2->opType, "Add");
    EXPECT_EQ(dumpInfo2->opName, "test_op");

    DumpResourceSafeMap::Instance().EnqueueCleanup("test_key_456");
    DumpResourceSafeMap::Instance().waitAndClear();
}

TEST_F(DumpManagerUtest, Test_UnSetDumpConfig_ClearsResourceMap)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    // Create some dump info
    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;
    DumpInfoParams params = {"test_key_789", inputTensors, outputTensors, "Add", "test_op", 0, 0, 0, 0, 0, ""};
    ret = GetDumpInfoFromMap(params);
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    EXPECT_EQ(DumpResourceSafeMap::Instance().size(), 1);

    // Enqueue cleanup for the key
    DumpResourceSafeMap::Instance().EnqueueCleanup("test_key_789");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    EXPECT_EQ(DumpResourceSafeMap::Instance().size(), 0);
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_WithCapture_MultipleTensors)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    int64_t data[3][1024];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 1024; j++) {
            data[i][j] = 0;
        }
    }

    std::vector<TensorInfoV2> tensors;
    for (int i = 0; i < 3; i++) {
        TensorInfoV2 tensor;
        tensor.tensorAddr = reinterpret_cast<int64_t*>(data[i]);
        tensor.tensorSize = 1024;
        tensor.placement = TensorPlacement::kOnDeviceHbm;
        tensor.type = (i % 2 == 0) ? TensorType::INPUT : TensorType::OUTPUT;
        tensors.push_back(tensor);
    }

    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);
    ret = DumpManager::Instance().DumpOperatorV2("Mul", "mul_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_WithCapture_EmptyTensors)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    std::vector<TensorInfoV2> tensors;
    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);
    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_CaptureWithStatusMode_SkipDump)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    MOCKER(rtStreamGetCaptureInfo).stubs().will(returnValue(0));

    int64_t data[1024];
    for (int i = 0; i < 1024; i++) {
        data[i] = 0;
    }

    std::vector<TensorInfoV2> tensors;
    TensorInfoV2 tensor;
    tensor.tensorAddr = reinterpret_cast<int64_t*>(data);
    tensor.tensorSize = 1024;
    tensor.placement = TensorPlacement::kOnDeviceHbm;
    tensor.type = TensorType::INPUT;
    tensors.push_back(tensor);

    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);

    std::string mainStreamKey = "1_1";
    auto dumpInfoBefore = DumpResourceSafeMap::Instance().get(mainStreamKey);
    if (dumpInfoBefore != nullptr) {
        DumpResourceSafeMap::Instance().remove(mainStreamKey);
    }

    ret = DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    auto dumpInfo = DumpResourceSafeMap::Instance().get(mainStreamKey);
    EXPECT_EQ(dumpInfo, nullptr);
}

TEST_F(DumpManagerUtest, Test_DumpOperatorWithCfg_CaptureWithStatsMode_SkipDump)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size()), ADUMP_SUCCESS);

    int64_t data[1024] = {};
    TensorInfo tensor = {};
    tensor.tensorAddr = data;
    tensor.tensorSize = sizeof(data);
    tensor.placement = TensorPlacement::kOnDeviceHbm;
    tensor.type = TensorType::INPUT;

    DumpCfg dumpCfg = {};
    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);
    EXPECT_EQ(DumpManager::Instance().DumpOperatorWithCfg("Add", "add_op", {tensor}, stream, dumpCfg), ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_RegisterSnapShotCallback_OK)
{
    DumpManager::Instance().snapCbkRegistered_ = false;
    DumpManager::Instance().RegisterSnapShotCallback();
    EXPECT_EQ(DumpManager::Instance().snapCbkRegistered_, true);
}

TEST_F(DumpManagerUtest, Test_RegisterSnapShotCallback_Failture)
{
    MOCKER(rtSnapShotCallbackRegister).stubs().will(returnValue(1)).then(returnValue(207000));
    DumpManager::Instance().snapCbkRegistered_ = false;
    DumpManager::Instance().RegisterSnapShotCallback();
    EXPECT_EQ(DumpManager::Instance().snapCbkRegistered_, false);

    DumpManager::Instance().RegisterSnapShotCallback();
    EXPECT_EQ(DumpManager::Instance().snapCbkRegistered_, false);
}

static rtModel_t MakeCaptureModel()
{
    static uintptr_t modelTag = 0x1000;
    modelTag++;
    return reinterpret_cast<rtModel_t>(modelTag);
}

// 同 model 连续注册 N 次只实际注册 1 次（runtime (model,fn) 去重语义，
// 断言 rtModelDestroyRegisterCallback 实际被调 1 次，回归 EE1017 刷屏问题）
TEST_F(DumpManagerUtest, Test_RegisterModelDestroyCallback_DedupSameModel)
{
    ResetStubModelDestroyRegister();
    rtModel_t model = MakeCaptureModel();
    ASSERT_TRUE(DumpManager::RegisterModelDestroyCallback(model));
    EXPECT_TRUE(DumpManager::RegisterModelDestroyCallback(model)); // 重复：幂等静默成功
    EXPECT_TRUE(DumpManager::RegisterModelDestroyCallback(model)); // 第三次：仍幂等
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 1U);             // runtime 实际只收到 1 次注册
    // 图销毁：回调触发后擦除，句柄复用（新图拿到同句柄）可重新注册
    InvokeStubModelDestroyCallback();
    ASSERT_TRUE(DumpManager::RegisterModelDestroyCallback(model)); // 句柄复用场景
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 2U);
    ResetStubModelDestroyRegister();
}

// 不同 model 各注册一次（runtime 语义是每 model 的 fn 集合，跨图不能互相挤占）
TEST_F(DumpManagerUtest, Test_RegisterModelDestroyCallback_DistinctModels)
{
    ResetStubModelDestroyRegister();
    rtModel_t modelA = MakeCaptureModel();
    rtModel_t modelB = MakeCaptureModel();
    ASSERT_TRUE(DumpManager::RegisterModelDestroyCallback(modelA));
    ASSERT_TRUE(DumpManager::RegisterModelDestroyCallback(modelB));
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 2U);
    // stub 只保存最近一次注册（modelB）：触发的是 B 的回调、被擦除的是 B 的占位，
    // A 的注册仍在（与下方断言对应）；跨图隔离由"擦除只作用于触发回调的那个句柄"承担。
    InvokeStubModelDestroyCallback();
    EXPECT_TRUE(DumpManager::RegisterModelDestroyCallback(modelB)); // B 占位已擦除：可重新注册（计数+1）
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 3U);
    // A 未触发销毁仍占位，未被 B 的销毁波及；B 自身刚注册过，重复注册仍幂等（计数不变）。
    EXPECT_TRUE(DumpManager::RegisterModelDestroyCallback(modelB));
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 3U);
    ResetStubModelDestroyRegister();
}

// 注册失败回滚：占位被擦除，下次重试能真正再调 runtime 注册
TEST_F(DumpManagerUtest, Test_RegisterModelDestroyCallback_FailureRollback)
{
    ResetStubModelDestroyRegister();
    rtModel_t model = MakeCaptureModel();
    SetStubModelDestroyRegisterResult(1);                          // EE1017 等失败注入
    EXPECT_FALSE(DumpManager::RegisterModelDestroyCallback(model));
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 1U);             // runtime 被调过但失败
    SetStubModelDestroyRegisterResult(0);
    ASSERT_TRUE(DumpManager::RegisterModelDestroyCallback(model)); // 回滚后重试成功
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 2U);
    ResetStubModelDestroyRegister();
}

// 非法入参：空句柄直接拒绝，不产生注册调用
TEST_F(DumpManagerUtest, Test_RegisterModelDestroyCallback_NullModel)
{
    ResetStubModelDestroyRegister();
    EXPECT_FALSE(DumpManager::RegisterModelDestroyCallback(nullptr));
    EXPECT_EQ(GetStubModelDestroyRegisterCount(), 0U);
    ResetStubModelDestroyRegister();
}

static int32_t g_callbackInvoked = 0;

static int32_t CallbackWithLockAccess(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    g_callbackInvoked++;
    const char* path = DumpManager::Instance().GetDataDumpPath();
    return 0;
}

TEST_F(DumpManagerUtest, Test_StartDumpArgs_CallbackNoDeadlock)
{
    g_callbackInvoked = 0;

    int32_t ret = DumpManager::Instance().RegisterCallback(1001, CallbackWithLockAccess, CallbackWithLockAccess);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    std::string dumpPath = "./llt_test_dump_args";
    system("rm -rf ./llt_test_dump_args");

    ret = DumpManager::Instance().StartDumpArgs(dumpPath);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    EXPECT_EQ(g_callbackInvoked, 3);

    ret = DumpManager::Instance().StopDumpArgs();
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    DumpManager::Instance().StopDataDumpServer();
    DumpManager::Instance().opInfoRecordPath_.clear();
    system("rm -rf ./llt_test_dump_args");
}

TEST_F(DumpManagerUtest, Test_RegisterExceptionDumpCallback_Null)
{
    int32_t ret = DumpManager::Instance().RegisterExceptionDumpCallback(nullptr);
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);
}

TEST_F(DumpManagerUtest, Test_RegisterExceptionDumpCallback_Success)
{
    int32_t ret = DumpManager::Instance().RegisterExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_UnregisterExceptionDumpCallback_Null)
{
    int32_t ret = DumpManager::Instance().UnregisterExceptionDumpCallback(nullptr);
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);
}

TEST_F(DumpManagerUtest, Test_UnregisterExceptionDumpCallback_Success)
{
    int32_t ret = DumpManager::Instance().RegisterExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    ret = DumpManager::Instance().UnregisterExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(DumpManagerUtest, Test_UnregisterExceptionDumpCallback_NotFound)
{
    int32_t ret = DumpManager::Instance().UnregisterExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

// 桩内流状态控制接口（实现于 runtime_stub.cpp）

TEST_F(DumpManagerUtest, Test_DumpOperatorV2_PersistentStream_DeferSync)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);

    // 入口capture分流按普通流处理，下沉流判定由OperatorDumper内部守卫生效
    MOCKER(rtStreamGetCaptureInfo).stubs().will(returnValue(-1));
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_NONE, RT_STREAM_PERSISTENT);

    int64_t data[1024] = {0};
    std::vector<TensorInfoV2> tensors;
    TensorInfoV2 tensor;
    tensor.tensorAddr = reinterpret_cast<int64_t*>(data);
    tensor.tensorSize = sizeof(data);
    tensor.placement = TensorPlacement::kOnDeviceHbm;
    tensor.type = TensorType::INPUT;
    tensors.push_back(tensor);

    rtStream_t stream = reinterpret_cast<rtStream_t>(0x1);
    MOCKER(rtStreamSynchronize).expects(never());
    EXPECT_EQ(DumpManager::Instance().DumpOperatorV2("Add", "add_op", tensors, stream), ADUMP_SUCCESS);

    OperatorDumper::FreeDevMemCache();
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_ACTIVE, 0U);
}

// ── 流状态回调接线 ──
// 注册时机：SetDumpConfig 开 dump（datadump status=on）→ 回调进桩；幂等（二次 Set 不重复注册）。
TEST_F(DumpManagerUtest, Test_M4_StreamStateCallback_RegisterOnSetDumpConfig)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    int32_t ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);
    ASSERT_NE(GetStubStreamStateCallback(), nullptr); // 开 dump 即注册

    // 幂等：重复 SetDumpConfig 不重复注册（桩记录同一指针）
    ret = DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size());
    ASSERT_EQ(ret, ADUMP_SUCCESS);
    rtStreamStateCallback first = GetStubStreamStateCallback();

    DumpManager::Instance().UnSetDumpConfig();
    // 关 dump 不注销（runtime 无注销接口，回调残留为既定行为）——指针仍在
    EXPECT_NE(GetStubStreamStateCallback(), nullptr);
    EXPECT_EQ(GetStubStreamStateCallback(), first);
}

// 回调语义：流销毁前（isCreate=false）按 (deviceId, streamId) 删登记条目；isCreate=true 不动表。
// 桩侧 rtsStreamGetId 恒回 1、rtGetDevice 恒回 0——手动预登记 (dev=0, stream=1) 一条，触发后应消失。
TEST_F(DumpManagerUtest, Test_M4_StreamStateCallback_DestroyRecyclesEntry)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 1U; // 与桩的 rtsStreamGetId 返回值对齐
    entry.taskId = 42U;
    entry.opName = "M4Cb";
    DumpOpCache::Instance().Register(entry);
    ASSERT_EQ(DumpOpCache::Instance().Size(), 1U);

    // 回收按 rtGetDevice 的当前设备号匹配；显式固定为 0（与预登记条目对齐），
    // 不依赖桩的默认值——查不到设备号时实现会跳过回收。
    MOCKER(rtGetDevice).stubs().will(invoke([](int32_t* devId) -> rtError_t {
        if (devId != nullptr) {
            *devId = 0;
        }
        return RT_ERROR_NONE;
    }));
    rtStreamStateCallback cb = GetStubStreamStateCallback();
    ASSERT_NE(cb, nullptr);
    cb(reinterpret_cast<rtStream_t>(0x1), true); // 创建通知：不消费
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U);

    cb(reinterpret_cast<rtStream_t>(0x1), false); // 销毁前通知：删桶
    EXPECT_EQ(DumpOpCache::Instance().Size(), 0U);
}

// 回收回调查不到当前设备号：不能猜 0 兜底删（非 0 卡上的流销毁必然走到这里，
// 猜 0 会误删设备 0 上同 streamId 的在途条目）。跳过回收，条目留给容量兜底淘汰。
TEST_F(DumpManagerUtest, Test_M4_StreamStateCallback_UnknownDeviceKeepsEntries)
{
    DumpOpCache::Instance().Clear(); // 独立起点：本用例只关心自己的条目
    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 1U;
    entry.taskId = 43U;
    entry.opName = "M4CbUnknownDev";
    DumpOpCache::Instance().Register(entry);
    ASSERT_EQ(DumpOpCache::Instance().Size(), 1U);

    MOCKER(rtGetDevice).stubs().will(returnValue(static_cast<rtError_t>(-1)));
    rtStreamStateCallback cb = GetStubStreamStateCallback();
    ASSERT_NE(cb, nullptr);
    cb(reinterpret_cast<rtStream_t>(0x1), false);
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U); // 设备号未知：跳过回收，不误删
    DumpOpCache::Instance().Clear();               // 不把条目留给后续用例
}

// 关 dump 不清登记缓存：关 dump 时设备侧仍可能有在途/重发的回传包，清表会让它们反查
// MISS、本轮数据丢失。条目跟流/图销毁回调回收，残留由容量护栏淘汰。
TEST_F(DumpManagerUtest, Test_M4_UnSetDumpConfig_KeepsRegisteredEntries)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size()), ADUMP_SUCCESS);

    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 7U;
    entry.taskId = 99U;
    DumpOpCache::Instance().Register(entry);
    ASSERT_EQ(DumpOpCache::Instance().Size(), 1U);

    EXPECT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U);                 // 关 dump 不清表
    DumpOpCache::Entry out{};
    EXPECT_TRUE(DumpOpCache::Instance().Lookup(0U, 7U, 99U, out)); // 残留回传仍可反查
}

// 开 dump 不失效已登记条目：重复 aclmdlSetDump 是支持的场景（换 tensor/stats/overflow），
// 若在 SetDumpConfig 里递增会话代号，本会话已登记、尚待回传的条目会被判 MISS。
TEST_F(DumpManagerUtest, Test_M4_SetDumpConfigKeepsRegisteredEntries)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 7U;
    entry.taskId = 99U;
    DumpOpCache::Instance().Register(entry);
    DumpOpCache::Entry out{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 7U, 99U, out)); // 同会话命中

    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(validConfigData.c_str(), validConfigData.size()), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpOpCache::Instance().Lookup(0U, 7U, 99U, out)); // 重开 dump 不失效既有条目
    EXPECT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 99U, out));

    DumpOpCache::Entry fresh{};
    fresh.deviceId = 0U;
    fresh.streamId = 7U;
    fresh.taskId = 99U;                                            // 同键：模拟 persistent 流复用
    DumpOpCache::Instance().Register(fresh);
    EXPECT_TRUE(DumpOpCache::Instance().Lookup(0U, 7U, 99U, out)); // 新登记同样命中
}
