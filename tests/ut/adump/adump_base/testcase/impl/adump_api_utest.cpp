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
#include "mockcpp/mockcpp.hpp"
#include <thread>
#include "adump_concurrent_test_util.h"
#include <fstream>
#include <cassert>
#include <filesystem>
#include "case_workspace.h"
#include "dump_file_checker.h"
#include "acl_op.h"
#include "adump_pub.h"
#include "adump_api.h"
#include "sys_utils.h"
#include "dump_manager.h"
#include "component/adx_server_manager.h"
#include "operator_dumper.h"
#include "dump_file.h"
#include "acl/acl_base.h"
#include "acl/acl_dump.h"
#include "sys_utils.h"
#include "common/file.h"
#include "common/path.h"
#include "common/thread.h"
#include "utils.h"
#include "error_manager_stub.h"
#include "dump_exception_stub.h"

using namespace Adx;
#define JSON_BASE ADUMP_BASE_DIR "stub/data/json/"

// test adump_api.cpp
// test dump_manager.cpp
class AdumpApiUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        MOCKER(Thread::CreateDetachTaskWithDefaultStack).stubs().will(returnValue(EN_OK));
        MOCKER_CPP(&Adx::AdxServerManager::WaitServerInitted).stubs().will(returnValue(true));
        ClearCallbacks();
    }
    virtual void TearDown()
    {
        DumpManager::Instance().Reset();
        ClearCallbacks();
        GlobalMockObject::verify();
    }

    // 回调表是进程级单例、Reset() 不清：Test_Invalid_Callback_* 会用未注册的 module 100 触发
    // HandleDumpEvent，回调表里因此留下一条空回调；后续用例调 StopDumpArgs 遍历回调表时会把它
    // 取出来解引用，直接段错误。用例间必须复位。
    static void ClearCallbacks()
    {
        DumpManager::Instance().enableCallbackFunc_.clear();
        DumpManager::Instance().disableCallbackFunc_.clear();
    }

    void EnableOperatorDump();
};

void AdumpApiUtest::EnableOperatorDump()
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_EnableOperatorDump)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), true);
    uint64_t dumpSwitch = 0;
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR, dumpSwitch), true);
    EXPECT_EQ(dumpSwitch, dumpConf.dumpSwitch);
}

TEST_F(AdumpApiUtest, Test_EnableOperatorDumpDsmiFail)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    MOCKER(rtGetDeviceIDs).stubs().will(returnValue((rtError_t)1));
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), true);
    uint64_t dumpSwitch = 0;
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR, dumpSwitch), true);
    EXPECT_EQ(dumpSwitch, dumpConf.dumpSwitch);
}

TEST_F(AdumpApiUtest, Test_EnableOperatorDumpStats)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "stats";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), true);
    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_EnableOperatorOverflowDump)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OP_OVERFLOW), true);
    dumpConf.dumpStatus = "off";
    dumpConf.dumpSwitch = 0;
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OP_OVERFLOW), false);
}

TEST_F(AdumpApiUtest, Test_EnableOperatorOverflowDump_With_Geoptions)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    // GE options: Set dumpSwitch with zero
    dumpConf.dumpSwitch = 0U;
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OP_OVERFLOW), true);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OP_OVERFLOW), 0U);
    dumpConf.dumpStatus = "off";
    dumpConf.dumpSwitch = 0U;
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OP_OVERFLOW), false);
}

TEST_F(AdumpApiUtest, Test_DisableOperatorDump)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "";
    dumpConf.dumpStatus = "off";
    dumpConf.dumpMode = "";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_DisableOperatorOverflowDump)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "";
    dumpConf.dumpStatus = "off";
    dumpConf.dumpMode = "";
    dumpConf.dumpSwitch = 0;
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OP_OVERFLOW), false);
}

