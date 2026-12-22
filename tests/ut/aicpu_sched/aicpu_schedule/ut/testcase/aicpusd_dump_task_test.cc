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
#include <limits>
#include <string>
#include <utility>
#include <vector>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "Eigen/Dense"
#define private public
#define protected public
#include "dump_transport_proto_adapter.h"
#include "dump_task.h"
#undef protected
#undef private

using namespace AicpuSchedule;

class AicpuDumpTaskTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "AicpuDumpTaskTest SetUpTestCase" << std::endl; }

    static void TearDownTestCase() { std::cout << "AicpuDumpTaskTest TearDownTestCase" << std::endl; }

    virtual void SetUp() { std::cout << "AicpuDumpTaskTest SetUp" << std::endl; }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        std::cout << "AicpuDumpTaskTest TearDown" << std::endl;
    }
};

namespace {
uint32_t AicpuKfcDumpSrvLaunch(void* args)
{
    KfcDumpTask* taskPara = reinterpret_cast<KfcDumpTask*>(args);
    const KfcDumpTask taskKey(taskPara->streamId_, taskPara->taskId_, taskPara->index_);
    KfcDumpInfo* dumpinfo = nullptr;
    AicpuGetOpTaskInfo(taskKey, &dumpinfo);
    std::string dumpdata =
        "Input/Output,Index,Data Size,Data Type,Format,Shape,Max Value,Min Value,Avg Value,Count,Nan Count,Negative "
        "Inf Count,Positive Inf Count\nOutput,0,640000,DT_FLOAT,NHWC,4x50x50x16,1.99999,1,1.50004,160000,0,0,0";
    AicpuDumpOpTaskData(taskKey, reinterpret_cast<void*>(const_cast<char*>(dumpdata.c_str())), dumpdata.length());
    return 0;
}

std::map<std::string, void*> kfcSymbols = {
    {"AicpuKfcDumpSrvLaunch", (void*)(&AicpuKfcDumpSrvLaunch)},
};

void* dlsymFake(void* handle, const char* symbol)
{
    auto symbolIter = kfcSymbols.find(std::string(symbol));
    if (symbolIter != kfcSymbols.end()) {
        return symbolIter->second;
    }
    return nullptr;
}

void* dlsymFakeFail(void* handle, const char* symbol) { return nullptr; }

bool CheckAndGetKfcDumpStatsAPIFake() { return true; }

uint64_t GetTidGake()
{
    static uint64_t tid = 0;
    tid++;
    return tid;
}

std::vector<uint8_t> BuildDumpTransportPayload(
    const aicpu::dump::DumpTransTaskType taskType,
    const aicpu::dump::DumpTransAddressType inputAddressType = aicpu::dump::DumpTransAddressType::kRaw,
    const aicpu::dump::DumpTransAddressType outputAddressType = aicpu::dump::DumpTransAddressType::kRaw,
    const bool useExplicitDefaultPresence = false)
{
    aicpu::dump::DumpTransportInfo transportInfo;
    aicpu::dump::DumpTransModelInfo model;
    model.SetDumpPath("dump_path");
    if (useExplicitDefaultPresence) {
        model.SetModelName("");
        model.SetModelId(0U);
        model.SetStepIdAddr(0U);
        model.SetIterationsPerLoopAddr(0U);
        model.SetLoopCondAddr(0U);
    } else {
        model.SetModelName("model0");
        model.SetModelId(3U);
    }
    model.SetFlag(0x01U);
    model.SetDumpStep("0");
    model.SetDumpData(aicpu::dump::DumpTransDumpData::kTensor);
    transportInfo.SetModel(std::move(model));

    aicpu::dump::DumpTransTaskInfo task;
    task.SetTaskId(5U);
    task.SetStreamId(7U);
    task.SetOpName("tlv_op");
    task.SetOpType("TlvOp");
    task.SetEndGraph(false);
    task.SetTaskType(taskType);
    task.SetContextId(11U);
    task.SetThreadId(13U);

    aicpu::dump::DumpTransInputInfo input;
    input.SetDataType(7);
    input.SetFormat(1);
    input.SetShape(std::vector<uint64_t>{2U, 2U});
    input.SetOriginShape(std::vector<uint64_t>{2U, 2U});
    input.SetAddress(0x1000U);
    input.SetSize(16U);
    input.SetAddrType(inputAddressType);
    input.SetOffset(0U);
    task.AddInput(std::move(input));

    aicpu::dump::DumpTransOutputInfo output;
    output.SetDataType(7);
    output.SetFormat(1);
    output.SetShape(std::vector<uint64_t>{2U, 2U});
    output.SetOriginShape(std::vector<uint64_t>{2U, 2U});
    output.SetAddress(0x2000U);
    output.SetSize(16U);
    output.SetAddrType(outputAddressType);
    output.SetOffset(4U);
    output.SetOriginalName("origin_output");
    output.SetOriginalOutputIndex(1);
    output.SetOriginalOutputDataType(7);
    output.SetOriginalOutputFormat(1);
    aicpu::dump::DumpTransDimRangeInfo dimRange;
    dimRange.SetDimStart(0U);
    dimRange.SetDimEnd(1U);
    output.AddDimRange(std::move(dimRange));
    task.AddOutput(std::move(output));

    aicpu::dump::DumpTransWorkspaceInfo workspace;
    workspace.SetType(aicpu::dump::DumpTransWorkspaceType::kLog);
    workspace.SetDataAddr(0x3000U);
    workspace.SetSize(32U);
    task.AddWorkspace(std::move(workspace));

    aicpu::dump::DumpTransBufferInfo buffer;
    buffer.SetType(aicpu::dump::DumpTransBufferType::kL1);
    buffer.SetAddress(0x4000U);
    buffer.SetSize(64U);
    task.AddBuffer(std::move(buffer));

    aicpu::dump::DumpTransAttrInfo attr;
    attr.SetName("attr_name");
    attr.SetValue("attr_value");
    task.AddAttr(std::move(attr));

    aicpu::dump::DumpTransContextInfo context;
    context.SetContextId(11U);
    context.SetThreadId(13U);
    aicpu::dump::DumpTransAddrSizeInfo contextInput;
    contextInput.SetAddress(0x5000U);
    contextInput.SetSize(8U);
    context.AddInput(std::move(contextInput));
    aicpu::dump::DumpTransAddrSizeInfo contextOutput;
    contextOutput.SetAddress(0x6000U);
    contextOutput.SetSize(8U);
    context.AddOutput(std::move(contextOutput));
    task.AddContext(std::move(context));
    transportInfo.AddTask(std::move(task));

    std::vector<uint8_t> bufferData;
    EXPECT_EQ(transportInfo.Serialize(bufferData), aicpu::dump::DumpTransStatus::kOk);
    return bufferData;
}

std::string BytesToHex(const std::vector<uint8_t>& bytes)
{
    constexpr char kHexDigits[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(bytes.size() * 2U);
    for (const uint8_t value : bytes) {
        result.push_back(kHexDigits[value >> 4U]);
        result.push_back(kHexDigits[value & 0x0FU]);
    }
    return result;
}

} // namespace

TEST_F(AicpuDumpTaskTest, ProcessDumpOpInfoTest1)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;

    const uint32_t dataLen = 10U;
    std::shared_ptr<uint32_t[]> datas(new uint32_t[dataLen]);
    ::toolkit::dumpdata::OpInput* opInput = opDumpTask->baseDumpData_.add_input();
    if (opInput != nullptr) {
        opInput->set_data_type(::toolkit::dumpdata::OutputDataType::DT_UINT32);
        opInput->set_format(0);
        ::toolkit::dumpdata::Shape* shape = opInput->mutable_shape();
        shape->add_dim(dataLen);
        opInput->set_size(dataLen * sizeof(uint32_t));
        opInput->set_address(datas.get());
    }

    ::toolkit::dumpdata::OpOutput* opOutput = opDumpTask->baseDumpData_.add_output();
    if (opOutput != nullptr) {
        opOutput->set_data_type(::toolkit::dumpdata::OutputDataType::DT_UINT32);
        opOutput->set_format(0);
        ::toolkit::dumpdata::Shape* shape = opOutput->mutable_shape();
        shape->add_dim(dataLen);
        opOutput->set_size(dataLen * sizeof(uint32_t));
        opOutput->set_address(datas.get());
    }

    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;

    const std::string dumpFilePath = "./";
    const std::string dumpDebugFilePath = "./";
    MOCKER_CPP(&OpDumpTask::DoDumpStats).stubs().will(returnValue(AICPU_SCHEDULE_OK));
    TaskInfoExt dumpTaskInfo = {};
    dumpTaskInfo.threadId_ = 0;
    const auto ret = opDumpTask->ProcessDumpOpInfo(dumpTaskInfo, dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, ProcessDumpOpInfoTest2)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->dumpMode_ = 3;

    const std::string dumpFilePath = "./";
    const std::string dumpDebugFilePath = "./";
    MOCKER_CPP(&OpDumpTask::DoDumpStats).stubs().will(returnValue(AICPU_SCHEDULE_OK));
    TaskInfoExt dumpTaskInfo = {};
    dumpTaskInfo.threadId_ = 0;
    const auto ret = opDumpTask->ProcessDumpOpInfo(dumpTaskInfo, dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
}

TEST_F(AicpuDumpTaskTest, PreProcessOutputSuccessWithDimRange)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    aicpu::dump::Task task;
    aicpu::dump::Output* output = task.add_output();
    ASSERT_NE(output, nullptr);

    output->set_data_type(7);
    output->set_format(0);
    output->set_address(0x1000U);
    output->set_addr_type(aicpu::dump::AddressType::TRADITIONAL_ADDR);
    output->set_size(16U);
    output->set_offset(8U);
    output->set_original_name("origin_output");
    output->set_original_output_index(1);
    output->set_original_output_data_type(7);
    output->set_original_output_format(0);

    aicpu::dump::Shape* shape = output->mutable_shape();
    ASSERT_NE(shape, nullptr);
    shape->add_dim(2);
    shape->add_dim(2);

    aicpu::dump::Shape* originShape = output->mutable_origin_shape();
    ASSERT_NE(originShape, nullptr);
    originShape->add_dim(4);

    aicpu::dump::DimRange* dimRange = output->add_dim_range();
    ASSERT_NE(dimRange, nullptr);
    dimRange->set_dim_start(0);
    dimRange->set_dim_end(1);

    ::toolkit::dumpdata::DumpData dumpData;
    const auto ret = opDumpTask->PreProcessOutput(task, dumpData);

    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    ASSERT_EQ(dumpData.output_size(), 1);
    EXPECT_EQ(dumpData.output(0).dim_range_size(), 1);
    EXPECT_EQ(opDumpTask->outputsBaseAddr_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputsAddrType_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputSize_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputOffset_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputsShape_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputsOriginShape_.size(), 1U);
    EXPECT_EQ(opDumpTask->outputTotalSize_, 16U);
}