TEST_F(AdumpApiUtest, Test_SetOperatorDumpConf_fail)
{
    DumpConfig invalidDumpConf;

    // invalid dump status
    invalidDumpConf.dumpPath = "/path/to/dump/";
    invalidDumpConf.dumpStatus = "invalid";
    invalidDumpConf.dumpMode = "all";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, invalidDumpConf), ADUMP_FAILED);

    // invalid dump mode
    invalidDumpConf.dumpPath = "/path/to/dump/";
    invalidDumpConf.dumpStatus = "on";
    invalidDumpConf.dumpMode = "invalid";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, invalidDumpConf), ADUMP_FAILED);

    // invalid dump path
    invalidDumpConf.dumpPath = "";
    invalidDumpConf.dumpStatus = "on";
    invalidDumpConf.dumpMode = "all";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, invalidDumpConf), ADUMP_FAILED);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_SetOperatorOverflowDumpConf_fail)
{
    DumpConfig invalidDumpConf;

    // invalid dump status
    invalidDumpConf.dumpPath = "/path/to/dump/";
    invalidDumpConf.dumpStatus = "invalid";
    invalidDumpConf.dumpMode = "all";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, invalidDumpConf), ADUMP_FAILED);

    // invalid dump path
    invalidDumpConf.dumpPath = "";
    invalidDumpConf.dumpStatus = "on";
    invalidDumpConf.dumpMode = "all";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OP_OVERFLOW, invalidDumpConf), ADUMP_FAILED);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensor_with_DumpStatus_off)
{
    DumpConfig dumpConf;
    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    aclrtStream stream = (aclrtStream)0x1234;
    MOCKER(rtStreamGetCaptureInfo).stubs().will(returnValue(0));
    EXPECT_EQ(AdumpDumpTensor("AdumpDumpTensor", "DumpStatus_off", {}, stream), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpDumpTensorV2("AdumpDumpTensor", "DumpStatus_off", {}, stream), ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensor_With_Launch_Error)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/Test_AdumpDumpTensor_With_Launch_Error";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "data";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);

    MOCKER(rtStreamGetCaptureInfo).stubs().will(returnValue(-1));
    MOCKER(&OperatorDumper::Launch).stubs().will(returnValue(ADUMP_FAILED));
    std::vector<TensorInfo> tensors;
    TensorInfo tensor1;
    tensor1.type = TensorType::INPUT;
    tensor1.placement = TensorPlacement::kOnDeviceHbm;
    tensor1.tensorAddr = (int64_t*)0x1111;
    tensor1.tensorSize = 1;
    tensors.push_back(tensor1);
    DumpCfg dumpcfg{nullptr, 0};
    aclrtStream stream = (aclrtStream)0x1234;
    EXPECT_EQ(AdumpDumpTensor("AdumpDumpTensor", "Launch_Error", tensors, stream), ADUMP_FAILED);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensorWithCfg_With_DumpStatus_Off)
{
    DumpConfig dumpConf;
    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    aclrtStream stream = (aclrtStream)0x1234;
    DumpCfg dumpcfg{nullptr, 0};
    EXPECT_EQ(AdumpDumpTensorWithCfg("Conv2D", "op_name", {}, stream, dumpcfg), ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensorWithCfg_With_DumpCfg_Invalid)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/Test_AdumpDumpTensorWithCfg_With_DumpCfg_Invalid";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "stats";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);

    aclrtStream stream = (aclrtStream)0x1234;
    DumpCfg dumpcfg{nullptr, 1};
    EXPECT_EQ(AdumpDumpTensorWithCfg("AdumpDumpTensorWithCfg", "DumpCfg_Invalid", {}, stream, dumpcfg), ADUMP_FAILED);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensorWithCfg_With_Tensor_Empty)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/Test_AdumpDumpTensorWithCfg_With_Tensor_Empty";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "stats";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);

    aclrtStream stream = (aclrtStream)0x1234;
    DumpCfg dumpcfg{nullptr, 0};
    EXPECT_EQ(AdumpDumpTensorWithCfg("AdumpDumpTensorWithCfg", "Tensor_Empty", {}, stream, dumpcfg), ADUMP_SUCCESS);

    std::vector<TensorInfo> tensors;
    TensorInfo tensor1;
    tensor1.type = TensorType::INPUT;
    tensor1.placement = TensorPlacement::kOnHost;
    tensor1.tensorAddr = (int64_t*)0x1234;
    tensor1.tensorSize = 1;

    TensorInfo tensor2;
    tensor2.type = TensorType::OUTPUT;
    tensor2.placement = TensorPlacement::kOnDeviceHbm;
    tensor2.tensorAddr = nullptr;
    tensor2.tensorSize = 1;

    TensorInfo tensor3;
    tensor3.type = TensorType::OUTPUT;
    tensor3.placement = TensorPlacement::kOnDeviceHbm;
    tensor3.tensorAddr = (int64_t*)0x1234;
    tensor3.tensorSize = 0;

    tensors.push_back(tensor1);
    tensors.push_back(tensor2);
    tensors.push_back(tensor3);
    EXPECT_EQ(
        AdumpDumpTensorWithCfg("AdumpDumpTensorWithCfg", "Tensor_Empty", tensors, stream, dumpcfg), ADUMP_SUCCESS);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensorWithCfg_With_Capture_Error)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/Test_AdumpDumpTensorWithCfg_With_Capture_Error";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "data";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);

    std::vector<TensorInfo> tensors;
    TensorInfo tensor1;
    tensor1.type = TensorType::INPUT;
    tensor1.placement = TensorPlacement::kOnDeviceHbm;
    tensor1.tensorAddr = (int64_t*)0x1234;
    tensor1.tensorSize = 1;
    tensors.push_back(tensor1);

    aclrtStream stream = (aclrtStream)0x0;
    DumpCfg dumpcfg{nullptr, 0};
    EXPECT_EQ(
        AdumpDumpTensorWithCfg("AdumpDumpTensorWithCfg", "Capture_Error", tensors, stream, dumpcfg), ADUMP_FAILED);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpDumpTensorWithCfg_With_Launch_Error)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/Test_AdumpDumpTensorWithCfg_With_Launch_Error";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    dumpConf.dumpData = "data";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);

    MOCKER(rtStreamGetCaptureInfo).stubs().will(returnValue(-1));
    MOCKER(&OperatorDumper::LaunchWithCfg).stubs().will(returnValue(ADUMP_FAILED));
    std::vector<TensorInfo> tensors;
    TensorInfo tensor1;
    tensor1.type = TensorType::INPUT;
    tensor1.placement = TensorPlacement::kOnDeviceHbm;
    tensor1.tensorAddr = (int64_t*)0x1111;
    tensor1.tensorSize = 1;
    tensors.push_back(tensor1);
    DumpCfg dumpcfg{nullptr, 0};
    aclrtStream stream = (aclrtStream)0x1234;
    EXPECT_EQ(AdumpDumpTensorWithCfg("AdumpDumpTensorWithCfg", "Launch_Error", tensors, stream, dumpcfg), ADUMP_FAILED);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::OPERATOR), false);
}

TEST_F(AdumpApiUtest, Test_AdumpAddExceptionOperatorInfo)
{
    uint32_t testId = 10U;
    OperatorInfo opInfo;
    opInfo.agingFlag = false;
    opInfo.taskId = testId;
    opInfo.streamId = testId;
    opInfo.deviceId = testId;
    TensorInfo tensor;
    tensor.type = TensorType::INPUT;
    tensor.addrType = AddressType::TRADITIONAL;
    tensor.shape.push_back(10);
    tensor.originShape.push_back(10);
    opInfo.tensorInfos.push_back(tensor);

    EXPECT_EQ(AdumpAddExceptionOperatorInfo(opInfo), ADUMP_SUCCESS);
    EXPECT_NE(
        DumpManager::Instance().exceptionDumper_.residentOperators_.find(testId),
        DumpManager::Instance().exceptionDumper_.residentOperators_.end());
    EXPECT_EQ(AdumpDelExceptionOperatorInfo(testId, testId), ADUMP_SUCCESS);
    EXPECT_EQ(
        DumpManager::Instance().exceptionDumper_.residentOperators_.find(testId),
        DumpManager::Instance().exceptionDumper_.residentOperators_.end());
}

TEST_F(AdumpApiUtest, Test_AdumpAddExceptionOperatorInfoV2)
{
    uint32_t testId = 11U;
    OperatorInfoV2 opInfo;
    opInfo.agingFlag = false;
    opInfo.taskId = testId;
    opInfo.streamId = testId;
    opInfo.deviceId = testId;
    TensorInfoV2 tensor;
    tensor.type = TensorType::INPUT;
    tensor.addrType = AddressType::TRADITIONAL;
    tensor.shape.push_back(11);
    tensor.originShape.push_back(11);
    opInfo.tensorInfos.push_back(tensor);

    EXPECT_EQ(AdumpAddExceptionOperatorInfoV2(opInfo), ADUMP_SUCCESS);
    EXPECT_NE(
        DumpManager::Instance().exceptionDumper_.residentOperators_.find(testId),
        DumpManager::Instance().exceptionDumper_.residentOperators_.end());
    EXPECT_EQ(AdumpDelExceptionOperatorInfo(testId, testId), ADUMP_SUCCESS);
    EXPECT_EQ(
        DumpManager::Instance().exceptionDumper_.residentOperators_.find(testId),
        DumpManager::Instance().exceptionDumper_.residentOperators_.end());
}

////////////// test exception dump //////////////////////
class RuntimeExceptionCallback {
public:
    static RuntimeExceptionCallback& Instance()
    {
        static RuntimeExceptionCallback inst;
        return inst;
    }

    rtTaskFailCallback& MutableCallback() { return callback_; }

    void Invoke(rtExceptionInfo* const exception)
    {
        if (callback_) {
            callback_(exception);
        }
    }

private:
    rtTaskFailCallback callback_;
};

static rtError_t rtRegTaskFailCallbackByModuleStub(const char_t* moduleName, rtTaskFailCallback callback)
{
    RuntimeExceptionCallback::Instance().MutableCallback() = callback;
    return RT_ERROR_NONE;
}

uint64_t mmGetClockMonotonicTime()
{
    mmTimespec now = mmGetTickCount();
    return (static_cast<uint64_t>(now.tv_sec) * 1000000000) + static_cast<uint64_t>(now.tv_nsec);
}