TEST_F(AicpuDumpTaskTest, GenerateDataDimInfoTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);

    ::toolkit::dumpdata::Shape shape;
    const auto res = opDumpTask->GenerateDataDimInfo(shape);
    EXPECT_STREQ(res.c_str(), "-");
}

TEST_F(AicpuDumpTaskTest, GetDataTypeStrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const auto ret = opDumpTask->GetDataTypeStr(UINT16_MAX);
    EXPECT_STREQ(ret.c_str(), "-");
}

TEST_F(AicpuDumpTaskTest, GetDataFormatStrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const auto ret = opDumpTask->GetDataFormatStr(UINT16_MAX);
    EXPECT_STREQ(ret.c_str(), "-");
}

TEST_F(AicpuDumpTaskTest, GetDataFormatStrKnownValuesTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const std::vector<std::pair<::toolkit::dumpdata::OutputFormat, std::string>> testCases = {
        {::toolkit::dumpdata::OutputFormat::FORMAT_NCHW, "NCHW"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NHWC, "NHWC"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_ND, "ND"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NC1HWC0, "NC1HWC0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_Z, "FRACTAL_Z"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NC1C0HWPAD, "NC1C0HWPAD"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NHWC1C0, "NHWC1C0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FSR_NCHW, "FSR_NCHW"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_DECONV, "FRACTAL_DECONV"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_C1HWNC0, "C1HWNC0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_DECONV_TRANSPOSE, "FRACTAL_DECONV_TRANSPOSE"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_DECONV_SP_STRIDE_TRANS, "FRACTAL_DECONV_SP_STRIDE_TRANS"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NC1HWC0_C04, "NC1HWC0_C04"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_Z_C04, "FRACTAL_Z_C04"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_CHWN, "CHWN"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_DECONV_SP_STRIDE8_TRANS, "FRACTAL_DECONV_SP_STRIDE8_TRANS"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HWCN, "HWCN"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NC1KHKWHWC0, "NC1KHKWHWC0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_BN_WEIGHT, "BN_WEIGHT"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FILTER_HWCK, "FILTER_HWCK"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HASHTABLE_LOOKUP_LOOKUPS, "HASHTABLE_LOOKUP_LOOKUPS"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HASHTABLE_LOOKUP_KEYS, "HASHTABLE_LOOKUP_KEYS"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HASHTABLE_LOOKUP_VALUE, "HASHTABLE_LOOKUP_VALUE"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HASHTABLE_LOOKUP_OUTPUT, "HASHTABLE_LOOKUP_OUTPUT"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_HASHTABLE_LOOKUP_HITS, "HASHTABLE_LOOKUP_HITS"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_C1HWNCoC0, "C1HWNCoC0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_MD, "MD"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NDHWC, "NDHWC"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_ZZ, "FRACTAL_ZZ"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_NZ, "FRACTAL_NZ"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NCDHW, "NCDHW"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_DHWCN, "DHWCN"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NDC1HWC0, "NDC1HWC0"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_Z_3D, "FRACTAL_Z_3D"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_CN, "CN"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_NC, "NC"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_DHWNC, "DHWNC"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_Z_3D_TRANSPOSE, "FRACTAL_Z_3D_TRANSPOSE"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_ZN_LSTM, "FRACTAL_ZN_LSTM"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_FRACTAL_Z_G, "FRACTAL_Z_G"},
        {::toolkit::dumpdata::OutputFormat::FORMAT_RESERVED, "RESERVED"}};

    for (const auto& item : testCases) {
        EXPECT_EQ(opDumpTask->GetDataFormatStr(item.first), item.second);
    }
}

TEST_F(AicpuDumpTaskTest, GetDataTypeStrKnownValuesTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const std::vector<std::pair<::toolkit::dumpdata::OutputDataType, std::string>> testCases = {
        {::toolkit::dumpdata::OutputDataType::DT_UNDEFINED, "DT_UNDEFINED"},
        {::toolkit::dumpdata::OutputDataType::DT_FLOAT, "DT_FLOAT"},
        {::toolkit::dumpdata::OutputDataType::DT_FLOAT16, "DT_FLOAT16"},
        {::toolkit::dumpdata::OutputDataType::DT_INT8, "DT_INT8"},
        {::toolkit::dumpdata::OutputDataType::DT_UINT8, "DT_UINT8"},
        {::toolkit::dumpdata::OutputDataType::DT_INT16, "DT_INT16"},
        {::toolkit::dumpdata::OutputDataType::DT_UINT16, "DT_UINT16"},
        {::toolkit::dumpdata::OutputDataType::DT_INT32, "DT_INT32"},
        {::toolkit::dumpdata::OutputDataType::DT_INT64, "DT_INT64"},
        {::toolkit::dumpdata::OutputDataType::DT_UINT32, "DT_UINT32"},
        {::toolkit::dumpdata::OutputDataType::DT_UINT64, "DT_UINT64"},
        {::toolkit::dumpdata::OutputDataType::DT_BOOL, "DT_BOOL"},
        {::toolkit::dumpdata::OutputDataType::DT_DOUBLE, "DT_DOUBLE"},
        {::toolkit::dumpdata::OutputDataType::DT_STRING, "DT_STRING"},
        {::toolkit::dumpdata::OutputDataType::DT_DUAL_SUB_INT8, "DT_DUAL_SUB_INT8"},
        {::toolkit::dumpdata::OutputDataType::DT_DUAL_SUB_UINT8, "DT_DUAL_SUB_UINT8"},
        {::toolkit::dumpdata::OutputDataType::DT_COMPLEX64, "DT_COMPLEX64"},
        {::toolkit::dumpdata::OutputDataType::DT_COMPLEX128, "DT_COMPLEX128"},
        {::toolkit::dumpdata::OutputDataType::DT_QINT8, "DT_QINT8"},
        {::toolkit::dumpdata::OutputDataType::DT_QINT16, "DT_QINT16"},
        {::toolkit::dumpdata::OutputDataType::DT_QINT32, "DT_QINT32"},
        {::toolkit::dumpdata::OutputDataType::DT_QUINT8, "DT_QUINT8"},
        {::toolkit::dumpdata::OutputDataType::DT_QUINT16, "DT_QUINT16"},
        {::toolkit::dumpdata::OutputDataType::DT_RESOURCE, "DT_RESOURCE"},
        {::toolkit::dumpdata::OutputDataType::DT_STRING_REF, "DT_STRING_REF"},
        {::toolkit::dumpdata::OutputDataType::DT_DUAL, "DT_DUAL"}};

    for (const auto& item : testCases) {
        EXPECT_EQ(opDumpTask->GetDataTypeStr(item.first), item.second);
    }
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestFloat)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<float[]> datas(new float[dataLen]);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0.0f;
    }
    const uint64_t dataSize = dataLen * sizeof(float);

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_FLOAT);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestFloat16)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = Eigen::half(0.0);
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_FLOAT16);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestUint8)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint8_t[]> datas(new uint8_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(uint8_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_UINT8);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestInt8)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<int8_t[]> datas(new int8_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(int8_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_INT8);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestInt16)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<int16_t[]> datas(new int16_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(int16_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_INT16);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestUint16)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint16_t[]> datas(new uint16_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(uint16_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_UINT16);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestInt32)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<int32_t[]> datas(new int32_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(int32_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_INT32);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestInt64)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<int64_t[]> datas(new int64_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(int64_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_INT64);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestUint64)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint64_t[]> datas(new uint64_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(uint64_t);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_UINT64);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestBool)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<bool[]> datas(new bool[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(bool);
    (void)memset(datas.get(), 0, dataSize);

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_BOOL);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestDouble)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<double[]> datas(new double[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(double);
    for (uint32_t i = 0; i < dataLen; ++i) {
        datas[i] = 0.0;
    }
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    std::string ret =
        opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, ::toolkit::dumpdata::OutputDataType::DT_DOUBLE);
    EXPECT_STREQ(ret.c_str(), "0,0,0,10,0,0,0");
}

TEST_F(AicpuDumpTaskTest, GenerateDataStatsInfoTestDefault)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<double[]> datas(new double[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(double);

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const auto ret = opDumpTask->GenerateDataStatsInfo(datas.get(), dataSize, UINT32_MAX);
    EXPECT_STREQ(ret.c_str(), ",,,,,,");
}

TEST_F(AicpuDumpTaskTest, UtGenerateDataStatsInfoTestAddrIsNull)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<double[]> datas(new double[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(double);

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const auto ret = opDumpTask->GenerateDataStatsInfo(0, dataSize, UINT32_MAX);
    EXPECT_STREQ(ret.c_str(), ",,,,,,");
}

TEST_F(AicpuDumpTaskTest, DoDumpStatsTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    const std::string dumpFilePath = "./";
    const std::string content = "stub";
    const auto ret = opDumpTask->DoDumpStats(dumpFilePath, content);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, EigenDataStatsTestNormal)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);

    const float stubDatas[dataLen] = {4.535, 1.097, 2.799, 0.01564, 0.00494, 0.3586, 0.1295, 1.379, 0.4812, 4.164};

    std::ostringstream oss;
    for (uint32_t i = 0U; i < dataLen; ++i) {
        datas[i] = Eigen::half(stubDatas[i]);
        oss << datas[i] << " " << stubDatas[i] << std::endl;
    }

    EigenDataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    std::cout << stats.GetDataStatsStr() << std::endl;
    bool flag = true;
    if (std::abs(static_cast<float>(stats.avgValue_) - 1.496388) > 0.0003) {
        std::cout << "[ERROR]Convergence criterion not reached for avg\n";
        flag = false;
        FAIL();
    }

    if (std::abs(static_cast<float>(stats.maxValue_) - 4.535) > 0.0002) {
        std::cout << "[ERROR]Convergence criterion not reached for max\n";
        flag = false;
        FAIL();
    }

    if (std::abs(static_cast<float>(stats.minValue_) - 0.00494) > 0.0002) {
        std::cout << "[ERROR]Convergence criterion not reached for min\n";
        flag = false;
        FAIL();
    }
    EXPECT_EQ(flag, true);
}

TEST_F(AicpuDumpTaskTest, EigenDataStatsTestNormalSingle)
{
    const uint32_t dataLen = 50U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    std::shared_ptr<float[]> floatDatas(new float[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);

    // Gen test data by random
    std::ostringstream oss;
    const int32_t low = 0;
    const int32_t high = 10;
    for (uint32_t i = 0; i < dataLen; ++i) {
        float r = low + static_cast<float>(rand()) * static_cast<float>(high - low) / RAND_MAX;
        floatDatas[i] = r;
        datas[i] = static_cast<Eigen::half>(r);
        oss << "Iter[" << i << "] " << r << "  " << datas[i] << std::endl;
    }

    // Gen standard mean value
    float avg = 0.0;
    for (uint32_t i = 0; i < dataLen; ++i) {
        avg += (floatDatas[i] - avg) / static_cast<float>(i + 1);
    }

    // cal float16
    EigenDataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    const auto statsStr = stats.GetDataStatsStr();
    oss << "Avg_f=" << avg << "  Avg_f16=" << stats.avgValue_ << std::endl;

    // Assert is fail
    std::cout << oss.str() << statsStr << std::endl;
    bool flag = true;
    if (std::abs(stats.avgValue_ - static_cast<double>(avg)) > 0.001) {
        std::cout << "[ERROR]Convergence criterion not reached for avg\n"
                  << "Avg_f=" << avg << " Avg_f16=" << stats.avgValue_ << std::endl;
        flag = false;
        FAIL();
    }
    EXPECT_EQ(flag, true);
}

TEST_F(AicpuDumpTaskTest, EigenDataStatsTestNormalMulti)
{
    const uint32_t test_num = 100U;
    const uint32_t dataLen = 50U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    std::shared_ptr<float[]> floatDatas(new float[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);

    std::ostringstream oss;
    bool flag = true;
    for (uint32_t j = 0U; j < test_num; ++j) {
        // Gen test data by random
        const int32_t low = 0;
        const int32_t high = 10;
        for (uint32_t i = 0; i < dataLen; ++i) {
            float r = low + static_cast<float>(rand()) * static_cast<float>(high - low) / RAND_MAX;
            floatDatas[i] = r;
            datas[i] = static_cast<Eigen::half>(r);
        }

        // Gen standard mean value
        float avg = 0.0;
        for (uint32_t i = 0; i < dataLen; ++i) {
            avg += (floatDatas[i] - avg) / static_cast<float>(i + 1);
        }

        // cal float16
        EigenDataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
        const auto statsStr = stats.GetDataStatsStr();
        oss << "Iter=" << j << " Avg_f=" << avg << "  Avg_f16=" << stats.avgValue_ << std::endl;

        // Assert is fail
        std::cout << oss.str() << statsStr << std::endl;
        if (std::abs(stats.avgValue_ - static_cast<double>(avg)) > 0.001) {
            std::cout << "[ERROR]Convergence criterion not reached for avg in multi test\n"
                      << "Iter=" << j << " Avg_f=" << avg << " Avg_f16=" << stats.avgValue_ << std::endl;
            flag = false;
            FAIL();
        }
    }
    EXPECT_EQ(flag, true);
}

TEST_F(AicpuDumpTaskTest, EigenDataStatsTestNan)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);
    datas[0] = static_cast<Eigen::half>(NAN);

    EigenDataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    EXPECT_STREQ("nan,nan,nan,10,1,0,0", stats.GetDataStatsStr().c_str());
}

TEST_F(AicpuDumpTaskTest, EigenDataStatsTestInf)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<Eigen::half[]> datas(new Eigen::half[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(Eigen::half);
    datas[0] = static_cast<Eigen::half>(INFINITY);

    EigenDataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    EXPECT_STREQ("inf,0,inf,10,0,0,1", stats.GetDataStatsStr().c_str());
}

TEST_F(AicpuDumpTaskTest, Uint8DataStatsTest)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint8_t[]> datas(new uint8_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(uint8_t);
    for (uint32_t i = 0U; i < dataLen; i++) {
        datas[i] = i + 1U;
    }

    Uint8DataStats stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    EXPECT_STREQ("10,1,5.5,10,0,0,0", stats.GetDataStatsStr().c_str());
}

TEST_F(AicpuDumpTaskTest, Uint32DataStatsTest)
{
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint32_t[]> datas(new uint32_t[dataLen]);
    const uint64_t dataSize = dataLen * sizeof(uint32_t);
    for (uint32_t i = 0U; i < dataLen; i++) {
        datas[i] = i + 1U;
    }

    NormalDataStats<uint32_t> stats(PtrToValue(static_cast<void*>(datas.get())), dataSize);
    EXPECT_STREQ("10,1,5.5,10,0,0,0", stats.GetDataStatsStr().c_str());
}

TEST_F(AicpuDumpTaskTest, LoadOpMappingInfoSuccess01)
{
    // load success at normal situation
    const uint32_t modelId = 0U;
    const uint64_t stepId = 0UL;
    const uint64_t iterationsPerLoop = 1UL;
    const uint64_t loopCond = 1UL;
    const uint64_t streamId = 1;
    const uint64_t taskId = 1;

    aicpu::dump::OpMappingInfo opMappingInfo;
    opMappingInfo.set_dump_path("dump_path");
    opMappingInfo.set_model_name("model0");
    opMappingInfo.set_model_id(modelId);
    opMappingInfo.set_step_id_addr(reinterpret_cast<uint64_t>(&stepId));
    opMappingInfo.set_iterations_per_loop_addr(reinterpret_cast<uint64_t>(&iterationsPerLoop));
    opMappingInfo.set_loop_cond_addr(reinterpret_cast<uint64_t>(&loopCond));
    opMappingInfo.set_flag(0x01);
    aicpu::dump::Task* task = opMappingInfo.add_task();
    task->set_task_id(taskId);
    task->set_stream_id(streamId);

    std::string opMappingInfoStr;
    opMappingInfo.SerializeToString(&opMappingInfoStr);

    OpDumpTaskManager taskManager;
    const int32_t ret = taskManager.LoadOpMappingInfo(opMappingInfoStr.c_str(), opMappingInfoStr.length());
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, LoadOpMappingInfoSuccess02)
{
    // load succecc when streamId and taskId is invalid value
    const uint32_t modelId = 0U;
    const uint64_t stepId = 0UL;
    const uint64_t iterationsPerLoop = 1UL;
    const uint64_t loopCond = 1UL;
    const uint64_t streamId = INVALID_VAL + 1;
    const uint64_t taskId = INVALID_VAL + 1;

    aicpu::dump::OpMappingInfo opMappingInfo;
    opMappingInfo.set_dump_path("dump_path");
    opMappingInfo.set_model_name("model0");
    opMappingInfo.set_model_id(modelId);
    opMappingInfo.set_step_id_addr(reinterpret_cast<uint64_t>(&stepId));
    opMappingInfo.set_iterations_per_loop_addr(reinterpret_cast<uint64_t>(&iterationsPerLoop));
    opMappingInfo.set_loop_cond_addr(reinterpret_cast<uint64_t>(&loopCond));
    opMappingInfo.set_flag(0x01);
    aicpu::dump::Task* task = opMappingInfo.add_task();
    task->set_task_id(taskId);
    task->set_stream_id(streamId);

    std::string opMappingInfoStr;
    opMappingInfo.SerializeToString(&opMappingInfoStr);

    OpDumpTaskManager taskManager;
    const int32_t ret = taskManager.LoadOpMappingInfo(opMappingInfoStr.c_str(), opMappingInfoStr.length());
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeSuccess)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);
    aicpu::dump::OpMappingInfo opMappingInfo;

    const bool ret = dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), &opMappingInfo);

    EXPECT_TRUE(ret);
    EXPECT_EQ(opMappingInfo.dump_path(), "dump_path");
    EXPECT_EQ(opMappingInfo.model_name(), "model0");
    EXPECT_EQ(opMappingInfo.model_id(), 3U);
    EXPECT_EQ(opMappingInfo.flag(), 0x01U);
    ASSERT_EQ(opMappingInfo.task_size(), 1);
    const auto& task = opMappingInfo.task(0);
    EXPECT_EQ(task.task_id(), 5U);
    EXPECT_EQ(task.stream_id(), 7U);
    EXPECT_EQ(task.op().op_name(), "tlv_op");
    EXPECT_EQ(task.tasktype(), aicpu::dump::Task::AICORE);
    ASSERT_EQ(task.input_size(), 1);
    EXPECT_EQ(task.input(0).shape().dim(0), 2U);
    EXPECT_EQ(task.input(0).addr_type(), aicpu::dump::RAW_ADDR);
    ASSERT_EQ(task.output_size(), 1);
    EXPECT_EQ(task.output(0).original_name(), "origin_output");
    EXPECT_EQ(task.output(0).dim_range_size(), 1);
    EXPECT_EQ(task.output(0).dim_range(0).dim_end(), 1U);
    ASSERT_EQ(task.space_size(), 1);
    EXPECT_EQ(task.space(0).data_addr(), 0x3000U);
    ASSERT_EQ(task.buffer_size(), 1);
    EXPECT_EQ(task.buffer(0).buffer_type(), aicpu::dump::L1);
    ASSERT_EQ(task.attr_size(), 1);
    EXPECT_EQ(task.attr(0).name(), "attr_name");
    ASSERT_EQ(task.context_size(), 1);
    EXPECT_EQ(task.context(0).input(0).address(), 0x5000U);
}

TEST_F(AicpuDumpTaskTest, DumpTransportSerializeMatchesGoldenBytes)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(
        aicpu::dump::DumpTransTaskType::kAiCore, aicpu::dump::DumpTransAddressType::kRaw,
        aicpu::dump::DumpTransAddressType::kRaw, true);
    const std::string expected =
        "01544C5601001000240100000200000001002701010964756D705F7061746802010003010100040101000501010006010100"
        "07010101080101300200E6010102010502020107030206746C765F6F70040205546C764F700702010B0802010D10001F0110"
        "010E0210010203100204040410028020051001100610020404071001021100460111010E0211010203110204040411028040"
        "05110D6F726967696E5F6F7574707574061101020711010E08110102091101100A110204040B1101020C1101041800040218"
        "010112000902120280600312012013000A02130380800103130140140019011409617474725F6E616D6502140A617474725F"
        "76616C75651500220115010B0215010D16000A01160380A0010216010817000A01160380C00102160108";

    EXPECT_EQ(BytesToHex(payload), expected);
}

TEST_F(AicpuDumpTaskTest, DumpTransportExplicitPresenceRoundTrip)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(
        aicpu::dump::DumpTransTaskType::kAiCore, aicpu::dump::DumpTransAddressType::kRaw,
        aicpu::dump::DumpTransAddressType::kRaw, true);
    aicpu::dump::DumpTransportInfo decoded;

    ASSERT_EQ(decoded.Deserialize(payload.data(), payload.size()), aicpu::dump::DumpTransStatus::kOk);
    const aicpu::dump::DumpTransModelInfo& model = decoded.GetModel();
    EXPECT_TRUE(model.HasModelName());
    EXPECT_TRUE(model.HasModelId());
    EXPECT_TRUE(model.HasStepIdAddr());
    EXPECT_TRUE(model.HasIterationsPerLoopAddr());
    EXPECT_TRUE(model.HasLoopCondAddr());
    EXPECT_TRUE(model.GetModelName().empty());
    EXPECT_EQ(model.GetModelId(), 0U);
    EXPECT_EQ(model.GetStepIdAddr(), 0U);
    EXPECT_EQ(model.GetIterationsPerLoopAddr(), 0U);
    EXPECT_EQ(model.GetLoopCondAddr(), 0U);

    std::vector<uint8_t> reencoded;
    ASSERT_EQ(decoded.Serialize(reencoded), aicpu::dump::DumpTransStatus::kOk);
    EXPECT_EQ(reencoded, payload);
}