TEST_F(AdumpApiUtest, Test_ArgsException_AdumpGetDFXInfoAddr)
{
    constexpr uint64_t MAGIC_NUM = 0xA5A5A5A500000000;
    constexpr uint64_t FLIP_NUM_MASK = 0b01111111;
    constexpr uint16_t FLIP_NUM_SHIFT_BITS = 24;
    constexpr uint16_t RESERVE_SPACE = 2;
    constexpr uint64_t STATIC_BUFFER_ID = 0x080000000;
    std::atomic<uint64_t> dynamicWriteIdx{0};
    std::atomic<uint64_t> staticWriteIdx{0};
    // 环形写游标是进程级静态量（g_dynamicWriteIdx / g_staticWriteIdx），前面用例可能已经消费
    // 过若干格——原来直接假设从 0 起步，单独跑与全量跑结论不同。atomicIndex 的高位翻圈号 +
    // 低位偏移可反解出当前游标，这里以它作为本用例的基线。
    auto CursorFromIndex = [](uint64_t index, uint64_t chunkSize) {
        const uint64_t flipNum = (index >> FLIP_NUM_SHIFT_BITS) & FLIP_NUM_MASK;
        const uint64_t offset = index & 0xFFFFFFULL; // 偏移量 < 2^20，低 24 位足够且不含 MAGIC 高位
        return flipNum * chunkSize + offset;
    };

    uint64_t dynamicIndex = 0;
    uint64_t staticIndex = 0;
    DumpConfig DumpConf;
    DumpConf.dumpPath = "";
    DumpConf.dumpStatus = "on";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, DumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::ARGS_EXCEPTION), true);

    // 探测一次（space=1）反解出当前游标起点；探测本身已消费 1+RESERVE_SPACE 格，需补回。
    uint64_t probeIndex = 0;
    (void)AdumpGetDFXInfoAddrForDynamic(1, probeIndex);
    dynamicWriteIdx.store(CursorFromIndex(probeIndex, DYNAMIC_RING_CHUNK_SIZE) + 1 + RESERVE_SPACE);
    (void)AdumpGetDFXInfoAddrForStatic(1, probeIndex);
    staticWriteIdx.store(CursorFromIndex(probeIndex, STATIC_RING_CHUNK_SIZE) + 1 + RESERVE_SPACE);

    for (int32_t i = 0; i < 6000; i++) {
        uint32_t needSpace = (i % DFX_MAX_TENSOR_NUM) + 1;
        uint64_t* dynamicAddr = static_cast<uint64_t*>(AdumpGetDFXInfoAddrForDynamic(needSpace, dynamicIndex));
        uint64_t* staticAddr = static_cast<uint64_t*>(AdumpGetDFXInfoAddrForStatic(needSpace, staticIndex));
        uint64_t writeCursor = dynamicWriteIdx.fetch_add(needSpace + 2);
        uint64_t flipNum = writeCursor / DYNAMIC_RING_CHUNK_SIZE;
        uint64_t offset = writeCursor % DYNAMIC_RING_CHUNK_SIZE;
        uint64_t atomicIndex = MAGIC_NUM | ((flipNum & FLIP_NUM_MASK) << FLIP_NUM_SHIFT_BITS) | offset;
        EXPECT_EQ(dynamicIndex, atomicIndex);
        EXPECT_EQ(dynamicIndex, *(dynamicAddr - 1));
        uint32_t space = *(dynamicAddr - 2) & 0x0FFFFFFFF;
        EXPECT_EQ(space, needSpace);

        writeCursor = staticWriteIdx.fetch_add(needSpace + 2);
        flipNum = writeCursor / STATIC_RING_CHUNK_SIZE;
        offset = writeCursor % STATIC_RING_CHUNK_SIZE;
        atomicIndex = MAGIC_NUM | STATIC_BUFFER_ID | ((flipNum & FLIP_NUM_MASK) << FLIP_NUM_SHIFT_BITS) | offset;
        EXPECT_EQ(staticIndex, atomicIndex);
        EXPECT_EQ(staticIndex, *(staticAddr - 1));
        space = *(staticAddr - 2) & 0x0FFFFFFFF;
        EXPECT_EQ(space, needSpace);
    }

    auto addr1 = AdumpGetDFXInfoAddrForDynamic(1000, dynamicIndex);
    auto addr2 = AdumpGetDFXInfoAddrForDynamic(300, dynamicIndex);
    auto addr3 = AdumpGetDFXInfoAddrForDynamic(50, dynamicIndex);
    EXPECT_EQ(1002, (reinterpret_cast<uint64_t>(addr2) - reinterpret_cast<uint64_t>(addr1)) / sizeof(uint64_t));
    EXPECT_EQ(302, (reinterpret_cast<uint64_t>(addr3) - reinterpret_cast<uint64_t>(addr2)) / sizeof(uint64_t));

    auto addr4 = AdumpGetDFXInfoAddrForStatic(1000, dynamicIndex);
    auto addr5 = AdumpGetDFXInfoAddrForStatic(300, dynamicIndex);
    auto addr6 = AdumpGetDFXInfoAddrForStatic(50, dynamicIndex);
    EXPECT_EQ(1002, (reinterpret_cast<uint64_t>(addr5) - reinterpret_cast<uint64_t>(addr4)) / sizeof(uint64_t));
    EXPECT_EQ(302, (reinterpret_cast<uint64_t>(addr6) - reinterpret_cast<uint64_t>(addr5)) / sizeof(uint64_t));

    uint16_t retryTimes = 50000;
    uint64_t atomicIndex = 0;
    auto t1 = mmGetClockMonotonicTime();
    for (uint16_t i = 0; i < retryTimes; i++) {
        AdumpGetDFXInfoAddrForDynamic(1000, atomicIndex);
    }

    auto t2 = mmGetClockMonotonicTime();
    for (uint16_t i = 0; i < retryTimes; i++) {
        AdumpGetDFXInfoAddrForStatic(1000, atomicIndex);
    }
    auto t3 = mmGetClockMonotonicTime();

    DumpConf.dumpPath = "";
    DumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, DumpConf), ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_ArgsException_GetSizeInfoAddr)
{
    Tools::CaseWorkspace ws("Test_ArgsException_GetSizeInfoAddr");
    uint32_t index = 0;
    // 默认关闭测试
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::ARGS_EXCEPTION), false);
    EXPECT_EQ(nullptr, AdumpGetSizeInfoAddr(1001, index));

    // 测试开启
    DumpConfig DumpConf;
    DumpConf.dumpPath = "";
    DumpConf.dumpStatus = "on";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, DumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::ARGS_EXCEPTION), true);
    auto t1 = mmGetClockMonotonicTime();
    for (int16_t i = 0; i < 5000; i++) {
        AdumpGetSizeInfoAddr(1, index);
    }

    auto t2 = mmGetClockMonotonicTime();
    for (int16_t i = 0; i < 5000; i++) {
        AdumpGetSizeInfoAddr(1000, index);
    }
    auto t3 = mmGetClockMonotonicTime();
    // 测试关闭
    DumpConf;
    DumpConf.dumpPath = "";
    DumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, DumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::ARGS_EXCEPTION), false);
}