TEST_F(AicpuDumpTaskTest, DumpTransportDeserializeFailureDoesNotModifyOutput)
{
    aicpu::dump::DumpTransportInfo decoded;
    aicpu::dump::DumpTransModelInfo originalModel;
    originalModel.SetDumpPath("before_failure");
    decoded.SetModel(std::move(originalModel));
    aicpu::dump::DumpTransTaskInfo originalTask;
    originalTask.SetTaskId(99U);
    decoded.AddTask(std::move(originalTask));
    std::vector<uint8_t> invalidPayload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);
    invalidPayload.pop_back();

    EXPECT_EQ(
        decoded.Deserialize(invalidPayload.data(), invalidPayload.size()),
        aicpu::dump::DumpTransStatus::kInvalidFormat);
    EXPECT_EQ(decoded.GetModel().GetDumpPath(), "before_failure");
    ASSERT_EQ(decoded.GetTaskCount(), 1U);
    const aicpu::dump::DumpTransTaskInfo* task = nullptr;
    ASSERT_EQ(decoded.GetTask(0U, task), aicpu::dump::DumpTransStatus::kOk);
    ASSERT_NE(task, nullptr);
    EXPECT_EQ(task->GetTaskId(), 99U);
}

TEST_F(AicpuDumpTaskTest, DumpTransportZigZagBoundaryRoundTrip)
{
    constexpr int64_t values[] = {0, -1, 1, std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()};
    for (const int64_t value : values) {
        EXPECT_EQ(aicpu::wire::ZigZagDecode(aicpu::wire::ZigZagEncode(value)), value);
    }
}

TEST_F(AicpuDumpTaskTest, DumpTransportEnumMappingsPreserveValues)
{
    aicpu::dump::AddressType addressType = aicpu::dump::TRADITIONAL_ADDR;
    EXPECT_TRUE(
        dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kTraditional, addressType));
    EXPECT_EQ(addressType, aicpu::dump::TRADITIONAL_ADDR);
    EXPECT_TRUE(dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kNoTiling, addressType));
    EXPECT_EQ(addressType, aicpu::dump::NOTILING_ADDR);
    EXPECT_TRUE(dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kRaw, addressType));
    EXPECT_EQ(addressType, aicpu::dump::RAW_ADDR);
    EXPECT_TRUE(dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kNanoIo, addressType));
    EXPECT_EQ(addressType, aicpu::dump::NANO_IO_ADDR);
    EXPECT_TRUE(dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kNanoWeight, addressType));
    EXPECT_EQ(addressType, aicpu::dump::NANO_WEIGHT_ADDR);
    EXPECT_TRUE(dump_transport_detail::ConvertAddressType(aicpu::dump::DumpTransAddressType::kNanoWork, addressType));
    EXPECT_EQ(addressType, aicpu::dump::NANO_WORK_ADDR);
    const aicpu::dump::DumpTransAddressType invalidAddressType = static_cast<aicpu::dump::DumpTransAddressType>(6U);
    EXPECT_FALSE(dump_transport_detail::ConvertAddressType(invalidAddressType, addressType));

    aicpu::dump::DumpData dumpData = aicpu::dump::TENSOR_DUMP_DATA;
    EXPECT_TRUE(dump_transport_detail::ConvertDumpData(aicpu::dump::DumpTransDumpData::kTensor, dumpData));
    EXPECT_EQ(dumpData, aicpu::dump::TENSOR_DUMP_DATA);
    EXPECT_TRUE(dump_transport_detail::ConvertDumpData(aicpu::dump::DumpTransDumpData::kStats, dumpData));
    EXPECT_EQ(dumpData, aicpu::dump::STATS_DUMP_DATA);
    const aicpu::dump::DumpTransDumpData invalidDumpData = static_cast<aicpu::dump::DumpTransDumpData>(2U);
    EXPECT_FALSE(dump_transport_detail::ConvertDumpData(invalidDumpData, dumpData));

    aicpu::dump::Task::TaskType taskType = aicpu::dump::Task::AICORE;
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kAiCore, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::AICORE);
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kAiCpu, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::AICPU);
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kDebug, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::DEBUG);
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kSdma, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::SDMA);
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kFftsPlus, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::FFTSPLUS);
    EXPECT_TRUE(dump_transport_detail::ConvertTaskType(aicpu::dump::DumpTransTaskType::kDsa, taskType));
    EXPECT_EQ(taskType, aicpu::dump::Task::DSA);
    const aicpu::dump::DumpTransTaskType invalidTaskType = static_cast<aicpu::dump::DumpTransTaskType>(6U);
    EXPECT_FALSE(dump_transport_detail::ConvertTaskType(invalidTaskType, taskType));
}

TEST_F(AicpuDumpTaskTest, DumpTransportSchemaDecodesAllEnumValues)
{
    constexpr aicpu::dump::DumpTransDumpData dumpDataValues[] = {
        aicpu::dump::DumpTransDumpData::kTensor, aicpu::dump::DumpTransDumpData::kStats};
    for (size_t i = 0U; i < (sizeof(dumpDataValues) / sizeof(dumpDataValues[0])); ++i) {
        aicpu::dump::DumpTransDumpData value = aicpu::dump::DumpTransDumpData::kTensor;
        EXPECT_EQ(
            aicpu::dump::DumpWireSchema::DecodeEnumValue(static_cast<uint64_t>(i), value),
            aicpu::dump::DumpTransStatus::kOk);
        EXPECT_EQ(value, dumpDataValues[i]);
    }

    constexpr aicpu::dump::DumpTransTaskType taskTypeValues[] = {
        aicpu::dump::DumpTransTaskType::kAiCore,   aicpu::dump::DumpTransTaskType::kAiCpu,
        aicpu::dump::DumpTransTaskType::kDebug,    aicpu::dump::DumpTransTaskType::kSdma,
        aicpu::dump::DumpTransTaskType::kFftsPlus, aicpu::dump::DumpTransTaskType::kDsa};
    for (size_t i = 0U; i < (sizeof(taskTypeValues) / sizeof(taskTypeValues[0])); ++i) {
        aicpu::dump::DumpTransTaskType value = aicpu::dump::DumpTransTaskType::kAiCore;
        EXPECT_EQ(
            aicpu::dump::DumpWireSchema::DecodeEnumValue(static_cast<uint64_t>(i), value),
            aicpu::dump::DumpTransStatus::kOk);
        EXPECT_EQ(value, taskTypeValues[i]);
    }

    constexpr aicpu::dump::DumpTransAddressType addressTypeValues[] = {
        aicpu::dump::DumpTransAddressType::kTraditional, aicpu::dump::DumpTransAddressType::kNoTiling,
        aicpu::dump::DumpTransAddressType::kRaw,         aicpu::dump::DumpTransAddressType::kNanoIo,
        aicpu::dump::DumpTransAddressType::kNanoWeight,  aicpu::dump::DumpTransAddressType::kNanoWork};
    for (size_t i = 0U; i < (sizeof(addressTypeValues) / sizeof(addressTypeValues[0])); ++i) {
        aicpu::dump::DumpTransAddressType value = aicpu::dump::DumpTransAddressType::kTraditional;
        EXPECT_EQ(
            aicpu::dump::DumpWireSchema::DecodeEnumValue(static_cast<uint64_t>(i), value),
            aicpu::dump::DumpTransStatus::kOk);
        EXPECT_EQ(value, addressTypeValues[i]);
    }

    aicpu::dump::DumpTransDumpData dumpData = aicpu::dump::DumpTransDumpData::kTensor;
    aicpu::dump::DumpTransTaskType taskType = aicpu::dump::DumpTransTaskType::kAiCore;
    aicpu::dump::DumpTransAddressType addressType = aicpu::dump::DumpTransAddressType::kTraditional;
    aicpu::dump::DumpTransWorkspaceType workspaceType = aicpu::dump::DumpTransWorkspaceType::kLog;
    aicpu::dump::DumpTransBufferType bufferType = aicpu::dump::DumpTransBufferType::kL1;
    EXPECT_EQ(aicpu::dump::DumpWireSchema::DecodeEnumValue(0U, workspaceType), aicpu::dump::DumpTransStatus::kOk);
    EXPECT_EQ(aicpu::dump::DumpWireSchema::DecodeEnumValue(0U, bufferType), aicpu::dump::DumpTransStatus::kOk);
    EXPECT_EQ(aicpu::dump::DumpWireSchema::DecodeEnumValue(2U, dumpData), aicpu::dump::DumpTransStatus::kInvalidFormat);
    EXPECT_EQ(aicpu::dump::DumpWireSchema::DecodeEnumValue(6U, taskType), aicpu::dump::DumpTransStatus::kInvalidFormat);
    EXPECT_EQ(
        aicpu::dump::DumpWireSchema::DecodeEnumValue(6U, addressType), aicpu::dump::DumpTransStatus::kInvalidFormat);
    EXPECT_EQ(
        aicpu::dump::DumpWireSchema::DecodeEnumValue(1U, workspaceType), aicpu::dump::DumpTransStatus::kInvalidFormat);
    EXPECT_EQ(
        aicpu::dump::DumpWireSchema::DecodeEnumValue(1U, bufferType), aicpu::dump::DumpTransStatus::kInvalidFormat);
}

TEST_F(AicpuDumpTaskTest, DumpTransportAdapterRejectsNullArguments)
{
    aicpu::dump::DumpTransInputInfo input;
    aicpu::dump::DumpTransModelInfo model;
    aicpu::dump::DumpTransTaskInfo task;
    aicpu::dump::OpMappingInfo output;
    const uint8_t shortPayload[] = {0x01U, 0x54U, 0x4CU};

    EXPECT_FALSE(dump_transport_detail::CopyTensorInfo(input, static_cast<aicpu::dump::Input*>(nullptr)));
    EXPECT_FALSE(dump_transport_detail::CopyModel(model, nullptr));
    EXPECT_FALSE(dump_transport_detail::CopyTask(task, nullptr));
    EXPECT_FALSE(dump_transport_detail::DecodeTlvPayload(nullptr, 0U, &output));
    EXPECT_FALSE(dump_transport_detail::IsTlvPayload(nullptr, 0U));
    EXPECT_FALSE(dump_transport_detail::IsTlvPayload(shortPayload, sizeof(shortPayload)));
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeAcceptsUpperBoundEnumValues)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(
        aicpu::dump::DumpTransTaskType::kDsa, aicpu::dump::DumpTransAddressType::kNanoWork,
        aicpu::dump::DumpTransAddressType::kNanoWork);
    aicpu::dump::OpMappingInfo opMappingInfo;

    const bool ret = dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), &opMappingInfo);

    ASSERT_TRUE(ret);
    ASSERT_EQ(opMappingInfo.task_size(), 1);
    const auto& task = opMappingInfo.task(0);
    EXPECT_EQ(task.tasktype(), aicpu::dump::Task::DSA);
    ASSERT_EQ(task.input_size(), 1);
    EXPECT_EQ(task.input(0).addr_type(), aicpu::dump::NANO_WORK_ADDR);
    ASSERT_EQ(task.output_size(), 1);
    EXPECT_EQ(task.output(0).addr_type(), aicpu::dump::NANO_WORK_ADDR);
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeRejectsTaskTypeAboveUpperBound)
{
    const auto invalidTaskType =
        static_cast<aicpu::dump::DumpTransTaskType>(static_cast<uint32_t>(aicpu::dump::DumpTransTaskType::kDsa) + 1U);
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(invalidTaskType);
    aicpu::dump::OpMappingInfo opMappingInfo;

    const bool ret = dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), &opMappingInfo);

    EXPECT_FALSE(ret);
    EXPECT_EQ(opMappingInfo.task_size(), 0);
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeRejectsAddressTypeAboveUpperBound)
{
    const auto invalidAddressType = static_cast<aicpu::dump::DumpTransAddressType>(
        static_cast<uint32_t>(aicpu::dump::DumpTransAddressType::kNanoWork) + 1U);
    const std::vector<uint8_t> payload =
        BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore, invalidAddressType);
    aicpu::dump::OpMappingInfo opMappingInfo;

    const bool ret = dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), &opMappingInfo);

    EXPECT_FALSE(ret);
    EXPECT_EQ(opMappingInfo.task_size(), 0);
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeRejectsOutputAddressTypeAboveUpperBound)
{
    const auto invalidAddressType = static_cast<aicpu::dump::DumpTransAddressType>(
        static_cast<uint32_t>(aicpu::dump::DumpTransAddressType::kNanoWork) + 1U);
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(
        aicpu::dump::DumpTransTaskType::kAiCore, aicpu::dump::DumpTransAddressType::kRaw, invalidAddressType);
    aicpu::dump::OpMappingInfo opMappingInfo;

    const bool ret = dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), &opMappingInfo);

    EXPECT_FALSE(ret);
    EXPECT_EQ(opMappingInfo.task_size(), 0);
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDecodeRejectsNullOutput)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);

    EXPECT_FALSE(dump_transport_detail::DecodeTlvPayload(payload.data(), payload.size(), nullptr));
}

TEST_F(AicpuDumpTaskTest, DumpTransportPayloadDetectionSuccess)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);

    EXPECT_TRUE(dump_transport_detail::IsTlvPayload(payload.data(), payload.size()));
}

TEST_F(AicpuDumpTaskTest, LoadOpMappingInfoTlvPayloadSuccess)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);
    OpDumpTaskManager taskManager;

    const int32_t ret = taskManager.LoadOpMappingInfo(
        reinterpret_cast<const char_t*>(payload.data()), static_cast<uint32_t>(payload.size()));

    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    EXPECT_FALSE(taskManager.dumpTaskMap_.empty());
    taskManager.ClearResource();
}

TEST_F(AicpuDumpTaskTest, LoadOpMappingInfoInvalidTlvPayloadFailed)
{
    std::vector<uint8_t> payload = {0x01U, 0x54U, 0x4CU, 0x56U};
    OpDumpTaskManager taskManager;

    const int32_t ret = taskManager.LoadOpMappingInfo(
        reinterpret_cast<const char_t*>(payload.data()), static_cast<uint32_t>(payload.size()));

    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    EXPECT_TRUE(taskManager.dumpTaskMap_.empty());
}