TEST_F(AdumpApiUtest, Test_ArgsException_GetSizeInfoAddr_With_Right_Addr)
{
    uint32_t index = 0;
    DumpConfig DumpConf;
    DumpConf.dumpPath = "";
    DumpConf.dumpStatus = "on";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, DumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpIsDumpEnable(DumpType::ARGS_EXCEPTION), true);

    // 计数基址是进程级静态量（g_atomicIndex 初值 0x2000），原来硬编码 0x2000+10000 等于
    // 依赖"前面恰好有 Test_ArgsException_GetSizeInfoAddr 跑过 10000 次"——单独跑必挂。
    // 这里以本用例第一次取到的下标为基线，只校验单调自增语义。
    uint32_t baseIndex = 0;
    AdumpGetSizeInfoAddr(1000, index);
    baseIndex = index;
    for (int16_t i = 0; i < 5000; i++) {
        AdumpGetSizeInfoAddr(1000, index);
        EXPECT_EQ(index, baseIndex + 1 + static_cast<uint32_t>(i));
    }

    auto addr1 = AdumpGetSizeInfoAddr(1000, index);
    auto addr2 = AdumpGetSizeInfoAddr(300, index);
    auto addr3 = AdumpGetSizeInfoAddr(50, index);
    EXPECT_EQ(1000, (reinterpret_cast<uint64_t>(addr2) - reinterpret_cast<uint64_t>(addr1)) / sizeof(uint64_t));
    EXPECT_EQ(300, (reinterpret_cast<uint64_t>(addr3) - reinterpret_cast<uint64_t>(addr2)) / sizeof(uint64_t));
}

TEST_F(AdumpApiUtest, Test_GetEnv_Exception)
{
    std::string env(4097U, '1');
    EXPECT_EQ(SysUtils::HandleEnv(env.c_str()), "");
}

TEST_F(AdumpApiUtest, Test_AdumpSetDump)
{
    int32_t ret = AdumpSetDump(nullptr, 0);
    EXPECT_EQ(ret, ADUMP_FAILED);

    ret = AdumpSetDump("", 0);
    EXPECT_EQ(ret, ADUMP_FAILED);

    std::string invalidConfigData = R"({"dump": {"dump_path": "asdf###"}})";
    ret = AdumpSetDump(invalidConfigData.c_str(), invalidConfigData.size());
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);

    std::string validConfigData = R"({"dump": {"dump_path": "./"}})";
    ret = AdumpSetDump(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ret = AdumpSetDump(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    MOCKER(memcpy_s).stubs().will(returnValue(EINVAL));
    validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_tensor.json");
    ret = AdumpSetDump(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpUnSetDump)
{
    std::string validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    int32_t ret = AdumpSetDump(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    ret = AdumpUnSetDump();
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    validConfigData = ReadFileToString(JSON_BASE "datadump/dump_data_stats.json");
    ret = AdumpSetDump(validConfigData.c_str(), validConfigData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    MOCKER(&DumpSetting::Init).stubs().will(returnValue(ADUMP_FAILED));
    ret = AdumpUnSetDump();
    EXPECT_EQ(ret, ADUMP_FAILED);
}

TEST_F(AdumpApiUtest, Test_AdumpGetDumpSwitch)
{
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/path/to/dump/dir";
    dumpConf.dumpStatus = "on";
    dumpConf.dumpMode = "all";
    dumpConf.dumpSwitch = (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP);
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OPERATOR), dumpConf.dumpSwitch);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::ARGS_EXCEPTION), 0U);

    dumpConf.dumpStatus = "off";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OPERATOR), 0U);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::ARGS_EXCEPTION), 0U);

    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::ARGS_EXCEPTION), 0U);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OPERATOR), 0U);

    dumpConf.dumpStatus = "on";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::ARGS_EXCEPTION, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::ARGS_EXCEPTION), 1U);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OPERATOR), 0U);

    EXPECT_EQ(AdumpSetDumpConfig(DumpType::OPERATOR, dumpConf), ADUMP_SUCCESS);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::ARGS_EXCEPTION), 1U);
    EXPECT_EQ(AdumpGetDumpSwitch(DumpType::OPERATOR), dumpConf.dumpSwitch);
}

static int32_t AdumpCallbackTest(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    if ((dumpSwitch & OP_INFO_RECORD_DUMP) == 0) {
        std::string testData("test op info record");
        AdumpSaveToFile(
            testData.c_str(), testData.size(), "UTest_EmptyJsonSuccess/test_op_info.json", SaveType::OVERWRITE);
        AdumpSaveToFile(
            testData.c_str(), testData.size(), "UTest_EmptyJsonSuccess/test_op_info.json", SaveType::APPEND);
    }
    return 0;
}

static int32_t AdumpCallbackFuncTest(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    if (dumpConfig == nullptr || size <= 0) {
        return -1;
    }
    return 0;
}

TEST_F(AdumpApiUtest, Test_OP_Dump_Save)
{
    EXPECT_EQ(0, AdumpRegisterCallback(1, AdumpCallbackTest, AdumpCallbackTest));
    std::string path("./UTest_EmptyJsonSuccess");
    EXPECT_EQ(ACL_SUCCESS, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));
    EXPECT_EQ(ACL_SUCCESS, aclopStopDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS));
    std::string jsonPath = path + "/UTest_EmptyJsonSuccess/test_op_info.json";
    std::ifstream jsonFile(jsonPath);
    EXPECT_EQ(true, jsonFile.is_open());
    std::string data;
    std::getline(jsonFile, data);
    EXPECT_STREQ("test op info recordtest op info record", data.c_str());
    DumpManager::Instance().opInfoRecordPath_.clear();
    DumpManager::Instance().enableCallbackFunc_.clear();
    DumpManager::Instance().disableCallbackFunc_.clear();
    system("rm -rf ./UTest_EmptyJsonSuccess");
}