TEST_F(AicpuDumpTaskTest, DumpOpInfoForUnknowShapeTlvPayloadSuccess)
{
    const std::vector<uint8_t> payload = BuildDumpTransportPayload(aicpu::dump::DumpTransTaskType::kAiCore);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    MOCKER_CPP(&OpDumpTaskManager::DoDump).stubs().will(returnValue(AICPU_SCHEDULE_OK));

    const int32_t ret = taskManager.DumpOpInfoForUnknowShape(
        reinterpret_cast<uint64_t>(payload.data()), static_cast<uint64_t>(payload.size()));

    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, isSupportKfcDumpUTCust)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, true);
    bool ret = opDumpTask->IsSupportKfcDump();
    EXPECT_EQ(ret, true);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, isSupportKfcDumpUTFfts)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;
    opDumpTask->taskType_ = aicpu::dump::Task::FFTSPLUS;
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    bool ret = opDumpTask->IsSupportKfcDump();
    EXPECT_EQ(ret, false);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, isSupportKfcDumpUTNoKfcApi)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFakeFail));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    bool ret = opDumpTask->IsSupportKfcDump();
    EXPECT_EQ(ret, false);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, GetDumpOpTaskDataforKfcUTSuccess)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;
    const KfcDumpTask dumpInfo(0, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    KfcDumpInfo* kfcDumpInfo = nullptr;
    const int32_t ret = taskManager.GetDumpOpTaskDataforKfc(dumpInfo, &kfcDumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, GetDumpOpTaskDataforKfcUTFail)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    const KfcDumpTask dumpInfo(0, 0, 0);
    const KfcDumpTask taskKey(1, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    KfcDumpInfo* kfcDumpInfo = nullptr;
    const int32_t ret = taskManager.GetDumpOpTaskDataforKfc(taskKey, &kfcDumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, DumpOpTaskDataforKfcUTSuccess)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;
    const KfcDumpTask dumpInfo(0, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    const std::string content = "stub";
    uint32_t length = 20;
    const int32_t ret = taskManager.DumpOpTaskDataforKfc(dumpInfo, (void*)content.c_str(), length);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, DumpOpTaskDataforKfcUTFail)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    const KfcDumpTask dumpInfo(0, 0, 0);
    const KfcDumpTask taskKey(1, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    const std::string content = "stub";
    uint32_t length = 20;
    const int32_t ret = taskManager.DumpOpTaskDataforKfc(taskKey, (void*)content.c_str(), length);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, IsCustDumpTaskUTNotFound)
{
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.custDumpTaskMap_.clear();

    const bool ret = taskManager.IsCustDumpTask(123U, 456U);

    EXPECT_FALSE(ret);
}

TEST_F(AicpuDumpTaskTest, GetKfcDumpInfoUTSuccess)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    opDumpTask->dumpMode_ = DumpMode::STATS_DUMP_DATA;
    opDumpTask->opName_ = "TestKfcDump_01";
    opDumpTask->opType_ = "TestKfcDump";
    opDumpTask->opWorkspaceAddr_.push_back(44442222);
    opDumpTask->opWorkspaceSize_.push_back(25);
    opDumpTask->inputsDataType_.push_back(1);
    opDumpTask->inputsFormat_.push_back(1);
    opDumpTask->inputsShape_.push_back({2, 2, 3});
    opDumpTask->inputsOriginShape_.push_back({2, 4, 5});
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::NOTILING_ADDR);
    opDumpTask->inputsBaseAddr_.push_back(0x33332222);
    opDumpTask->inputsSize_.push_back(4);
    const uint32_t dataLen = 10U;
    std::shared_ptr<uint32_t[]> datas(new uint32_t[dataLen]);
    ::toolkit::dumpdata::OpInput* opInput = opDumpTask->baseDumpData_.add_input();
    if (opInput != nullptr) {
        opInput->set_address(datas.get());
    }
    ::toolkit::dumpdata::OpOutput* opOutput = opDumpTask->baseDumpData_.add_output();
    if (opInput != nullptr) {
        opOutput->set_address(datas.get());
    }
    opDumpTask->outputsDataType_.push_back(2);
    opDumpTask->outputsFormat_.push_back(3);
    opDumpTask->outputsShape_.push_back({2, 2, 3});
    opDumpTask->outputsOriginShape_.push_back({2, 4, 5});
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::NOTILING_ADDR);
    opDumpTask->outputsBaseAddr_.push_back(0x11112222);
    opDumpTask->outputSize_.push_back(8);

    const KfcDumpTask dumpInfo(0, 0, 1);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    KfcDumpInfo* kfcDumpInfo = nullptr;
    const int32_t ret = taskManager.GetDumpOpTaskDataforKfc(dumpInfo, &kfcDumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, ProcessDumpStatisticForKfcDumpUTSuccess)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 2);
    const std::string dumpFilePath = "./test/";
    MOCKER_CPP(&OpDumpTask::IsSupportKfcDump).stubs().will(returnValue(true));
    MOCKER_CPP(&OpDumpTask::CheckAndGetKfcDumpStatsAPI).stubs().will(invoke(CheckAndGetKfcDumpStatsAPIFake));
    opDumpTask->kfcDumpFunc_ = &AicpuKfcDumpSrvLaunch;
    TaskInfoExt dumpTaskInfo = {};
    dumpTaskInfo.streamId_ = 0;
    dumpTaskInfo.taskId_ = 2;
    dumpTaskInfo.indexId_ = 0;
    KfcDumpTask dumpInfo(0, 2, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    auto ret = opDumpTask->ProcessDumpStatistic(dumpTaskInfo, dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    ret = opDumpTask->ProcessDumpStatistic(dumpTaskInfo, dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    ret = opDumpTask->ProcessDumpStatistic(dumpTaskInfo, dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, DumpOpInfoForUnknowShapeForKfcDumpUtSuccess)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));
    // load success at normal situation
    const uint32_t modelId = 0U;
    const uint64_t stepId = 0UL;
    const uint64_t iterationsPerLoop = 1UL;
    const uint64_t loopCond = 1UL;
    const uint64_t streamId = 1;
    const uint64_t taskId = 1;
    const int32_t dataType = 7; // int32
    aicpu::dump::OpMappingInfo opMappingInfo;
    opMappingInfo.set_dump_path("dump_path");
    opMappingInfo.set_model_name("model0");
    opMappingInfo.set_model_id(modelId);
    opMappingInfo.set_step_id_addr(reinterpret_cast<uint64_t>(&stepId));
    opMappingInfo.set_iterations_per_loop_addr(reinterpret_cast<uint64_t>(&iterationsPerLoop));
    opMappingInfo.set_loop_cond_addr(reinterpret_cast<uint64_t>(&loopCond));
    opMappingInfo.set_flag(0x01);
    opMappingInfo.set_dump_data(0x01);
    {
        aicpu::dump::Task* task = opMappingInfo.add_task();
        task->set_task_id(taskId);
        task->set_stream_id(streamId);
        task->set_tasktype(aicpu::dump::Task::AICPU);
        aicpu::dump::Op* op = task->mutable_op();
        op->set_op_name("op_n a.m\\ /e");
        op->set_op_type("op_t y.p\\e/ rr");

        aicpu::dump::Output* output = task->add_output();
        output->set_data_type(dataType);
        output->set_format(1);
        aicpu::dump::Shape* shape = output->mutable_shape();
        shape->add_dim(2);
        shape->add_dim(3);
        aicpu::dump::Shape* originShape = output->mutable_origin_shape();
        originShape->add_dim(2);
        originShape->add_dim(3);
        int32_t data[6] = {1, 2, 3, 4, 5, 6};
        int32_t* p = &data[0];
        output->set_address(reinterpret_cast<uint64_t>(&p));
        output->set_original_name("original_name");
        output->set_original_output_index(11);
        output->set_original_output_data_type(dataType);
        output->set_original_output_format(1);
        output->set_size(sizeof(data));

        aicpu::dump::Input* input = task->add_input();
        input->set_data_type(dataType);
        input->set_format(1);
        aicpu::dump::Shape* inShape = input->mutable_shape();
        inShape->add_dim(2);
        inShape->add_dim(3);
        aicpu::dump::Shape* inputOriginShape = input->mutable_origin_shape();
        inputOriginShape->add_dim(2);
        inputOriginShape->add_dim(3);
        int32_t inData[6] = {10, 20, 30, 40, 50, 60};
        input->set_address(reinterpret_cast<uint64_t>(&p));
        input->set_size(sizeof(inData));
    }
    std::string opMappingInfoStr;
    opMappingInfo.SerializeToString(&opMappingInfoStr);
    int32_t ret = 0;
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    ret = taskManager.DumpOpInfoForUnknowShape(opMappingInfoStr.c_str(), opMappingInfoStr.length());
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    {
        aicpu::dump::Task* task = opMappingInfo.add_task();
        task->set_task_id(taskId);
        task->set_stream_id(streamId);
        task->set_tasktype(aicpu::dump::Task::AICPU);
        aicpu::dump::Op* op = task->mutable_op();
        op->set_op_name("op_n a.m\\ /e");
        op->set_op_type("op_t y.p\\e/ rr");

        aicpu::dump::Output* output = task->add_output();
        output->set_data_type(dataType);
        output->set_format(1);
        aicpu::dump::Shape* shape = output->mutable_shape();
        shape->add_dim(2);
        shape->add_dim(3);
        aicpu::dump::Shape* originShape = output->mutable_origin_shape();
        originShape->add_dim(2);
        originShape->add_dim(3);
        int32_t data[6] = {1, 2, 3, 4, 5, 6};
        int32_t* p = &data[0];
        output->set_address(reinterpret_cast<uint64_t>(&p));
        output->set_original_name("original_name");
        output->set_original_output_index(11);
        output->set_original_output_data_type(dataType);
        output->set_original_output_format(1);
        output->set_size(sizeof(data));

        aicpu::dump::Input* input = task->add_input();
        input->set_data_type(dataType);
        input->set_format(1);
        aicpu::dump::Shape* inShape = input->mutable_shape();
        inShape->add_dim(2);
        inShape->add_dim(3);
        aicpu::dump::Shape* inputOriginShape = input->mutable_origin_shape();
        inputOriginShape->add_dim(2);
        inputOriginShape->add_dim(3);
        int32_t inData[6] = {10, 20, 30, 40, 50, 60};
        input->set_address(reinterpret_cast<uint64_t>(&p));
        input->set_size(sizeof(inData));
    }
    std::string opMappingInfoStr1;
    opMappingInfo.SerializeToString(&opMappingInfoStr1);
    ret = taskManager.DumpOpInfoForUnknowShape(opMappingInfoStr1.c_str(), opMappingInfoStr1.length());
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    ret = taskManager.DumpOpInfoForUnknowShape(0, 0);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    std::string opMappingInfoStr2 = "123";
    ret = taskManager.DumpOpInfoForUnknowShape(opMappingInfoStr2.c_str(), opMappingInfoStr2.length());
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
}
TEST_F(AicpuDumpTaskTest, GetDumpOpTaskDataforKfcUTFail1)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    const KfcDumpTask dumpInfo(0, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    KfcDumpInfo* kfcDumpInfo = nullptr;
    MOCKER_CPP(&OpDumpTaskManager::CreateKfcDumpInfo).stubs().will(returnValue(AICPU_SCHEDULE_ERROR_DUMP_FAILED));
    const int32_t ret = taskManager.GetDumpOpTaskDataforKfc(dumpInfo, &kfcDumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    taskManager.custDumpTaskMap_.clear();
}
TEST_F(AicpuDumpTaskTest, GetDumpOpTaskDataforKfcUTFail2)
{
    MOCKER(dlsym).stubs().will(invoke(dlsymFake));

    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->taskType_ = aicpu::dump::Task::AICPU;
    const KfcDumpTask dumpInfo(0, 0, 0);
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.SetCustDumpTaskFlag(0, 0, false);
    taskManager.MakeDumpOpInfoforKfc(dumpInfo, opDumpTask);
    KfcDumpInfo* kfcDumpInfo = nullptr;
    MOCKER_CPP(&OpDumpTaskManager::CreateKfcDumpInfo).stubs().will(returnValue(AICPU_SCHEDULE_OK));
    const int32_t ret = taskManager.GetDumpOpTaskDataforKfc(dumpInfo, &kfcDumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    taskManager.custDumpTaskMap_.clear();
}

TEST_F(AicpuDumpTaskTest, GetDumpOpTaskDataforKfcUTFail3)
{
    KfcDumpInfo** dumpInfo = nullptr;
    KfcDumpTask taskinfo;
    std::shared_ptr<OpDumpTask> dumpTask = nullptr;
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.kfcDumpTaskMap_.insert(std::make_pair(taskinfo, dumpTask));
    int32_t ret = 0;
    ret = taskManager.GetDumpOpTaskDataforKfc(taskinfo, dumpInfo);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    void* dumpData = nullptr;
    uint32_t length = 0;
    ret = taskManager.DumpOpTaskDataforKfc(taskinfo, dumpData, length);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
}

// ============================================================================
// DumpSessionManager Tests
// ============================================================================

TEST_F(AicpuDumpTaskTest, DumpSessionManagerGetInstanceTest)
{
    DumpSessionManager& instance1 = DumpSessionManager::GetInstance();
    DumpSessionManager& instance2 = DumpSessionManager::GetInstance();
    EXPECT_EQ(&instance1, &instance2);
}

TEST_F(AicpuDumpTaskTest, DumpSessionManagerGetInstanceNotNullTest)
{
    DumpSessionManager& instance = DumpSessionManager::GetInstance();
    EXPECT_NE(&instance, nullptr);
}

TEST_F(AicpuDumpTaskTest, GetSessionCreateNewTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x12345678));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(1001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    IDE_SESSION session = manager.GetSession(1234, 0);
    EXPECT_NE(session, nullptr);
    EXPECT_EQ(session, (void*)0x12345678);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, GetSessionReuseTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xABCDEF00));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(2001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    IDE_SESSION session1 = manager.GetSession(5678, 1);
    IDE_SESSION session2 = manager.GetSession(5678, 1);
    EXPECT_EQ(session1, session2);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, GetSessionDifferentThreadTest)
{
    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x11111111)).then(returnValue((void*)0x22222222));

    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(3001UL)).then(returnValue(3002UL));

    IDE_SESSION session1 = manager.GetSession(1111, 0);
    EXPECT_EQ(session1, (void*)0x11111111);

    IDE_SESSION session2 = manager.GetSession(1111, 0);
    EXPECT_EQ(session2, (void*)0x22222222);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, GetSessionIdeDumpStartFailTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(4001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    IDE_SESSION session = manager.GetSession(9999, 0);
    EXPECT_EQ(session, nullptr);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionCreateNewTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x33333333));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(5001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions(); // Clear existing sessions

    IDE_SESSION session = manager.ReacquireSession(8888, 0);
    EXPECT_NE(session, nullptr);
    EXPECT_EQ(session, (void*)0x33333333);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionRecreateTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x44444444)).then(returnValue((void*)0x55555555));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(6001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session1 = manager.GetSession(7777, 0);
    EXPECT_EQ(session1, (void*)0x44444444);

    IDE_SESSION session2 = manager.ReacquireSession(7777, 0);
    EXPECT_EQ(session2, (void*)0x55555555);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionFailTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(7001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session = manager.ReacquireSession(6666, 0);
    EXPECT_EQ(session, nullptr);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionAfterCloseFailTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x66666666)).then(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(8001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session1 = manager.GetSession(5555, 0);
    EXPECT_NE(session1, nullptr);

    IDE_SESSION session2 = manager.ReacquireSession(5555, 0);
    EXPECT_EQ(session2, nullptr);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, CloseAllSessionsSuccessTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR)).then(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x77777777)).then(returnValue((void*)0x88888888));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(9001UL)).then(returnValue(9002UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session1 = manager.GetSession(4444, 0);
    IDE_SESSION session2 = manager.GetSession(4444, 0);

    manager.CloseAllSessions();
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

TEST_F(AicpuDumpTaskTest, CloseAllSessionsEmptyMapTest)
{
    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions(); // Already empty
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

TEST_F(AicpuDumpTaskTest, CreateIdeDumpSessionSuccessTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0x99999999));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    IDE_SESSION session = manager.CreateIdeDumpSession(1234, 0);
    EXPECT_NE(session, nullptr);
    EXPECT_EQ(session, (void*)0x99999999);
}

TEST_F(AicpuDumpTaskTest, CreateIdeDumpSessionFailTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    IDE_SESSION session = manager.CreateIdeDumpSession(5678, 1);
    EXPECT_EQ(session, nullptr);
}

// ============================================================================
// OpDumpTask.Dump Tests (Failure Retry)
// ============================================================================

TEST_F(AicpuDumpTaskTest, DumpIdeDumpDataSuccessTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;

    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);

    IDE_SESSION mockSession = (void*)0xAAAA1111;

    MOCKER_CPP(&IdeDumpData).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));

    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), mockSession, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, DumpReacquireSuccessTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;

    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);

    IDE_SESSION mockSession = (void*)0xAAAA2222;

    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xAAAA3333));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(1111UL));

    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = mockSession;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, DumpReacquireFailTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;

    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);

    IDE_SESSION mockSession = (void*)0xAAAA4444;

    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(2222UL));

    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = mockSession;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

// ============================================================================
// DoDumpTensor / DoDumpStats Tests
// ============================================================================

TEST_F(AicpuDumpTaskTest, DoDumpTensorGetSessionFailTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    opDumpTask->buffSize_ = 1024;
    opDumpTask->buff_ = std::make_unique<char[]>(1024);
    opDumpTask->offset_ = 1024;

    const std::string dumpFilePath = "/tmp/dump";

    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(3333UL));

    DumpSessionManager::GetInstance().CloseAllSessions();

    const auto ret = opDumpTask->DoDumpTensor(dumpFilePath);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, DoDumpStatsGetSessionFailTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;

    const std::string dumpFilePath = "/tmp/dump";
    const std::string content = "test stats";

    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(4444UL));

    DumpSessionManager::GetInstance().CloseAllSessions();

    const auto ret = opDumpTask->DoDumpStats(dumpFilePath, content);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

// ============================================================================
// Log Validation Tests (新增日志调用路径验证)
// ============================================================================

TEST_F(AicpuDumpTaskTest, PreProcessOutputLogTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";

    aicpu::dump::Task task;
    aicpu::dump::Output* output = task.add_output();
    ASSERT_NE(output, nullptr);
    output->set_data_type(7);
    output->set_format(0);
    output->set_address(0x1000U);
    output->set_addr_type(aicpu::dump::AddressType::TRADITIONAL_ADDR);
    output->set_size(16U);

    ::toolkit::dumpdata::DumpData dumpData;
    const auto ret = opDumpTask->PreProcessOutput(task, dumpData);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    EXPECT_EQ(opDumpTask->outputsBaseAddr_.size(), 1U);
}

TEST_F(AicpuDumpTaskTest, PreProcessInputLogTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";

    aicpu::dump::Task task;
    aicpu::dump::Input* input = task.add_input();
    ASSERT_NE(input, nullptr);
    input->set_data_type(7);
    input->set_format(0);
    input->set_address(0x2000U);
    input->set_addr_type(aicpu::dump::AddressType::TRADITIONAL_ADDR);
    input->set_size(32U);

    ::toolkit::dumpdata::DumpData dumpData;
    const auto ret = opDumpTask->PreProcessInput(task, dumpData);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    EXPECT_EQ(opDumpTask->inputsBaseAddr_.size(), 1U);
}

TEST_F(AicpuDumpTaskTest, GetInputDataAddrLogTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = true;

    uint64_t testAddr = 0x5000U;
    opDumpTask->inputsBaseAddr_.push_back(testAddr);
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::RAW_ADDR);

    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, testAddr);
}

TEST_F(AicpuDumpTaskTest, GetDumpNumberOptionalParamBranchTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    uint64_t dumpNum = 0U;

    opDumpTask->optionalParam_.hasStepId = true;
    opDumpTask->optionalParam_.stepIdAddr = nullptr;
    EXPECT_EQ(opDumpTask->GetDumpNumber(dumpNum), AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    uint64_t stepId = 3U;
    opDumpTask->optionalParam_.stepIdAddr = &stepId;
    opDumpTask->optionalParam_.hasIterationsPerLoop = true;
    opDumpTask->optionalParam_.iterationsPerLoopAddr = nullptr;
    EXPECT_EQ(opDumpTask->GetDumpNumber(dumpNum), AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    uint64_t iterationsPerLoop = 4U;
    opDumpTask->optionalParam_.iterationsPerLoopAddr = &iterationsPerLoop;
    opDumpTask->optionalParam_.hasLoopCond = true;
    opDumpTask->optionalParam_.loopCondAddr = nullptr;
    EXPECT_EQ(opDumpTask->GetDumpNumber(dumpNum), AICPU_SCHEDULE_ERROR_DUMP_FAILED);

    uint64_t loopCond = 2U;
    opDumpTask->optionalParam_.loopCondAddr = &loopCond;
    EXPECT_EQ(opDumpTask->GetDumpNumber(dumpNum), AICPU_SCHEDULE_OK);
    EXPECT_EQ(dumpNum, 17U);
}

TEST_F(AicpuDumpTaskTest, PreProcessNoTilingInputOutputBranchTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    aicpu::dump::Task task;
    aicpu::dump::Input* input = task.add_input();
    ASSERT_NE(input, nullptr);
    input->set_data_type(7);
    input->set_format(0);
    input->set_address(0x3000U);
    input->set_addr_type(aicpu::dump::AddressType::NOTILING_ADDR);
    input->set_size(64U);
    input->set_offset(4U);
    input->mutable_shape()->add_dim(8);
    input->mutable_origin_shape()->add_dim(16);

    aicpu::dump::Output* output = task.add_output();
    ASSERT_NE(output, nullptr);
    output->set_data_type(7);
    output->set_format(0);
    output->set_address(0x4000U);
    output->set_addr_type(aicpu::dump::AddressType::NOTILING_ADDR);
    output->set_size(128U);
    output->set_offset(8U);
    output->mutable_shape()->add_dim(32);
    output->mutable_origin_shape()->add_dim(64);

    ::toolkit::dumpdata::DumpData dumpData;
    EXPECT_EQ(opDumpTask->PreProcessInput(task, dumpData), AICPU_SCHEDULE_OK);
    EXPECT_EQ(opDumpTask->PreProcessOutput(task, dumpData), AICPU_SCHEDULE_OK);

    ASSERT_EQ(dumpData.input_size(), 1);
    ASSERT_EQ(dumpData.output_size(), 1);
    EXPECT_EQ(dumpData.input(0).shape().dim_size(), 0);
    EXPECT_EQ(dumpData.output(0).shape().dim_size(), 0);
    EXPECT_EQ(opDumpTask->inputTotalSize_, 0U);
    EXPECT_EQ(opDumpTask->outputTotalSize_, 0U);
    EXPECT_EQ(opDumpTask->inputsSize_[0], 64U);
    EXPECT_EQ(opDumpTask->outputSize_[0], 128U);
    EXPECT_EQ(opDumpTask->inputsShape_[0].size(), 0U);
    EXPECT_EQ(opDumpTask->outputsShape_[0].size(), 0U);
}

TEST_F(AicpuDumpTaskTest, PreProcessBufferAndWorkspaceBranchTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    aicpu::dump::Task task;
    aicpu::dump::OpBuffer* buffer = task.add_buffer();
    ASSERT_NE(buffer, nullptr);
    buffer->set_buffer_type(aicpu::dump::BufferType::L1);
    buffer->set_address(0x5000U);
    buffer->set_size(256U);

    aicpu::dump::Workspace* workspace = task.add_space();
    ASSERT_NE(workspace, nullptr);
    workspace->set_type(aicpu::dump::Workspace::LOG);
    workspace->set_data_addr(0x6000U);
    workspace->set_size(512U);

    ::toolkit::dumpdata::DumpData dumpData;
    EXPECT_EQ(opDumpTask->PreProcessOpBuffer(task, dumpData), AICPU_SCHEDULE_OK);
    EXPECT_EQ(opDumpTask->PreProcessWorkspace(task, dumpData), AICPU_SCHEDULE_OK);

    ASSERT_EQ(dumpData.buffer_size(), 1);
    ASSERT_EQ(dumpData.space_size(), 1);
    EXPECT_EQ(opDumpTask->opBufferTotalSize_, 256U);
    EXPECT_EQ(opDumpTask->opWorkspaceTotalSize_, 512U);
    EXPECT_EQ(opDumpTask->opBufferAddr_[0], 0x5000U);
    EXPECT_EQ(opDumpTask->opWorkspaceAddr_[0], 0x6000U);
    EXPECT_EQ(opDumpTask->opWorkspaceSize_[0], 512U);
}

TEST_F(AicpuDumpTaskTest, NeedDumpBranchTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->endGraph_ = true;
    EXPECT_FALSE(opDumpTask->NeedDump(1U));

    opDumpTask->endGraph_ = false;
    opDumpTask->dumpStep_.singleStep.insert(1U);
    opDumpTask->optionalParam_.hasStepId = false;
    EXPECT_FALSE(opDumpTask->NeedDump(1U));

    opDumpTask->optionalParam_.hasStepId = true;
    opDumpTask->inputTotalSize_ = 8U;
    EXPECT_TRUE(opDumpTask->NeedDump(1U));
    EXPECT_FALSE(opDumpTask->NeedDump(2U));

    opDumpTask->dumpStep_.singleStep.clear();
    opDumpTask->dumpStep_.intervalStep.push_back({3U, 5U});
    EXPECT_TRUE(opDumpTask->NeedDump(4U));

    opDumpTask->inputTotalSize_ = 0U;
    opDumpTask->outputTotalSize_ = 0U;
    opDumpTask->opBufferTotalSize_ = 0U;
    opDumpTask->opWorkspaceTotalSize_ = 0U;
    EXPECT_FALSE(opDumpTask->NeedDump(4U));
}

TEST_F(AicpuDumpTaskTest, DumpPathBranchTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 2);
    opDumpTask->baseDumpPath_ = "/tmp/dump";
    opDumpTask->opName_ = "op n.a/m\\e";
    opDumpTask->opType_ = "type n.a/m\\e";
    opDumpTask->optionalParam_.hasModelName = true;
    opDumpTask->optionalParam_.modelName = "model";
    opDumpTask->optionalParam_.hasModelId = true;
    opDumpTask->optionalParam_.modelId = 7U;
    opDumpTask->optionalParam_.hasStepId = true;

    const DumpFileName dumpFileName(10U, 20U, 30U, 40U);
    const std::string path = opDumpTask->DumpPath(100U, 3U, dumpFileName, true);
    EXPECT_NE(path.find("/tmp/dump/model/7/3/"), std::string::npos);
    EXPECT_NE(path.find("type_n_a_m_e.op_n_a_m_eDebug.20.10.100"), std::string::npos);
    EXPECT_NE(path.find(".30.40.2"), std::string::npos);
}

TEST_F(AicpuDumpTaskTest, GetInputDataAddrBaseAddrZeroTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;

    opDumpTask->inputsBaseAddr_.push_back(0U);
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::AddressType::TRADITIONAL_ADDR);

    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, 0U);
}

TEST_F(AicpuDumpTaskTest, GetInputDataAddrRawAddrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;

    uint64_t testAddr = 0x4000U;
    opDumpTask->inputsBaseAddr_.push_back(testAddr);
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::RAW_ADDR);

    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, testAddr);
}

TEST_F(AicpuDumpTaskTest, GetInputDataAddrSingleOpTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = true;

    uint64_t testAddr = 0x5000U;
    opDumpTask->inputsBaseAddr_.push_back(testAddr);
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::RAW_ADDR);

    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, testAddr);
}