TEST_F(AdumpApiUtest, Test_OP_Dump_StartStop_Error)
{
    EXPECT_EQ(0, AdumpRegisterCallback(1, AdumpCallbackTest, AdumpCallbackTest));

    // Test StopDumpArgs errors
    EXPECT_EQ(ACL_SUCCESS, aclopStopDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS));
    MOCKER_CPP(&DumpManager::StopDumpArgs).stubs().will(returnValue(-1));
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStopDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS));

    std::string path("./UTest_EmptyJsonSuccess");

    // Test aclopStartDumpArgs with empty path
    ClearLastReportedErrorCode();
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, ""));
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");

    // Test aclopStartDumpArgs with no read/write permission
    system("mkdir -p ./UTest_EmptyJsonSuccess");
    ClearLastReportedErrorCode();
    MOCKER_CPP(&Path::Asccess).stubs().will(returnValue(false));
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");
    GlobalMockObject::verify();

    // Test aclopStartDumpArgs with path not a directory
    system("mkdir -p ./UTest_EmptyJsonSuccess/subdir");
    ClearLastReportedErrorCode();
    MOCKER_CPP(&Path::IsDirectory).stubs().will(returnValue(false));
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");
    GlobalMockObject::verify();

    // Test aclopStartDumpArgs with create directory failed (path not exist)
    system("rm -rf ./UTest_EmptyJsonSuccess");
    ClearLastReportedErrorCode();
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(false));
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");
    GlobalMockObject::verify();

    // Test aclopStartDumpArgs success (path not exist, create success)
    system("rm -rf ./UTest_EmptyJsonSuccess");
    ClearLastReportedErrorCode();
    EXPECT_EQ(ACL_SUCCESS, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));

    // Test aclopStartDumpArgs with double start (EP0008)
    ClearLastReportedErrorCode();
    EXPECT_EQ(ACL_ERROR_FAILURE, aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, path.c_str()));
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0008");

    // Test StopDumpArgs with file errors
    MOCKER(&File::IsFileOpen).stubs().will(returnValue(ADUMP_FAILED));
    EXPECT_EQ(ACL_SUCCESS, aclopStopDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS));
    GlobalMockObject::verify();

    MOCKER(&Path::RealPath).stubs().will(returnValue(false));
    EXPECT_EQ(ACL_SUCCESS, aclopStopDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS));
    GlobalMockObject::verify();

    DumpManager::Instance().opInfoRecordPath_.clear();
    DumpManager::Instance().enableCallbackFunc_.clear();
    DumpManager::Instance().disableCallbackFunc_.clear();
    system("rm -rf ./UTest_EmptyJsonSuccess");
}

TEST_F(AdumpApiUtest, Test_aclopStartDumpArgs_NullPath)
{
    ClearLastReportedErrorCode();
    aclError ret = aclopStartDumpArgs(ACL_OP_DUMP_OP_AICORE_ARGS, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_FAILURE);
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0007");
}

TEST_F(AdumpApiUtest, Test_aclopStartDumpArgs_InvalidDumpType)
{
    std::string path("./UTest_ValidPath");
    system("mkdir ./UTest_ValidPath");

    ClearLastReportedErrorCode();
    aclError ret1 = aclopStartDumpArgs(0, path.c_str());
    EXPECT_EQ(ret1, ACL_ERROR_FAILURE);
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");

    ClearLastReportedErrorCode();
    aclError ret2 = aclopStartDumpArgs(2, path.c_str());
    EXPECT_EQ(ret2, ACL_ERROR_FAILURE);
    EXPECT_EQ(GetLastReportedErrorCode(), "EP0006");

    system("rm -rf ./UTest_ValidPath");
}