// ============================================================================
// Thread Safety Boundary Tests (线程安全边界测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, GetSessionConcurrentThreadsTest)
{
    MOCKER_CPP(&IdeDumpStart)
        .stubs()
        .will(returnValue((void*)0xAAAA0001))
        .then(returnValue((void*)0xAAAA0002))
        .then(returnValue((void*)0xAAAA0003))
        .then(returnValue((void*)0xAAAA0004));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    // 模拟4个不同线程调用
    MOCKER_CPP(&AicpuSchedule::GetTid).stubs().will(invoke(GetTidGake));

    IDE_SESSION session1 = manager.GetSession(1111, 0);
    IDE_SESSION session2 = manager.GetSession(1111, 0);
    IDE_SESSION session3 = manager.GetSession(1111, 0);
    IDE_SESSION session4 = manager.GetSession(1111, 0);

    // 不同线程应获得不同 session
    EXPECT_NE(session1, session2);
    EXPECT_NE(session2, session3);
    EXPECT_NE(session3, session4);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionConcurrentTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR)).then(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart)
        .stubs()
        .will(returnValue((void*)0xBBBB0001))
        .then(returnValue((void*)0xBBBB0002))
        .then(returnValue((void*)0xBBBB0003));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    MOCKER(AicpuSchedule::GetTid)
        .stubs()
        .will(returnValue(20001UL))
        .then(returnValue(20001UL))
        .then(returnValue(20002UL));

    IDE_SESSION session1 = manager.GetSession(2222, 0);
    IDE_SESSION session2 = manager.ReacquireSession(2222, 0);

    // 同线程重新获取应关闭旧 session 并创建新 session
    EXPECT_NE(session1, session2);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, DumpSessionManagerPrivateMemberAccessTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xCCCC0001));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(30001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    EXPECT_EQ(manager.sessionsMap_.size(), 0U);

    IDE_SESSION session = manager.GetSession(3333, 0);
    EXPECT_EQ(manager.sessionsMap_.size(), 1U);

    manager.CloseAllSessions();
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

// ============================================================================
// Edge Cases Tests (边界情况测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, GetSessionInvalidParamsTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(40001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    // 无效参数：hostPid=-1, deviceId=UINT32_MAX
    IDE_SESSION session = manager.GetSession(-1, UINT32_MAX);
    EXPECT_EQ(session, nullptr);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionNullptrInMapTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(50001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session = manager.ReacquireSession(4444, 0);
    EXPECT_EQ(session, nullptr);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, CloseAllSessionsWithNullptrSessionTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(60001UL));

    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session = manager.GetSession(5555, 0);
    EXPECT_EQ(session, nullptr);

    manager.CloseAllSessions();
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

// ============================================================================
// Dump Method Edge Cases (Dump方法边界情况测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, DumpNullSessionTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestNullSession";
    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);
    IDE_SESSION nullSession = nullptr;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), nullSession, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
}

TEST_F(AicpuDumpTaskTest, DumpZeroLenSuccessTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestZeroLen";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string path = "/tmp/dump";
    IDE_SESSION mockSession = (void*)0xDDDD0001;
    MOCKER_CPP(&IdeDumpData).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    const auto ret = opDumpTask->Dump(path, nullptr, 0U, mockSession, true);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
}

TEST_F(AicpuDumpTaskTest, DumpSessionReferenceUpdateTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestSessionRef";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);
    IDE_SESSION originalSession = (void*)0xDDDD0001;
    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xDDDD0002));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(11111UL));
    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = originalSession;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);
    EXPECT_NE(session, originalSession);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, DumpFirstFailReacquireNullTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestReacquireNull";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);
    IDE_SESSION mockSession = (void*)0xDDDD0003;
    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(22222UL));
    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = mockSession;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    EXPECT_EQ(session, nullptr);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

// ============================================================================
// GetOutputDataAddr Tests (GetOutputDataAddr方法全分支测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrTraditionalAddrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t expectedAddr = 0xABCD1234U;
    uint64_t baseBuffer[1] = {expectedAddr};
    opDumpTask->outputsBaseAddr_.push_back(reinterpret_cast<uint64_t>(baseBuffer));
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::TRADITIONAL_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, expectedAddr);
}

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrBaseAddrZeroTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    opDumpTask->outputsBaseAddr_.push_back(0U);
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::TRADITIONAL_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, 0U);
}

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrRawAddrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t testAddr = 0x7000U;
    opDumpTask->outputsBaseAddr_.push_back(testAddr);
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::RAW_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, testAddr);
}

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrSingleOpTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = true;
    uint64_t testAddr = 0x8000U;
    opDumpTask->outputsBaseAddr_.push_back(testAddr);
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::RAW_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, testAddr);
}

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrNotilingAddrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t finalDataAddr = 0xCAFE5678U;
    uint64_t level2[1] = {finalDataAddr};
    uint64_t level1[1] = {reinterpret_cast<uint64_t>(level2)};
    opDumpTask->outputsBaseAddr_.push_back(reinterpret_cast<uint64_t>(level1));
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::NOTILING_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, finalDataAddr);
}

// ============================================================================
// GetInputDataAddr Dereference Tests (指针解引用全路径测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, GetInputDataAddrTraditionalAddrRealMemTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t expectedAddr = 0x1234ABCDU;
    uint64_t baseBuffer[1] = {expectedAddr};
    opDumpTask->inputsBaseAddr_.push_back(reinterpret_cast<uint64_t>(baseBuffer));
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::TRADITIONAL_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, expectedAddr);
}

TEST_F(AicpuDumpTaskTest, GetInputDataAddrNotilingAddrTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t finalDataAddr = 0xBEEF1234U;
    uint64_t level2[1] = {finalDataAddr};
    uint64_t level1[1] = {reinterpret_cast<uint64_t>(level2)};
    opDumpTask->inputsBaseAddr_.push_back(reinterpret_cast<uint64_t>(level1));
    opDumpTask->inputsAddrType_.push_back(aicpu::dump::NOTILING_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetInputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, finalDataAddr);
}

TEST_F(AicpuDumpTaskTest, GetOutputDataAddrTraditionalAddrLogTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(0, 0);
    opDumpTask->opName_ = "TestLogOp";
    opDumpTask->skipAddressConversion_ = false;
    uint64_t expectedAddr = 0xFACE5678U;
    uint64_t baseBuffer[1] = {expectedAddr};
    opDumpTask->outputsBaseAddr_.push_back(reinterpret_cast<uint64_t>(baseBuffer));
    opDumpTask->outputsAddrType_.push_back(aicpu::dump::TRADITIONAL_ADDR);
    uint64_t dataAddr = 0U;
    opDumpTask->GetOutputDataAddr(dataAddr, 0);
    EXPECT_EQ(dataAddr, expectedAddr);
}

// ============================================================================
// DoDumpStats Success Path with DumpSessionManager (成功路径测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, DoDumpStatsSuccessWithSessionManagerTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string dumpFilePath = "/tmp/dump_stats";
    const std::string content = "test stats content";
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xEEEE2222));
    MOCKER_CPP(&IdeDumpData).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(70002UL));
    DumpSessionManager::GetInstance().CloseAllSessions();

    const auto ret = opDumpTask->DoDumpStats(dumpFilePath, content);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, DoDumpStatsRetrySuccessTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string dumpFilePath = "/tmp/dump_stats_retry";
    const std::string content = "test stats retry";
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xEEEE3333)).then(returnValue((void*)0xEEEE3334));
    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(70003UL));
    DumpSessionManager::GetInstance().CloseAllSessions();

    const auto ret = opDumpTask->DoDumpStats(dumpFilePath, content);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

// ============================================================================
// DumpSessionManager Error Handling (错误处理测试)
// ============================================================================

TEST_F(AicpuDumpTaskTest, CloseAllSessionsIdeDumpEndFailTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_UNKNOW_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xFFFF0001));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(80001UL));
    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session = manager.GetSession(1234, 0);
    EXPECT_NE(session, nullptr);

    manager.CloseAllSessions();
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

TEST_F(AicpuDumpTaskTest, ReacquireSessionIdeDumpEndFailTest)
{
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_UNKNOW_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xFFFF0002)).then(returnValue((void*)0xFFFF0003));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(90001UL));
    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session1 = manager.GetSession(1234, 0);
    EXPECT_EQ(session1, (void*)0xFFFF0002);

    IDE_SESSION session2 = manager.ReacquireSession(1234, 0);
    EXPECT_EQ(session2, (void*)0xFFFF0003);

    manager.CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, CloseAllSessionsWithNullptrSkipTest)
{
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)nullptr));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(80002UL)).then(returnValue(80003UL));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    DumpSessionManager& manager = DumpSessionManager::GetInstance();
    manager.CloseAllSessions();

    IDE_SESSION session1 = manager.GetSession(1111, 0);
    EXPECT_EQ(session1, nullptr);
    IDE_SESSION session2 = manager.GetSession(2222, 0);
    EXPECT_EQ(session2, nullptr);

    manager.CloseAllSessions();
    EXPECT_EQ(manager.sessionsMap_.size(), 0U);
}

// ============================================================================
// GAP-1: ReacquireSession succeeds but 2nd IdeDumpData also fails
// ============================================================================

TEST_F(AicpuDumpTaskTest, DumpReacquireSuccessButSecondDumpFailTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestSecondFail";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    const std::string path = "/tmp/dump";
    std::vector<char> data(100, 0);
    IDE_SESSION mockSession = (void*)0xDDDD0004;
    MOCKER_CPP(&IdeDumpData)
        .stubs()
        .will(returnValue(IDE_DAEMON_HDC_CHANNEL_ERROR))
        .then(returnValue(IDE_DAEMON_UNKNOW_ERROR));
    MOCKER_CPP(&IdeDumpEnd).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xDDDD0005));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(33333UL));
    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = mockSession;
    const auto ret = opDumpTask->Dump(path, data.data(), data.size(), session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_ERROR_DUMP_FAILED);
    EXPECT_NE(session, nullptr);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

// ============================================================================
// GAP-3: DoDumpTensor full success path with DumpSessionManager
// ============================================================================

TEST_F(AicpuDumpTaskTest, DoDumpTensorSuccessWithSessionManagerTest)
{
    std::shared_ptr<OpDumpTask> opDumpTask = std::make_shared<OpDumpTask>(1234, 0);
    opDumpTask->opName_ = "TestOp";
    opDumpTask->hostPid_ = 1234;
    opDumpTask->deviceId_ = 0;
    opDumpTask->buffSize_ = 1024;
    opDumpTask->buff_ = std::make_unique<char[]>(1024);
    opDumpTask->offset_ = 1024;

    const std::string dumpFilePath = "/tmp/dump";
    MOCKER_CPP(&IdeDumpStart).stubs().will(returnValue((void*)0xEEEE1111));
    MOCKER_CPP(&IdeDumpData).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(AicpuSchedule::GetTid).stubs().will(returnValue(70001UL));

    DumpSessionManager::GetInstance().CloseAllSessions();

    IDE_SESSION session = (void*)0xEEEE1111;
    const auto ret = opDumpTask->Dump(dumpFilePath, opDumpTask->buff_.get(), opDumpTask->offset_, session, false);
    EXPECT_EQ(ret, AICPU_SCHEDULE_OK);

    DumpSessionManager::GetInstance().CloseAllSessions();
}

TEST_F(AicpuDumpTaskTest, IsCustDumpTaskUTFound)
{
    // cust dump task 已登记：覆盖 "Dump task [...] flag is" 日志分支（flag 为 true 与 false 两种取值）
    OpDumpTaskManager& taskManager = OpDumpTaskManager::GetInstance();
    taskManager.custDumpTaskMap_.clear();

    EXPECT_EQ(taskManager.SetCustDumpTaskFlag(123U, 456U, true), AICPU_SCHEDULE_OK);
    EXPECT_EQ(taskManager.SetCustDumpTaskFlag(321U, 654U, false), AICPU_SCHEDULE_OK);

    EXPECT_TRUE(taskManager.IsCustDumpTask(123U, 456U));
    EXPECT_FALSE(taskManager.IsCustDumpTask(321U, 654U));

    taskManager.custDumpTaskMap_.clear();
}