TEST_F(AdumpApiUtest, Test_Callback_AdumpSetDump_AdumpUnSetDump)
{
    EXPECT_EQ(ADUMP_SUCCESS, AdumpRegisterCallback(11, AdumpCallbackFuncTest, AdumpCallbackFuncTest));
    std::string configData = ReadFileToString(JSON_BASE "datadump/dump_ge_tensor.json");
    int32_t ret = AdumpSetDump(configData.c_str(), configData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    ret = AdumpUnSetDump();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    system("rm -rf ./ge/test_callback_info.json");
}

TEST_F(AdumpApiUtest, Test_AdumpSetDump_Callback_AdumpUnSetDump)
{
    std::string configData = ReadFileToString(JSON_BASE "datadump/dump_ge_tensor.json");
    int32_t ret = AdumpSetDump(configData.c_str(), configData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    EXPECT_EQ(ADUMP_SUCCESS, AdumpRegisterCallback(12, AdumpCallbackFuncTest, AdumpCallbackFuncTest));
    ret = AdumpUnSetDump();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    system("rm -rf ./ge/test_callback_info.json");
}

TEST_F(AdumpApiUtest, Test_Invalid_Callback_AdumpSetDump_AdumpUnSetDump)
{
    EXPECT_EQ(DumpManager::Instance().HandleDumpEvent(100, DumpEnableAction::DISABLE), ADUMP_FAILED);
    EXPECT_EQ(DumpManager::Instance().HandleDumpEvent(100, static_cast<DumpEnableAction>(10)), ADUMP_FAILED);
    EXPECT_EQ(ADUMP_FAILED, AdumpRegisterCallback(13, AdumpCallbackFuncTest, nullptr));
    EXPECT_EQ(ADUMP_FAILED, AdumpRegisterCallback(14, nullptr, nullptr));
    std::string configData = ReadFileToString(JSON_BASE "datadump/dump_ge_tensor.json");
    int32_t ret = AdumpSetDump(configData.c_str(), configData.size());
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    ret = AdumpUnSetDump();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
    system("rm -rf ./ge/test_callback_info.json");
}

TEST_F(AdumpApiUtest, Test_acldumpGetPath)
{
    const char* path = acldumpGetPath(static_cast<acldumpType>(0));
    EXPECT_EQ(path, nullptr);
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(false)).then(returnValue(true));
    path = acldumpGetPath(acldumpType::AIC_ERR_BRIEF_DUMP);
    EXPECT_EQ(path, nullptr);
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    path = acldumpGetPath(acldumpType::AIC_ERR_BRIEF_DUMP);
    EXPECT_NE(path, nullptr);
    EXPECT_EQ(path, DumpManager::Instance().exceptionDumper_.extraDumpPath_.c_str());
    // DATA_DUMP：用例内自行开启算子级 dump 使 dumpPath_ 就位（off/Init 失败分支会清空路径，
    // 不依赖前序用例残留），断言后关闭恢复
    DumpConfig dumpConfig;
    dumpConfig.dumpPath = "/tmp";
    dumpConfig.dumpStatus = "on";
    dumpConfig.dumpMode = "all";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, dumpConfig), ADUMP_SUCCESS);
    path = acldumpGetPath(acldumpType::DATA_DUMP);
    EXPECT_NE(path, nullptr);
    EXPECT_EQ(path, DumpManager::Instance().dumpSetting_.dumpPath_.path_.c_str());
    dumpConfig.dumpStatus = "off";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, dumpConfig), ADUMP_SUCCESS);
}

namespace {
acldumpTensorInfo MakeAclDumpTensor(acldumpTensorType type, int64_t* addr, size_t size)
{
    acldumpTensorInfo tensor{};
    tensor.type = type;
    tensor.tensorSize = size;
    tensor.format = 2;   // ND
    tensor.dataType = 0; // DT_UNDEFINED
    tensor.tensorAddr = addr;
    tensor.addrType = ACL_DUMP_ADDR_RAW;
    tensor.placement = ACL_DUMP_PLACEMENT_DEVICE;
    tensor.argsOffset = 0;
    tensor.shapeNum = 2;
    tensor.shape[0] = 4;
    tensor.shape[1] = 2;
    tensor.originShapeNum = 2;
    tensor.originShape[0] = 4;
    tensor.originShape[1] = 2;
    return tensor;
}
} // namespace

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_NullFileName)
{
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo(nullptr, "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_EmptyFileName)
{
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_FileNameHasParentDir)
{
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    // fileName 含 '..' 路径段应在入口被拦截，返回 ACL_ERROR_INVALID_PARAM
    EXPECT_EQ(acldumpSaveExceptionInfo("../evil.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
    EXPECT_EQ(acldumpSaveExceptionInfo("sub/../../x.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_NullTensorsWithCount)
{
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", nullptr, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_PathNotReady)
{
    // CreateExtraDumpPath fails -> empty root path -> failure
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(false));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_FAILURE);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_Success)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::IsDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::Exist).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    MOCKER(&DumpFile::Dump).stubs().will(returnValue(ADUMP_SUCCESS));
    MOCKER(mmChmod).stubs().will(returnValue(0));

    int64_t inData = 0;
    int64_t outData = 0;
    int64_t wsData = 0;
    std::vector<acldumpTensorInfo> tensors = {
        MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &inData, sizeof(inData)),
        MakeAclDumpTensor(ACL_DUMP_TENSOR_OUTPUT, &outData, sizeof(outData)),
        MakeAclDumpTensor(ACL_DUMP_TENSOR_WORKSPACE, &wsData, sizeof(wsData)),
    };
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "component=demo", tensors.data(), tensors.size()), ACL_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_NullUserTag)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::IsDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::Exist).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    MOCKER(&DumpFile::Dump).stubs().will(returnValue(ADUMP_SUCCESS));
    MOCKER(mmChmod).stubs().will(returnValue(0));

    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", nullptr, &tensor, 1), ACL_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_FileNameHasTimestampSuffix)
{
    // 落盘前应查询毫秒时间戳并追加到文件名，避免重复运行覆盖已有文件或被已有文件阻塞落盘。
    // GetCurrentTimeWithMillisecond 被调用即证明时间戳后缀逻辑生效。
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::IsDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::Exist).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    MOCKER_CPP(&SysUtils::GetCurrentTimeWithMillisecond)
        .expects(once())
        .will(returnValue(std::string("20260721153012345")));
    MOCKER(&DumpFile::Dump).stubs().will(returnValue(ADUMP_SUCCESS));
    MOCKER(mmChmod).stubs().will(returnValue(0));

    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_ShapeNumOverMax)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    tensor.shapeNum = ACL_DUMP_MAX_SHAPE_NUM + 1;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_OriginShapeNumOverMax)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    tensor.originShapeNum = ACL_DUMP_MAX_SHAPE_NUM + 1;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_UnsupportedTensorType)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    // out-of-range value is rejected as well
    tensor.type = static_cast<acldumpTensorType>(ACL_DUMP_TENSOR_WORKSPACE + 1);
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_UnsupportedAddrType)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    tensor.addrType = ACL_DUMP_ADDR_PTR;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
    tensor.addrType = ACL_DUMP_ADDR_PTR_PTR;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
    // out-of-range value is rejected as well
    tensor.addrType = static_cast<acldumpTensorAddressType>(ACL_DUMP_ADDR_RAW + 1);
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_UnsupportedPlacement)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    tensor.placement = ACL_DUMP_PLACEMENT_HOST;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
    tensor.placement = ACL_DUMP_PLACEMENT_END;
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_ZeroTensorCount)
{
    // tensorCount 为 0 时无数据可落盘，必须在入口拦截，不能报成功
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 0), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_NullTensorAddr)
{
    // tensorAddr 为空的 tensor 会在组装 dump 数据时被跳过，必须在入口拦截，不能报成功
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, nullptr, sizeof(int64_t));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_ZeroTensorSize)
{
    // tensorSize 为 0 的 tensor 同样会被跳过，必须在入口拦截，不能报成功
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, 0);
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_InvalidTensorInMiddleRejected)
{
    // 数组中任意一个非法 tensor 都应导致整体失败，不能只落盘合法的部分
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    int64_t inData = 0;
    int64_t outData = 0;
    std::vector<acldumpTensorInfo> tensors = {
        MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &inData, sizeof(inData)),
        MakeAclDumpTensor(ACL_DUMP_TENSOR_OUTPUT, nullptr, sizeof(outData)),
    };
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", tensors.data(), tensors.size()), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpSaveExceptionInfo_DumpFail)
{
    MOCKER_CPP(&ExceptionDumper::IsEnabledExceptionDump).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::IsDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::Exist).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    MOCKER(&DumpFile::Dump).stubs().will(returnValue(ADUMP_FAILED));

    int64_t data = 0;
    acldumpTensorInfo tensor = MakeAclDumpTensor(ACL_DUMP_TENSOR_INPUT, &data, sizeof(data));
    EXPECT_EQ(acldumpSaveExceptionInfo("exc.bin", "tag", &tensor, 1), ACL_ERROR_FAILURE);
}

TEST_F(AdumpApiUtest, Test_acldumpGetExceptionInfoPath_InvalidParam)
{
    char buf[64] = {0};
    EXPECT_EQ(acldumpGetExceptionInfoPath(nullptr, sizeof(buf)), ACL_ERROR_INVALID_PARAM);
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, 0), ACL_ERROR_INVALID_PARAM);
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, 1), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_acldumpGetExceptionInfoPath_PathNotReady)
{
    // 已使能但 CreateDeviceDumpPath 失败 -> empty path -> failure
    DumpManager::Instance().exceptionDumper_.argsExceptionStatus_ = true;
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(false));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    char buf[64] = {0};
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, sizeof(buf)), ACL_ERROR_FAILURE);
}

TEST_F(AdumpApiUtest, Test_acldumpGetExceptionInfoPath_NotEnabled)
{
    // exception dump 未使能 -> 返回空 -> 失败
    DumpManager::Instance().exceptionDumper_.argsExceptionStatus_ = false;
    DumpManager::Instance().exceptionDumper_.exceptionStatus_ = false;
    DumpManager::Instance().exceptionDumper_.coredumpStatus_ = false;
    char buf[4096] = {0};
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, sizeof(buf)), ACL_ERROR_FAILURE);
}

TEST_F(AdumpApiUtest, Test_acldumpGetExceptionInfoPath_Success)
{
    DumpManager::Instance().exceptionDumper_.argsExceptionStatus_ = true;
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    char buf[4096] = {0};
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, sizeof(buf)), ACL_SUCCESS);
    EXPECT_GT(strlen(buf), 0U);
}

TEST_F(AdumpApiUtest, Test_acldumpGetExceptionInfoPath_BufferTooSmall)
{
    DumpManager::Instance().exceptionDumper_.argsExceptionStatus_ = true;
    MOCKER_CPP(&Path::CreateDirectory).stubs().will(returnValue(true));
    MOCKER_CPP(&Path::RealPath).stubs().will(returnValue(true));
    MOCKER(rtGetDevice).stubs().will(returnValue((rtError_t)RT_ERROR_NONE));
    char buf[2] = {0};
    EXPECT_EQ(acldumpGetExceptionInfoPath(buf, sizeof(buf)), ACL_ERROR_INVALID_PARAM);
}

TEST_F(AdumpApiUtest, Test_AdumpRegExceptionDumpCallback_Null)
{
    int32_t ret = AdumpRegExceptionDumpCallback(nullptr);
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);
}

TEST_F(AdumpApiUtest, Test_AdumpRegExceptionDumpCallback_Success)
{
    int32_t ret = AdumpRegExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpUnregExceptionDumpCallback_Null)
{
    int32_t ret = AdumpUnregExceptionDumpCallback(nullptr);
    EXPECT_EQ(ret, ADUMP_INPUT_FAILED);
}

TEST_F(AdumpApiUtest, Test_AdumpUnregExceptionDumpCallback_NotRegistered)
{
    int32_t ret = AdumpUnregExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpUnregExceptionDumpCallback_Success)
{
    int32_t ret = AdumpRegExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    ret = AdumpUnregExceptionDumpCallback(MockExceptionCallback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(AdumpApiUtest, Test_AdumpGetSizeInfoAddr_ConcurrentAtomicIndexUnique)
{
    AdxTestUtil::AssertAtomicIndexUniqueConcurrently();
}
