/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <unistd.h>
#include <vector>

#include <gtest/gtest.h>

#include "aicpu_sched/aicpu_dump_transport/dump_transport_info.h"
#include "datadump/data_dump_file_encoder.hpp"
#include "datadump/data_dump_file_format.hpp"
#include "datadump/data_dump_manager.hpp"
#include "datadump/data_dump_parser.hpp"
#include "datadump/data_dump_step.hpp"
#include "datadump/data_dump_writer.hpp"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"

#define private public
#include "runtime_thread_aicpu_service.hpp"
#undef private

namespace {

using cce::runtime_thread_aicpu::RuntimeThreadAicpuService;
using cce::runtime_thread_aicpu::datadump::AddressType;
using cce::runtime_thread_aicpu::datadump::ConstOpDumpInfoPtr;
using cce::runtime_thread_aicpu::datadump::DataDumpFileDescriptors;
using cce::runtime_thread_aicpu::datadump::DataDumpManager;
using cce::runtime_thread_aicpu::datadump::DataDumpParser;
using cce::runtime_thread_aicpu::datadump::DataDumpTaskType;
using cce::runtime_thread_aicpu::datadump::DataDumpWriter;
using cce::runtime_thread_aicpu::datadump::DumpDataType;
using cce::runtime_thread_aicpu::datadump::DumpInfoAction;
using cce::runtime_thread_aicpu::datadump::DumpMode;
using cce::runtime_thread_aicpu::datadump::DumpOutputType;
using cce::runtime_thread_aicpu::datadump::DumpStepFilter;
using cce::runtime_thread_aicpu::datadump::EncodeDataDumpFileDescriptors;
using cce::runtime_thread_aicpu::datadump::InputDumpInfo;
using cce::runtime_thread_aicpu::datadump::IsDumpStepSelected;
using cce::runtime_thread_aicpu::datadump::MemoryRegion;
using cce::runtime_thread_aicpu::datadump::ModelDumpConfig;
using cce::runtime_thread_aicpu::datadump::ModelDumpInfo;
using cce::runtime_thread_aicpu::datadump::ModelDumpInfoPtr;
using cce::runtime_thread_aicpu::datadump::OpDumpInfo;
using cce::runtime_thread_aicpu::datadump::OpDumpInfoPtr;
using cce::runtime_thread_aicpu::datadump::OutputDumpInfo;
using cce::runtime_thread_aicpu::datadump::ParsedDumpCommand;
using cce::runtime_thread_aicpu::datadump::ParseDumpStep;
using cce::runtime_thread_aicpu::datadump::TaskKey;
namespace file_format = cce::runtime_thread_aicpu::datadump::file_format;
using aicpu::dump::DumpTransAddressType;
using aicpu::dump::DumpTransBufferInfo;
using aicpu::dump::DumpTransBufferType;
using aicpu::dump::DumpTransDumpData;
using aicpu::dump::DumpTransInputInfo;
using aicpu::dump::DumpTransModelInfo;
using aicpu::dump::DumpTransOutputInfo;
using aicpu::dump::DumpTransportInfo;
using aicpu::dump::DumpTransStatus;
using aicpu::dump::DumpTransTaskInfo;
using aicpu::dump::DumpTransTaskType;
using aicpu::dump::DumpTransWorkspaceInfo;
using aicpu::dump::DumpTransWorkspaceType;

struct DataDumpCallbackReport {
    volatile uint16_t phase : 1;
    volatile uint16_t sop : 1;
    volatile uint16_t mop : 1;
    volatile uint16_t eop : 1;
    volatile uint16_t cqId : 12;
    volatile uint16_t streamId;
    volatile uint16_t taskId;
    volatile uint16_t sqId;
    volatile uint16_t sqHead;
    volatile uint16_t sequenceId;
    volatile uint8_t isBlock;
    volatile uint8_t reserved;
    volatile uint16_t eventId;
    volatile uint64_t funcPtr;
    volatile uint64_t fnData;
};

static_assert(sizeof(DataDumpCallbackReport) == 32U, "test callback report layout must match driver ABI");

template <typename T>
void AppendStruct(std::vector<uint8_t>& buffer, const T& value)
{
    const auto* const begin = reinterpret_cast<const uint8_t*>(&value);
    buffer.insert(buffer.end(), begin, begin + sizeof(T));
}

void AppendBytes(std::vector<uint8_t>& buffer, const void* const data, const size_t size)
{
    const auto* const begin = static_cast<const uint8_t*>(data);
    buffer.insert(buffer.end(), begin, begin + size);
}

void AppendTlv(std::vector<uint8_t>& buffer, const uint32_t type, const std::vector<uint8_t>& value)
{
    const file_format::TlvHeader header = {type, static_cast<uint32_t>(value.size())};
    AppendStruct(buffer, header);
    buffer.insert(buffer.end(), value.begin(), value.end());
}

std::vector<uint8_t> MakeEmptyDescriptor(const file_format::DescriptorType type)
{
    std::vector<uint8_t> list;
    AppendStruct(list, file_format::ListPrefix{0U});
    std::vector<uint8_t> descriptor;
    AppendTlv(descriptor, static_cast<uint32_t>(type), list);
    return descriptor;
}

void AppendStringTlv(std::vector<uint8_t>& buffer, const uint32_t type, const std::string& value)
{
    std::vector<uint8_t> bytes(value.begin(), value.end());
    AppendTlv(buffer, type, bytes);
}

void RemoveTree(const std::string& path)
{
    struct stat status = {};
    if (lstat(path.c_str(), &status) != 0) {
        return;
    }
    if (!S_ISDIR(status.st_mode)) {
        (void)unlink(path.c_str());
        return;
    }
    DIR* const directory = opendir(path.c_str());
    if (directory != nullptr) {
        struct dirent* entry = nullptr;
        while ((entry = readdir(directory)) != nullptr) {
            const std::string name(entry->d_name);
            if ((name == ".") || (name == "..")) {
                continue;
            }
            RemoveTree(path + "/" + name);
        }
        (void)closedir(directory);
    }
    (void)rmdir(path.c_str());
}

void CollectRegularFiles(const std::string& path, std::vector<std::string>& files)
{
    DIR* const directory = opendir(path.c_str());
    if (directory == nullptr) {
        return;
    }
    struct dirent* entry = nullptr;
    while ((entry = readdir(directory)) != nullptr) {
        const std::string name(entry->d_name);
        if ((name == ".") || (name == "..")) {
            continue;
        }
        const std::string child = path + "/" + name;
        struct stat status = {};
        if ((lstat(child.c_str(), &status) == 0) && S_ISDIR(status.st_mode)) {
            CollectRegularFiles(child, files);
        } else if (S_ISREG(status.st_mode)) {
            files.emplace_back(child);
        }
    }
    (void)closedir(directory);
}

std::vector<std::string> GetRegularFiles(const std::string& path)
{
    std::vector<std::string> files;
    CollectRegularFiles(path, files);
    std::sort(files.begin(), files.end());
    return files;
}

std::vector<uint8_t> ReadBinaryFile(const std::string& path)
{
    std::ifstream file(path.c_str(), std::ios::in | std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::string ReadTextFile(const std::string& path)
{
    std::ifstream file(path.c_str());
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

std::vector<std::string> Split(const std::string& value, const char separator)
{
    std::vector<std::string> parts;
    std::istringstream input(value);
    std::string part;
    while (std::getline(input, part, separator)) {
        parts.emplace_back(part);
    }
    return parts;
}

class TempDirectory final {
public:
    TempDirectory()
    {
        char pathTemplate[] = "/tmp/runtime_thread_aicpu_datadump_XXXXXX";
        char* const path = mkdtemp(pathTemplate);
        if (path != nullptr) {
            path_ = path;
        }
    }

    ~TempDirectory() { RemoveTree(path_); }

    const std::string& Path() const { return path_; }

private:
    std::string path_;
};

// Keep every mutable end-to-end input here so follow-up coverage can extend the TLV without searching through the test.
struct DataDumpEndToEndInput {
    DataDumpEndToEndInput(const std::string& path, const DumpOutputType outputType)
        : dumpPath(path), dumpOutputType(outputType)
    {}

    uint32_t deviceId = 3U;
    uint32_t tsId = 2U;
    uint32_t modelId = 42U;
    uint32_t streamId = 17U;
    uint32_t taskId = 31U;
    uint32_t logicStreamId = 19U;
    uint32_t blockDim = 8U;
    uint64_t stepId = 7U;
    std::string dumpPath;
    std::string modelName = "end_to_end_model";
    std::string opName = "MatMul_0";
    std::string opType = "MatMul";
    DumpMode dumpMode = DumpMode::ALL;
    DumpOutputType dumpOutputType;

    std::array<float, 3U> inputData = {{1.0F, -2.0F, 3.0F}};
    int32_t inputDataType = static_cast<int32_t>(DumpDataType::DT_FLOAT);
    int32_t inputFormat = 0;
    std::vector<int64_t> inputShape = {3};

    std::array<int32_t, 2U> outputData = {{4, -6}};
    int32_t outputDataType = static_cast<int32_t>(DumpDataType::DT_INT32);
    int32_t outputFormat = 2;
    std::vector<int64_t> outputShape = {2};
    int32_t outputOriginalIndex = 0;
    int32_t outputOriginalDataType = static_cast<int32_t>(file_format::DataType::DT_INT32);
    std::string outputOriginalName = "origin_output";
};

OpDumpInfo MakeWriterOp(const std::string& dumpPath, const DumpMode dumpMode, const DumpOutputType dumpOutputType)
{
    std::shared_ptr<ModelDumpConfig> config = std::make_shared<ModelDumpConfig>();
    config->modelId = 42U;
    config->hasModelId = true;
    config->modelName = "model_name";
    config->hasModelName = true;
    config->dumpPath = dumpPath;
    config->dumpMode = dumpMode;
    config->dumpOutputType = dumpOutputType;

    OpDumpInfo op;
    op.taskKey = {3U, 9U};
    op.config = config;
    op.opName = "MatMul_0";
    op.opType = "MatMul";
    return op;
}

template <typename Tensor, typename Value>
Tensor MakeTensor(
    Value* const data, const size_t count, const int32_t dataType, const int32_t format,
    const std::vector<int64_t>& shape)
{
    Tensor tensor;
    tensor.dataType = dataType;
    tensor.format = format;
    tensor.memory.addressType = AddressType::RAW_ADDR;
    tensor.memory.address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data));
    tensor.memory.size = sizeof(Value) * count;
    tensor.shape = shape;
    return tensor;
}

std::vector<uint8_t> MakeShapeValue(const std::vector<int64_t>& dimensions)
{
    std::vector<uint8_t> value;
    for (const int64_t dimension : dimensions) {
        AppendStruct(value, dimension);
    }
    return value;
}

std::vector<uint8_t> MakeEndToEndInputList(const DataDumpEndToEndInput& input)
{
    std::vector<uint8_t> nested;
    AppendTlv(nested, static_cast<uint32_t>(file_format::TensorFieldType::SHAPE), MakeShapeValue(input.inputShape));
    AppendTlv(
        nested, static_cast<uint32_t>(file_format::TensorFieldType::ORIGINAL_SHAPE), MakeShapeValue(input.inputShape));

    std::vector<uint8_t> value;
    AppendStruct(value, file_format::ListPrefix{1U});
    const file_format::InputDescPrefix descriptor = {
        static_cast<int32_t>(file_format::DataType::DT_FLOAT),
        input.inputFormat,
        static_cast<int32_t>(AddressType::RAW_ADDR),
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.inputData.data())),
        0U,
        sizeof(input.inputData),
        static_cast<uint32_t>(nested.size()),
    };
    AppendStruct(value, descriptor);
    value.insert(value.end(), nested.begin(), nested.end());
    return value;
}

std::vector<uint8_t> MakeEndToEndOutputList(const DataDumpEndToEndInput& input)
{
    std::vector<uint8_t> nested;
    AppendTlv(nested, static_cast<uint32_t>(file_format::TensorFieldType::SHAPE), MakeShapeValue(input.outputShape));
    AppendTlv(
        nested, static_cast<uint32_t>(file_format::TensorFieldType::ORIGINAL_SHAPE), MakeShapeValue(input.outputShape));
    AppendStringTlv(
        nested, static_cast<uint32_t>(file_format::TensorFieldType::ORIGINAL_NAME), input.outputOriginalName);

    std::vector<uint8_t> value;
    AppendStruct(value, file_format::ListPrefix{1U});
    const file_format::OutputDescPrefix descriptor = {
        static_cast<int32_t>(file_format::DataType::DT_INT32),
        input.outputFormat,
        static_cast<int32_t>(AddressType::RAW_ADDR),
        input.outputOriginalIndex,
        input.outputOriginalDataType,
        input.outputFormat,
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.outputData.data())),
        0U,
        sizeof(input.outputData),
        static_cast<uint32_t>(nested.size()),
    };
    AppendStruct(value, descriptor);
    value.insert(value.end(), nested.begin(), nested.end());
    return value;
}

std::vector<uint8_t> MakeEndToEndLoadInfo(const DataDumpEndToEndInput& input)
{
    DumpTransModelInfo model;
    model.SetFlag(1U);
    model.SetModelId(input.modelId);
    model.SetModelName(input.modelName);
    model.SetDumpPath(input.dumpPath);
    model.SetStepIdAddr(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&input.stepId)));
    model.SetDumpData(
        input.dumpOutputType == DumpOutputType::TENSOR ? DumpTransDumpData::kTensor : DumpTransDumpData::kStats);

    DumpTransInputInfo transportInput;
    transportInput.SetDataType(input.inputDataType);
    transportInput.SetFormat(input.inputFormat);
    transportInput.SetAddress(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.inputData.data())));
    transportInput.SetSize(sizeof(input.inputData));
    transportInput.SetAddrType(DumpTransAddressType::kRaw);
    transportInput.SetShape({3U});
    transportInput.SetOriginShape({3U});

    DumpTransOutputInfo transportOutput;
    transportOutput.SetDataType(input.outputDataType);
    transportOutput.SetFormat(input.outputFormat);
    transportOutput.SetAddress(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.outputData.data())));
    transportOutput.SetSize(sizeof(input.outputData));
    transportOutput.SetAddrType(DumpTransAddressType::kRaw);
    transportOutput.SetShape({2U});
    transportOutput.SetOriginShape({2U});
    transportOutput.SetOriginalName(input.outputOriginalName);
    transportOutput.SetOriginalOutputIndex(input.outputOriginalIndex);
    transportOutput.SetOriginalOutputDataType(input.outputOriginalDataType);
    transportOutput.SetOriginalOutputFormat(input.outputFormat);

    DumpTransTaskInfo task;
    task.SetTaskId(input.taskId);
    task.SetStreamId(input.streamId);
    task.SetOpName(input.opName);
    task.SetOpType(input.opType);
    task.AddInput(std::move(transportInput));
    task.AddOutput(std::move(transportOutput));

    DumpTransportInfo transport;
    transport.SetModel(std::move(model));
    transport.AddTask(std::move(task));
    std::vector<uint8_t> buffer;
    if (transport.Serialize(buffer) != DumpTransStatus::kOk) {
        return {};
    }
    return buffer;
}

std::vector<uint8_t> MakeLoadInfo(
    const DumpTransAddressType addressType = DumpTransAddressType::kRaw,
    const DumpTransTaskType taskType = DumpTransTaskType::kAiCore, const uint32_t streamId = 17U,
    const uint32_t taskId = 31U, const std::string& opName = "MatMul_0", const std::string& opType = "MatMul",
    const bool endGraph = false, const std::string& dumpStep = "0|5-10",
    const std::optional<uint64_t> stepIdAddress = 0x5000U)
{
    DumpTransModelInfo model;
    model.SetFlag(1U);
    model.SetModelId(5U);
    model.SetModelName("test_model");
    model.SetDumpPath("/tmp/datadump");
    if (stepIdAddress.has_value()) {
        model.SetStepIdAddr(*stepIdAddress);
    }
    model.SetIterationsPerLoopAddr(0x6000U);
    model.SetLoopCondAddr(0x7000U);
    model.SetDumpStep(dumpStep);
    model.SetDumpData(DumpTransDumpData::kTensor);

    DumpTransInputInfo input;
    input.SetDataType(1);
    input.SetFormat(2);
    input.SetAddrType(addressType);
    input.SetAddress(0x1000U);
    input.SetOffset(0x20U);
    input.SetSize(0x300U);
    input.SetShape({1U, 3U, 8U, 8U});
    input.SetOriginShape({1U, 3U, 8U, 8U});

    DumpTransOutputInfo output;
    output.SetDataType(3);
    output.SetFormat(4);
    output.SetAddrType(addressType);
    output.SetAddress(0x2000U);
    output.SetOffset(0x40U);
    output.SetSize(0x400U);
    output.SetShape({1U, 16U});
    output.SetOriginShape({1U, 16U});
    output.SetOriginalName("origin_output");
    output.SetOriginalOutputIndex(7);
    output.SetOriginalOutputDataType(8);
    output.SetOriginalOutputFormat(9);

    DumpTransWorkspaceInfo workspace;
    workspace.SetType(DumpTransWorkspaceType::kLog);
    workspace.SetDataAddr(0x3000U);
    workspace.SetSize(0x500U);
    DumpTransBufferInfo opBuffer;
    opBuffer.SetType(DumpTransBufferType::kL1);
    opBuffer.SetAddress(0x4000U);
    opBuffer.SetSize(0x600U);

    DumpTransTaskInfo task;
    task.SetTaskId(taskId);
    task.SetStreamId(streamId);
    task.SetOpName(opName);
    task.SetOpType(opType);
    task.SetEndGraph(endGraph);
    task.SetTaskType(taskType);
    task.AddInput(std::move(input));
    task.AddOutput(std::move(output));
    task.AddWorkspace(std::move(workspace));
    task.AddBuffer(std::move(opBuffer));

    DumpTransportInfo transport;
    transport.SetModel(std::move(model));
    transport.AddTask(std::move(task));
    std::vector<uint8_t> buffer;
    if (transport.Serialize(buffer) != DumpTransStatus::kOk) {
        return {};
    }
    return buffer;
}

std::vector<uint8_t> MakeUnloadInfo(const uint32_t modelId)
{
    DumpTransModelInfo model;
    model.SetFlag(0U);
    model.SetModelId(modelId);
    DumpTransportInfo transport;
    transport.SetModel(std::move(model));
    std::vector<uint8_t> buffer;
    if (transport.Serialize(buffer) != DumpTransStatus::kOk) {
        return {};
    }
    return buffer;
}

void ExpectEndToEndDumpFile(const DataDumpEndToEndInput& input, const std::string& filePath)
{
    if (input.dumpOutputType == DumpOutputType::STATS) {
        std::ostringstream expected;
        expected << "Input/Output,Index,Data Size,Data Type,Format,Shape,Max Value,Min Value,Avg Value,Count,Nan "
                    "Count,Negative Inf Count,Positive Inf Count\n"
                 << "Input,0," << sizeof(input.inputData) << ",DT_FLOAT,NCHW,3,3,-2,0.666667,3,0,0,0\n"
                 << "Output,0," << sizeof(input.outputData) << ",DT_INT32,ND,2,4,-6,-1,2,0,0,0\n";
        EXPECT_EQ(ReadTextFile(filePath), expected.str());
        return;
    }

    std::vector<uint8_t> inputDescriptor;
    AppendTlv(inputDescriptor, static_cast<uint32_t>(file_format::DescriptorType::INPUT), MakeEndToEndInputList(input));
    std::vector<uint8_t> outputDescriptor;
    AppendTlv(
        outputDescriptor, static_cast<uint32_t>(file_format::DescriptorType::OUTPUT), MakeEndToEndOutputList(input));
    const uint64_t dataHeadLength =
        inputDescriptor.size() + outputDescriptor.size() + sizeof(uint32_t) + sizeof(uint32_t);
    std::vector<uint8_t> expected;
    AppendStruct(expected, dataHeadLength);
    AppendStruct(expected, file_format::MAGIC);
    AppendStruct(expected, file_format::VERSION);
    expected.insert(expected.end(), inputDescriptor.begin(), inputDescriptor.end());
    expected.insert(expected.end(), outputDescriptor.begin(), outputDescriptor.end());
    AppendBytes(expected, input.inputData.data(), sizeof(input.inputData));
    AppendBytes(expected, input.outputData.data(), sizeof(input.outputData));
    EXPECT_EQ(ReadBinaryFile(filePath), expected);
}

void RunDataDumpEndToEnd(const DumpOutputType outputType)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());

    DataDumpEndToEndInput input(tempDirectory.Path(), outputType);
    const std::vector<uint8_t> loadBuffer = MakeEndToEndLoadInfo(input);
    ASSERT_LE(loadBuffer.size(), std::numeric_limits<uint32_t>::max());

    RuntimeThreadAicpuRuntimeHooks hooks = {};
    RuntimeThreadAicpuService service(hooks);
    // Worker and driver lifecycle have dedicated tests; this case starts at the AICPU DataDump load boundary.
    service.started_ = true;
    service.deviceId_ = input.deviceId;
    service.tsId_ = input.tsId;

    RuntimeThreadAicpuDumpInfoRequest request = {};
    request.structSize = sizeof(request);
    request.deviceId = input.deviceId;
    request.tsId = input.tsId;
    request.dumpInfo = loadBuffer.data();
    request.length = static_cast<uint32_t>(loadBuffer.size());
    ASSERT_EQ(service.LoadDumpInfo(request), RuntimeThreadAicpuStatus::OK);

    const TaskKey key(static_cast<uint16_t>(input.streamId), static_cast<uint16_t>(input.taskId));
    const ConstOpDumpInfoPtr op = service.dataDumpManager_.SearchOp(key);
    ASSERT_NE(op, nullptr);
    ASSERT_NE(op->config, nullptr);
    EXPECT_EQ(op->config->modelId, input.modelId);
    EXPECT_EQ(op->config->dumpPath, input.dumpPath);
    EXPECT_EQ(op->config->dumpOutputType, outputType);
    EXPECT_EQ(op->opName, input.opName);
    EXPECT_EQ(op->opType, input.opType);
    ASSERT_EQ(op->inputList.size(), 1U);
    ASSERT_EQ(op->outputList.size(), 1U);
    EXPECT_EQ(
        op->inputList[0].memory.address, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.inputData.data())));
    EXPECT_EQ(
        op->outputList[0].memory.address, static_cast<uint64_t>(reinterpret_cast<uintptr_t>(input.outputData.data())));

    DataDumpCallbackReport report = {};
    report.streamId = static_cast<uint16_t>(input.streamId);
    report.taskId = static_cast<uint16_t>(input.taskId);
    ASSERT_EQ(service.ProcessDumpReport(&report), static_cast<uint32_t>(RuntimeThreadAicpuStatus::OK));

    const std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);
    const std::string expectedDirectory = tempDirectory.Path() + "/" + std::to_string(input.modelId) + "/" +
                                          input.modelName + "/" + std::to_string(input.stepId) + "/";
    const std::string expectedFilePrefix = expectedDirectory + input.opType + "." + input.opName + "." +
                                           std::to_string(input.taskId) + "." + std::to_string(input.streamId) + ".";
    EXPECT_EQ(files[0].compare(0U, expectedFilePrefix.size(), expectedFilePrefix), 0);
    if (outputType == DumpOutputType::STATS) {
        ASSERT_GE(files[0].size(), std::strlen(".csv"));
        EXPECT_EQ(files[0].substr(files[0].size() - std::strlen(".csv")), ".csv");
    }
    ExpectEndToEndDumpFile(input, files[0]);

    const std::vector<uint8_t> unloadBuffer = MakeUnloadInfo(input.modelId);
    request.dumpInfo = unloadBuffer.data();
    request.length = static_cast<uint32_t>(unloadBuffer.size());
    ASSERT_EQ(service.LoadDumpInfo(request), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(service.dataDumpManager_.SearchOp(key), nullptr);
}

TEST(DataDumpEndToEndTest, LoadsSearchesAndWritesStatsFileFromDumpWire) { RunDataDumpEndToEnd(DumpOutputType::STATS); }

TEST(DataDumpEndToEndTest, LoadsSearchesAndWritesTensorFileFromDumpWire)
{
    RunDataDumpEndToEnd(DumpOutputType::TENSOR);
}

TEST(DataDumpParserTest, ParsesCompleteGeDumpWireAndOwnsAllData)
{
    std::vector<uint8_t> buffer = MakeLoadInfo();
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;

    ASSERT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::OK) << detail;
    ASSERT_EQ(command.action, DumpInfoAction::LOAD);
    ASSERT_NE(command.model, nullptr);
    ASSERT_NE(command.model->config, nullptr);
    EXPECT_EQ(command.model->config->modelId, 5U);
    EXPECT_EQ(command.model->config->modelName, "test_model");
    EXPECT_EQ(command.model->config->dumpPath, "/tmp/datadump");
    EXPECT_EQ(command.model->config->stepIdAddress, 0x5000U);
    EXPECT_EQ(command.model->config->iterationsPerLoopAddress, 0x6000U);
    EXPECT_EQ(command.model->config->loopCondAddress, 0x7000U);
    EXPECT_TRUE(command.model->config->hasStepIdAddress);
    EXPECT_TRUE(command.model->config->hasIterationsPerLoopAddress);
    EXPECT_TRUE(command.model->config->hasLoopCondAddress);
    EXPECT_EQ(command.model->config->dumpStep.singleSteps.count(0U), 1U);
    ASSERT_EQ(command.model->config->dumpStep.intervals.size(), 1U);
    EXPECT_EQ(command.model->config->dumpStep.intervals[0].start, 5U);
    EXPECT_EQ(command.model->config->dumpStep.intervals[0].end, 10U);
    EXPECT_EQ(command.model->config->dumpMode, DumpMode::ALL);
    EXPECT_EQ(command.model->config->dumpOutputType, DumpOutputType::TENSOR);

    const TaskKey key = {17U, 31U};
    ASSERT_EQ(command.model->ops.size(), 1U);
    const OpDumpInfoPtr op = command.model->ops.at(key);
    EXPECT_EQ(op->config, command.model->config);
    EXPECT_EQ(op->taskType, DataDumpTaskType::AICORE);
    EXPECT_EQ(op->opName, "MatMul_0");
    EXPECT_EQ(op->opType, "MatMul");
    ASSERT_EQ(op->inputList.size(), 1U);
    EXPECT_EQ(op->inputList[0].memory.address, 0x1000U);
    EXPECT_EQ(op->inputList[0].memory.offset, 0x20U);
    EXPECT_EQ(op->inputList[0].shape, (std::vector<int64_t>{1, 3, 8, 8}));
    ASSERT_EQ(op->outputList.size(), 1U);
    EXPECT_EQ(op->outputList[0].originalName, "origin_output");
    EXPECT_EQ(op->outputList[0].originalIndex, 7);
    EXPECT_EQ(op->outputList[0].originalDataType, 8);
    EXPECT_EQ(op->outputList[0].originalFormat, 9);
    ASSERT_EQ(op->workspaces.size(), 1U);
    EXPECT_EQ(op->workspaces[0].dataAddress, 0x3000U);
    ASSERT_EQ(op->buffers.size(), 1U);
    EXPECT_EQ(op->buffers[0].address, 0x4000U);
    std::fill(buffer.begin(), buffer.end(), 0U);
    EXPECT_EQ(op->opName, "MatMul_0");
    EXPECT_EQ(command.model->config->dumpPath, "/tmp/datadump");
}

TEST(DataDumpParserTest, ParsesMinimalUnloadCommand)
{
    const std::vector<uint8_t> buffer = MakeUnloadInfo(23U);
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    ASSERT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::OK) << detail;
    EXPECT_EQ(command.action, DumpInfoAction::UNLOAD);
    EXPECT_EQ(command.modelId, 23U);
    EXPECT_EQ(command.model, nullptr);
}

TEST(DataDumpParserTest, ParsesCanonicalVarintFramedUnloadFromWireBytes)
{
    // DumpWire v1 header + MODEL record. Both record lengths are canonical one-byte LEB128 values.
    const std::array<uint8_t, 23U> buffer = {
        0x01U, 0x54U, 0x4CU, 0x56U, 0x01U, 0x00U, 0x10U, 0x00U, 0x17U, 0x00U, 0x00U, 0x00U,
        0x01U, 0x00U, 0x00U, 0x00U, 0x01U, 0x00U, 0x04U, 0x03U, 0x01U, 0x01U, 0x17U,
    };
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;

    ASSERT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::OK) << detail;
    EXPECT_EQ(command.action, DumpInfoAction::UNLOAD);
    EXPECT_EQ(command.modelId, 23U);
    EXPECT_EQ(command.model, nullptr);
}

TEST(DataDumpParserTest, RejectsNonCanonicalVarintRecordLength)
{
    // MODEL length 4 encoded as 0x84 0x00 is numerically valid but not canonical LEB128.
    const std::array<uint8_t, 24U> buffer = {
        0x01U, 0x54U, 0x4CU, 0x56U, 0x01U, 0x00U, 0x10U, 0x00U, 0x18U, 0x00U, 0x00U, 0x00U,
        0x01U, 0x00U, 0x00U, 0x00U, 0x01U, 0x00U, 0x84U, 0x00U, 0x03U, 0x01U, 0x01U, 0x17U,
    };
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;

    EXPECT_EQ(
        parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
    EXPECT_FALSE(detail.empty());
}

TEST(DataDumpParserTest, RejectsMalformedFramingAndTaskKeyOverflow)
{
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    std::vector<uint8_t> buffer = MakeLoadInfo();
    buffer.pop_back();
    EXPECT_EQ(
        parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
    EXPECT_FALSE(detail.empty());

    buffer = MakeLoadInfo();
    buffer[0] = 0U;
    EXPECT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::NOT_SUPPORTED);

    buffer = MakeLoadInfo(DumpTransAddressType::kRaw, DumpTransTaskType::kAiCore, 0x10000U, 31U);
    EXPECT_EQ(
        parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
}

TEST(DataDumpParserTest, RejectsInvalidDumpStep)
{
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    std::vector<uint8_t> buffer = MakeLoadInfo(
        DumpTransAddressType::kRaw, DumpTransTaskType::kAiCore, 17U, 31U, "MatMul_0", "MatMul", false, "1||2");
    EXPECT_EQ(
        parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
}

TEST(DataDumpParserTest, RequiresStepIdAddressOnlyForNonemptyDumpStep)
{
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    const auto parse = [&](const std::string& dumpStep, const std::optional<uint64_t> stepIdAddress) {
        const auto buffer = MakeLoadInfo(
            DumpTransAddressType::kRaw, DumpTransTaskType::kAiCore, 17U, 31U, "MatMul_0", "MatMul", false, dumpStep,
            stepIdAddress);
        return parser.Parse(buffer.data(), buffer.size(), command, detail);
    };

    EXPECT_EQ(parse("0", std::nullopt), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
    EXPECT_EQ(detail, "DumpWire dump_step requires a nonzero step_id_addr");
    EXPECT_EQ(parse("5-10", 0U), RuntimeThreadAicpuStatus::DATADUMP_PARSE_FAILED);
    EXPECT_EQ(detail, "DumpWire dump_step requires a nonzero step_id_addr");

    ASSERT_EQ(parse("", std::nullopt), RuntimeThreadAicpuStatus::OK);
    ASSERT_NE(command.model, nullptr);
    EXPECT_FALSE(command.model->config->hasStepIdAddress);
    EXPECT_TRUE(command.model->config->dumpStep.Empty());
}

TEST(DataDumpStepTest, SelectsReversedIntervalBoundariesAndMaxSingleStep)
{
    DumpStepFilter filter;
    const uint64_t maxStep = std::numeric_limits<uint64_t>::max();
    ASSERT_TRUE(ParseDumpStep(" 9 - 5 | " + std::to_string(maxStep), filter));

    EXPECT_FALSE(IsDumpStepSelected(filter, 4U));
    EXPECT_TRUE(IsDumpStepSelected(filter, 5U));
    EXPECT_TRUE(IsDumpStepSelected(filter, 9U));
    EXPECT_FALSE(IsDumpStepSelected(filter, 10U));
    EXPECT_TRUE(IsDumpStepSelected(filter, maxStep));
}

TEST(DataDumpStepTest, ClearsPartiallyParsedFilterWhenStepOverflows)
{
    DumpStepFilter filter;
    const std::string overflowStep = std::to_string(std::numeric_limits<uint64_t>::max()) + "0";
    EXPECT_FALSE(ParseDumpStep("0|5-9|10-" + overflowStep, filter));
    EXPECT_TRUE(filter.Empty());
}

TEST(DataDumpParserTest, ReportsUnsupportedOperatorForms)
{
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    std::vector<uint8_t> buffer = MakeLoadInfo(DumpTransAddressType::kNanoIo);
    EXPECT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::NOT_SUPPORTED);

    buffer = MakeLoadInfo(DumpTransAddressType::kRaw, DumpTransTaskType::kAiCpu);
    EXPECT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::NOT_SUPPORTED);

    buffer = MakeLoadInfo(DumpTransAddressType::kRaw, DumpTransTaskType::kAiCore, 17U, 31U, "MatMul_0", "MatMul", true);
    EXPECT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::NOT_SUPPORTED);

    buffer = MakeLoadInfo(
        DumpTransAddressType::kTraditional, DumpTransTaskType::kAiCore, 17U, 31U, "Node_OpDebug", "Opdebug");
    EXPECT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::NOT_SUPPORTED);
}

TEST(DataDumpParserTest, AcceptsTraditionalAddresses)
{
    const std::vector<uint8_t> buffer = MakeLoadInfo(DumpTransAddressType::kTraditional);
    DataDumpParser parser;
    ParsedDumpCommand command;
    std::string detail;
    ASSERT_EQ(parser.Parse(buffer.data(), buffer.size(), command, detail), RuntimeThreadAicpuStatus::OK) << detail;
    const OpDumpInfoPtr op = command.model->ops.at(TaskKey{17U, 31U});
    ASSERT_EQ(op->inputList.size(), 1U);
    ASSERT_EQ(op->outputList.size(), 1U);
    EXPECT_EQ(op->inputList[0].memory.addressType, AddressType::TRADITIONAL_ADDR);
    EXPECT_EQ(op->outputList[0].memory.addressType, AddressType::TRADITIONAL_ADDR);
}

ModelDumpInfoPtr MakeModel(const uint32_t modelId, const TaskKey key, const std::string& opName)
{
    std::shared_ptr<ModelDumpConfig> config = std::make_shared<ModelDumpConfig>();
    config->modelId = modelId;
    ModelDumpInfoPtr model = std::make_shared<ModelDumpInfo>();
    model->config = config;
    OpDumpInfoPtr op = std::make_shared<OpDumpInfo>();
    op->taskKey = key;
    op->opName = opName;
    op->config = config;
    model->ops[key] = op;
    return model;
}

TEST(DataDumpManagerTest, LaterTaskBindingWinsAndOldUnloadPreservesIt)
{
    DataDumpManager manager;
    const TaskKey key = {2U, 3U};
    const ModelDumpInfoPtr first = MakeModel(1U, key, "first");
    const ModelDumpInfoPtr second = MakeModel(2U, key, "second");
    ASSERT_EQ(manager.Load(first), RuntimeThreadAicpuStatus::OK);
    ASSERT_EQ(manager.Load(second), RuntimeThreadAicpuStatus::OK);
    ASSERT_NE(manager.SearchOp(key), nullptr);
    EXPECT_EQ(manager.SearchOp(key)->opName, "second");

    EXPECT_EQ(manager.Unload(1U), RuntimeThreadAicpuStatus::OK);
    ASSERT_NE(manager.SearchOp(key), nullptr);
    EXPECT_EQ(manager.SearchOp(key)->opName, "second");
    EXPECT_EQ(manager.Unload(2U), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(manager.SearchOp(key), nullptr);
    EXPECT_EQ(manager.Unload(99U), RuntimeThreadAicpuStatus::OK);
}

TEST(DataDumpManagerTest, ReloadRemovesOnlyThePreviousModelTasks)
{
    DataDumpManager manager;
    const TaskKey oldKey = {1U, 1U};
    const TaskKey newKey = {1U, 2U};
    ASSERT_EQ(manager.Load(MakeModel(7U, oldKey, "old")), RuntimeThreadAicpuStatus::OK);
    ASSERT_EQ(manager.Load(MakeModel(7U, newKey, "new")), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(manager.SearchOp(oldKey), nullptr);
    ASSERT_NE(manager.SearchOp(newKey), nullptr);
    EXPECT_EQ(manager.SearchOp(newKey)->opName, "new");
}

TEST(DataDumpWriterTest, RejectsIncompleteMetadata)
{
    DataDumpWriter writer;
    OpDumpInfo op;
    op.taskKey = {1U, 2U};
    op.opName = "MatMul";
    EXPECT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::INVALID_PARAM);
}

TEST(DataDumpWriterTest, WritesFloatHalfAndInt8Statistics)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    float floatData[] = {
        1.0F, -2.0F, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()};
    uint16_t halfData[] = {0x3C00U, 0xC000U, 0x7C00U, 0xFC00U, 0x7E00U};
    int8_t int8Data[] = {-3, 5};
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::ALL, DumpOutputType::STATS);
    op.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(floatData, 5U, static_cast<int32_t>(DumpDataType::DT_FLOAT), 0, {5}));
    op.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(halfData, 5U, static_cast<int32_t>(DumpDataType::DT_FLOAT16), 1, {}));
    op.outputList.emplace_back(
        MakeTensor<OutputDumpInfo>(int8Data, 2U, static_cast<int32_t>(DumpDataType::DT_INT8), 2, {2}));

    DataDumpWriter writer;
    ASSERT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    const std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);
    const std::string contents = ReadTextFile(files[0]);
    const std::string expected =
        "Input/Output,Index,Data Size,Data Type,Format,Shape,Max Value,Min Value,Avg Value,Count,Nan Count,"
        "Negative Inf Count,Positive Inf Count\n"
        "Input,0,20,DT_FLOAT,NCHW,5,inf,-inf,nan,5,1,1,1\n"
        "Input,1,10,DT_FLOAT16,NHWC,,inf,-inf,nan,5,1,1,1\n"
        "Output,0,2,DT_INT8,ND,2,5,-3,1,2,0,0,0\n";
    EXPECT_EQ(contents, expected);
}

TEST(DataDumpWriterTest, RejectsDataTypeMissingFromNanoFormat)
{
    uint8_t data = 0U;

    TempDirectory inputDirectory;
    ASSERT_FALSE(inputDirectory.Path().empty());
    OpDumpInfo inputOp = MakeWriterOp(inputDirectory.Path(), DumpMode::INPUT, DumpOutputType::TENSOR);
    inputOp.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(&data, 1U, static_cast<int32_t>(DumpDataType::DT_COMPLEX32), 0, {1}));
    DataDumpWriter writer;
    EXPECT_EQ(writer.DumpOp(inputOp), RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    EXPECT_TRUE(GetRegularFiles(inputDirectory.Path()).empty());

    TempDirectory outputDirectory;
    ASSERT_FALSE(outputDirectory.Path().empty());
    OpDumpInfo outputOp = MakeWriterOp(outputDirectory.Path(), DumpMode::OUTPUT, DumpOutputType::TENSOR);
    outputOp.outputList.emplace_back(
        MakeTensor<OutputDumpInfo>(&data, 1U, static_cast<int32_t>(DumpDataType::DT_UINT8), 0, {1}));
    outputOp.outputList.back().originalDataType = static_cast<int32_t>(file_format::DataType::DT_MAX);
    EXPECT_EQ(writer.DumpOp(outputOp), RuntimeThreadAicpuStatus::NOT_SUPPORTED);
    EXPECT_TRUE(GetRegularFiles(outputDirectory.Path()).empty());
}

TEST(DataDumpWriterTest, ConvertsIrDataTypeToNanoAndBuildsStepPath)
{
    const char* const expectedDataTypes[] = {
        "-",
        "DT_FLOAT",
        "DT_FLOAT16",
        "DT_INT8",
        "DT_UINT8",
        "DT_INT16",
        "DT_UINT16",
        "DT_INT32",
        "DT_INT64",
        "DT_UINT32",
        "DT_UINT64",
        "DT_BOOL",
        "DT_DOUBLE",
        "DT_STRING",
        "DT_DUAL_SUB_INT8",
        "DT_DUAL_SUB_UINT8",
        "DT_COMPLEX64",
        "DT_COMPLEX128",
        "DT_QINT8",
        "DT_QINT16",
        "DT_QINT32",
        "DT_QUINT8",
        "DT_QUINT16",
        "DT_RESOURCE",
        "DT_STRING_REF",
    };
    const char* const expectedFormats[] = {
        "NCHW",
        "NHWC",
        "ND",
        "NC1HWC0",
        "FRACTAL_Z",
        "NC1C0HWPAD",
        "NHWC1C0",
        "FSR_NCHW",
        "FRACTAL_DECONV",
        "C1HWNC0",
        "FRACTAL_DECONV_TRANSPOSE",
        "FRACTAL_DECONV_SP_STRIDE_TRANS",
        "NC1HWC0_C04",
        "FRACTAL_Z_C04",
        "CHWN",
        "FRACTAL_DECONV_SP_STRIDE8_TRANS",
        "HWCN",
        "NC1KHKWHWC0",
        "BN_WEIGHT",
        "FILTER_HWCK",
        "HASHTABLE_LOOKUP_LOOKUPS",
        "HASHTABLE_LOOKUP_KEYS",
        "HASHTABLE_LOOKUP_VALUE",
        "HASHTABLE_LOOKUP_OUTPUT",
        "HASHTABLE_LOOKUP_HITS",
        "C1HWNCoC0",
        "MD",
        "NDHWC",
        "FRACTAL_ZZ",
        "FRACTAL_NZ",
        "NCDHW",
        "DHWCN",
        "NDC1HWC0",
        "FRACTAL_Z_3D",
        "CN",
        "NC",
        "DHWNC",
        "FRACTAL_Z_3D_TRANSPOSE",
        "FRACTAL_ZN_LSTM",
        "FRACTAL_Z_G",
        "RESERVED",
    };
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    uint64_t stepId = 7U;
    uint8_t zeroData[8] = {};
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    std::shared_ptr<ModelDumpConfig> config = std::const_pointer_cast<ModelDumpConfig>(op.config);
    config->stepIdAddress = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&stepId));
    config->hasStepIdAddress = true;
    op.opType = "Type A.B/C\\D";
    op.opName = "scope/" + std::string(250U, 'x');
    for (size_t index = 0U; index < 41U; ++index) {
        const int32_t dataType = (index < 25U) ? static_cast<int32_t>(index) : 25;
        op.inputList.emplace_back(
            MakeTensor<InputDumpInfo>(zeroData, sizeof(zeroData), dataType, static_cast<int32_t>(index), {}));
    }

    DataDumpWriter writer;
    ASSERT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    const std::string expectedDirectory = tempDirectory.Path() + "/42/model_name/7";
    const std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);
    EXPECT_EQ(files[0].compare(0U, expectedDirectory.size(), expectedDirectory), 0);
    const size_t separator = files[0].find_last_of('/');
    ASSERT_NE(separator, std::string::npos);
    const std::string fileName = files[0].substr(separator + 1U);
    ASSERT_GE(fileName.size(), std::strlen(".csv"));
    EXPECT_EQ(fileName.substr(fileName.size() - std::strlen(".csv")), ".csv");
    EXPECT_LT(fileName.size() - std::strlen(".csv"), 220U);
    EXPECT_EQ(fileName.compare(0U, std::strlen("Type_A_B_C_D."), "Type_A_B_C_D."), 0);
    EXPECT_EQ(fileName.find(' '), std::string::npos);
    EXPECT_EQ(fileName.find('\\'), std::string::npos);

    const std::vector<std::string> lines = Split(ReadTextFile(files[0]), '\n');
    ASSERT_EQ(lines.size(), 42U);
    for (size_t index = 0U; index < 41U; ++index) {
        const std::vector<std::string> columns = Split(lines[index + 1U], ',');
        ASSERT_GE(columns.size(), 5U);
        const std::string expectedDataType = (index < 25U) ? expectedDataTypes[index] : "-";
        EXPECT_EQ(columns[3], expectedDataType) << "index=" << index;
        EXPECT_EQ(columns[4], expectedFormats[index]) << "index=" << index;
    }
}

TEST(DataDumpWriterTest, FiltersByMainlineDumpNumberSemantics)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    uint8_t data = 7U;
    uint64_t stepId = 2U;
    uint64_t iterationsPerLoop = 3U;
    uint64_t loopCond = 1U;
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    std::shared_ptr<ModelDumpConfig> config = std::const_pointer_cast<ModelDumpConfig>(op.config);
    config->stepIdAddress = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&stepId));
    config->hasStepIdAddress = true;
    config->iterationsPerLoopAddress = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&iterationsPerLoop));
    config->hasIterationsPerLoopAddress = true;
    config->loopCondAddress = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&loopCond));
    config->hasLoopCondAddress = true;
    config->dumpStep.singleSteps.insert(9U);
    op.inputList.emplace_back(MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1}));

    DataDumpWriter writer;
    ASSERT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);
    const std::string expectedDirectory = tempDirectory.Path() + "/42/model_name/9/";
    EXPECT_EQ(files[0].compare(0U, expectedDirectory.size(), expectedDirectory), 0U);

    config->dumpStep.singleSteps.clear();
    config->dumpStep.singleSteps.insert(10U);
    EXPECT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    files = GetRegularFiles(tempDirectory.Path());
    EXPECT_EQ(files.size(), 1U);

    OpDumpInfo noStep = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    std::shared_ptr<ModelDumpConfig> noStepConfig = std::const_pointer_cast<ModelDumpConfig>(noStep.config);
    noStepConfig->dumpStep.singleSteps.insert(0U);
    noStep.inputList.emplace_back(MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1}));
    EXPECT_EQ(writer.DumpOp(noStep), RuntimeThreadAicpuStatus::OK);
    files = GetRegularFiles(tempDirectory.Path());
    EXPECT_EQ(files.size(), 1U);
}

TEST(DataDumpWriterTest, ReportsStepIdAddressOutsideReadRange)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    uint8_t data = 7U;
    const uint64_t maxAddress = std::numeric_limits<uintptr_t>::max();
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    std::shared_ptr<ModelDumpConfig> config = std::const_pointer_cast<ModelDumpConfig>(op.config);
    config->hasStepIdAddress = true;
    config->stepIdAddress = maxAddress;
    op.inputList.emplace_back(MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1}));
    DataDumpWriter writer;

    testing::internal::CaptureStdout();
    const auto status = writer.DumpOp(op);
    const std::string log = testing::internal::GetCapturedStdout();

    const uint64_t maxReadStartAddress = maxAddress - sizeof(uint64_t) + 1U;
    const std::string expected = "field=step_id, address=" + std::to_string(maxAddress) + ", valid_range=[1, " +
                                 std::to_string(maxReadStartAddress) + "].";
    EXPECT_EQ(status, RuntimeThreadAicpuStatus::DATADUMP_ADDRESS_INVALID);
    EXPECT_NE(log.find(expected), std::string::npos) << log;
    EXPECT_TRUE(GetRegularFiles(tempDirectory.Path()).empty());
}

TEST(DataDumpWriterTest, SkipsTaskWithoutTensorData)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::ALL, DumpOutputType::TENSOR);
    DataDumpWriter writer;
    EXPECT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    EXPECT_TRUE(GetRegularFiles(tempDirectory.Path()).empty());
}

void ExpectTensorDumpMatchesGolden(const DumpMode dumpMode)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    uint8_t inputData[] = {1U, 2U};
    uint8_t outputData[] = {3U, 4U, 5U};
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), dumpMode, DumpOutputType::TENSOR);
    op.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(inputData, 2U, static_cast<int32_t>(DumpDataType::DT_FLOAT16), 0, {2}));
    op.outputList.emplace_back(
        MakeTensor<OutputDumpInfo>(outputData, 3U, static_cast<int32_t>(DumpDataType::DT_INT8), 2, {3}));
    op.outputList.back().originalDataType = static_cast<int32_t>(file_format::DataType::DT_FLOAT16);
    OpDumpInfo nanoOp = op;
    nanoOp.inputList[0].dataType = static_cast<int32_t>(file_format::DataType::DT_FLOAT16);
    nanoOp.outputList[0].dataType = static_cast<int32_t>(file_format::DataType::DT_INT8);
    nanoOp.outputList[0].originalDataType = static_cast<int32_t>(file_format::DataType::DT_FLOAT16);
    DataDumpFileDescriptors descriptors;
    ASSERT_EQ(
        EncodeDataDumpFileDescriptors(
            nanoOp, {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(inputData))},
            {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(outputData))}, descriptors),
        RuntimeThreadAicpuStatus::OK);

    DataDumpWriter writer;
    ASSERT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::OK);
    const std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);

    const bool includeInput = dumpMode != DumpMode::OUTPUT;
    const bool includeOutput = dumpMode != DumpMode::INPUT;
    if (!includeInput) {
        EXPECT_EQ(descriptors.inputs, MakeEmptyDescriptor(file_format::DescriptorType::INPUT));
    }
    if (!includeOutput) {
        EXPECT_EQ(descriptors.outputs, MakeEmptyDescriptor(file_format::DescriptorType::OUTPUT));
    }
    const uint64_t dataHeadLength =
        descriptors.inputs.size() + descriptors.outputs.size() + sizeof(uint32_t) + sizeof(uint32_t);
    std::vector<uint8_t> expected;
    AppendStruct(expected, dataHeadLength);
    AppendStruct(expected, file_format::MAGIC);
    AppendStruct(expected, file_format::VERSION);
    expected.insert(expected.end(), descriptors.inputs.begin(), descriptors.inputs.end());
    expected.insert(expected.end(), descriptors.outputs.begin(), descriptors.outputs.end());
    if (includeInput) {
        AppendBytes(expected, inputData, sizeof(inputData));
    }
    if (includeOutput) {
        AppendBytes(expected, outputData, sizeof(outputData));
    }
    EXPECT_EQ(ReadBinaryFile(files[0]), expected);
}

TEST(DataDumpWriterTest, WritesTensorGoldenLayoutForAllDumpModes)
{
    ExpectTensorDumpMatchesGolden(DumpMode::INPUT);
    ExpectTensorDumpMatchesGolden(DumpMode::OUTPUT);
    ExpectTensorDumpMatchesGolden(DumpMode::ALL);
}

template <typename Prefix>
void ExpectSecondTensorHasNoNestedFields(const std::vector<uint8_t>& encoded, const uint64_t address)
{
    constexpr size_t prefixOffset = sizeof(file_format::TlvHeader) + sizeof(file_format::ListPrefix);
    ASSERT_GE(encoded.size(), prefixOffset + sizeof(Prefix));
    file_format::ListPrefix list = {};
    std::memcpy(&list, encoded.data() + sizeof(file_format::TlvHeader), sizeof(list));
    EXPECT_EQ(list.count, 2U);
    Prefix first = {};
    std::memcpy(&first, encoded.data() + prefixOffset, sizeof(first));
    ASSERT_GT(first.nestedLength, 0U);
    const size_t secondOffset = prefixOffset + sizeof(first) + first.nestedLength;
    ASSERT_EQ(encoded.size(), secondOffset + sizeof(Prefix));
    Prefix second = {};
    std::memcpy(&second, encoded.data() + secondOffset, sizeof(second));
    EXPECT_EQ(second.address, address);
    EXPECT_EQ(second.nestedLength, 0U);
}

TEST(DataDumpFileEncoderTest, KeepsNestedFieldsLocalToEachTensor)
{
    OpDumpInfo op = MakeWriterOp("/tmp", DumpMode::ALL, DumpOutputType::TENSOR);
    op.inputList.resize(2U);
    op.inputList[0].shape = {2};
    op.outputList.resize(2U);
    op.outputList[0].originalName = "first_output";
    const std::vector<uint64_t> inputAddresses = {0x1000U, 0x2000U};
    const std::vector<uint64_t> outputAddresses = {0x3000U, 0x4000U};
    DataDumpFileDescriptors descriptors;

    ASSERT_EQ(
        EncodeDataDumpFileDescriptors(op, inputAddresses, outputAddresses, descriptors), RuntimeThreadAicpuStatus::OK);
    ExpectSecondTensorHasNoNestedFields<file_format::InputDescPrefix>(descriptors.inputs, inputAddresses.back());
    ExpectSecondTensorHasNoNestedFields<file_format::OutputDescPrefix>(descriptors.outputs, outputAddresses.back());
}

TEST(DataDumpFileEncoderTest, RejectsMismatchedTensorAndAddressCounts)
{
    OpDumpInfo op = MakeWriterOp("/tmp", DumpMode::ALL, DumpOutputType::TENSOR);
    op.inputList.emplace_back();
    op.outputList.emplace_back();
    const DataDumpFileDescriptors previous = {{0x11U}, {0x22U}};
    DataDumpFileDescriptors descriptors = previous;

    EXPECT_EQ(
        EncodeDataDumpFileDescriptors(op, {}, {0x2000U}, descriptors),
        RuntimeThreadAicpuStatus::DATADUMP_TENSOR_INVALID);
    EXPECT_EQ(descriptors.inputs, previous.inputs);
    EXPECT_EQ(descriptors.outputs, previous.outputs);
    EXPECT_EQ(
        EncodeDataDumpFileDescriptors(op, {0x1000U}, {}, descriptors),
        RuntimeThreadAicpuStatus::DATADUMP_TENSOR_INVALID);
    EXPECT_EQ(descriptors.inputs, previous.inputs);
    EXPECT_EQ(descriptors.outputs, previous.outputs);
}

struct DescriptorCopyFailure {
    unsigned int copyNumber;
    const char* name;
    const char* errorMessage;
};

class DataDumpDescriptorCopyFailureTest : public testing::TestWithParam<DescriptorCopyFailure> {
protected:
    void SetUp() override { copyCount_ = 0U; }
    void TearDown() override { GlobalMockObject::verify(); }

    static errno_t CopyUntilFailure(void* dest, size_t destMax, const void* source, size_t count)
    {
        if ((++copyCount_ == GetParam().copyNumber) || (count > destMax)) {
            return EINVAL;
        }
        (void)std::memcpy(dest, source, count);
        return EOK;
    }

private:
    static unsigned int copyCount_;
};

unsigned int DataDumpDescriptorCopyFailureTest::copyCount_ = 0U;

TEST_P(DataDumpDescriptorCopyFailureTest, ReportsFailingFieldAndKeepsPreviousDescriptors)
{
    OpDumpInfo op = MakeWriterOp("/tmp", DumpMode::ALL, DumpOutputType::TENSOR);
    InputDumpInfo input;
    input.shape = {2};
    input.originalShape = {1, 2};
    op.inputList.push_back(input);
    OutputDumpInfo output;
    output.shape = {2};
    output.originalShape = {1, 2};
    output.originalName = "output";
    op.outputList.push_back(output);
    const DataDumpFileDescriptors previous = {{0x11U}, {0x22U}};
    DataDumpFileDescriptors descriptors = previous;

    MOCKER(memcpy_s).expects(exactly(GetParam().copyNumber)).will(invoke(CopyUntilFailure));
    testing::internal::CaptureStdout();
    const RuntimeThreadAicpuStatus status = EncodeDataDumpFileDescriptors(op, {0x1000U}, {0x2000U}, descriptors);
    const std::string log = testing::internal::GetCapturedStdout();

    EXPECT_EQ(status, RuntimeThreadAicpuStatus::DATADUMP_TENSOR_INVALID);
    EXPECT_EQ(descriptors.inputs, previous.inputs);
    EXPECT_EQ(descriptors.outputs, previous.outputs);
    EXPECT_NE(log.find(GetParam().errorMessage), std::string::npos) << log;
}

// Shape TLVs each copy the value into a temporary buffer, then copy the TLV header and value into the descriptor.
// Inputs are encoded before outputs. Each parameter selects the first copy of the named field or encoding stage.
INSTANTIATE_TEST_SUITE_P(
    ByEncodingStage, DataDumpDescriptorCopyFailureTest,
    testing::Values(
        DescriptorCopyFailure{1U, "InputListPrefix", "Append DataDump input list prefix failed"},
        DescriptorCopyFailure{2U, "InputShape", "Encode DataDump input shape TLV failed"},
        DescriptorCopyFailure{5U, "InputOriginalShape", "Encode DataDump input original shape TLV failed"},
        DescriptorCopyFailure{8U, "InputDescriptorPrefix", "Append DataDump input descriptor prefix failed"},
        DescriptorCopyFailure{9U, "InputNestedTlvs", "Append DataDump input nested TLVs failed"},
        DescriptorCopyFailure{10U, "InputListTlv", "Encode DataDump input list TLV failed"},
        DescriptorCopyFailure{12U, "OutputListPrefix", "Append DataDump output list prefix failed"},
        DescriptorCopyFailure{13U, "OutputShape", "Encode DataDump output shape TLV failed"},
        DescriptorCopyFailure{16U, "OutputOriginalShape", "Encode DataDump output original shape TLV failed"},
        DescriptorCopyFailure{19U, "OutputOriginalName", "Encode DataDump output original name TLV failed"},
        DescriptorCopyFailure{21U, "OutputDescriptorPrefix", "Append DataDump output descriptor prefix failed"},
        DescriptorCopyFailure{22U, "OutputNestedTlvs", "Append DataDump output nested TLVs failed"},
        DescriptorCopyFailure{23U, "OutputListTlv", "Encode DataDump output list TLV failed"}),
    [](const testing::TestParamInfo<DescriptorCopyFailure>& info) { return info.param.name; });

TEST(DataDumpWriterTest, WritesEmptyDescriptorForMissingTensorList)
{
    uint8_t data = 1U;
    const uint64_t address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&data));

    OpDumpInfo outputOnly = MakeWriterOp("/tmp", DumpMode::ALL, DumpOutputType::TENSOR);
    outputOnly.outputList.emplace_back(
        MakeTensor<OutputDumpInfo>(&data, 1U, static_cast<int32_t>(file_format::DataType::DT_UINT8), 0, {1}));
    DataDumpFileDescriptors outputOnlyDescriptors;
    ASSERT_EQ(
        EncodeDataDumpFileDescriptors(outputOnly, {}, {address}, outputOnlyDescriptors), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(outputOnlyDescriptors.inputs, MakeEmptyDescriptor(file_format::DescriptorType::INPUT));
    EXPECT_GT(outputOnlyDescriptors.outputs.size(), MakeEmptyDescriptor(file_format::DescriptorType::OUTPUT).size());

    OpDumpInfo inputOnly = MakeWriterOp("/tmp", DumpMode::ALL, DumpOutputType::TENSOR);
    inputOnly.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(&data, 1U, static_cast<int32_t>(file_format::DataType::DT_UINT8), 0, {1}));
    DataDumpFileDescriptors inputOnlyDescriptors;
    ASSERT_EQ(
        EncodeDataDumpFileDescriptors(inputOnly, {address}, {}, inputOnlyDescriptors), RuntimeThreadAicpuStatus::OK);
    EXPECT_GT(inputOnlyDescriptors.inputs.size(), MakeEmptyDescriptor(file_format::DescriptorType::INPUT).size());
    EXPECT_EQ(inputOnlyDescriptors.outputs, MakeEmptyDescriptor(file_format::DescriptorType::OUTPUT));
}

TEST(DataDumpWriterTest, IgnoresTensorAddressFromUndumpedSide)
{
    uint8_t data[] = {1U, 2U};
    DataDumpWriter writer;

    TempDirectory outputDirectory;
    ASSERT_FALSE(outputDirectory.Path().empty());
    OpDumpInfo outputOnly = MakeWriterOp(outputDirectory.Path(), DumpMode::OUTPUT, DumpOutputType::TENSOR);
    InputDumpInfo invalidInput =
        MakeTensor<InputDumpInfo>(data, 2U, static_cast<int32_t>(DumpDataType::DT_UINT8), 0, {2});
    invalidInput.memory.address = 0U;
    outputOnly.inputList.emplace_back(invalidInput);
    outputOnly.outputList.emplace_back(
        MakeTensor<OutputDumpInfo>(data, 2U, static_cast<int32_t>(DumpDataType::DT_UINT8), 0, {2}));
    outputOnly.outputList.back().originalDataType = static_cast<int32_t>(file_format::DataType::DT_UINT8);
    EXPECT_EQ(writer.DumpOp(outputOnly), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(GetRegularFiles(outputDirectory.Path()).size(), 1U);

    TempDirectory inputDirectory;
    ASSERT_FALSE(inputDirectory.Path().empty());
    OpDumpInfo inputOnly = MakeWriterOp(inputDirectory.Path(), DumpMode::INPUT, DumpOutputType::TENSOR);
    inputOnly.inputList.emplace_back(
        MakeTensor<InputDumpInfo>(data, 2U, static_cast<int32_t>(DumpDataType::DT_UINT8), 0, {2}));
    OutputDumpInfo invalidOutput =
        MakeTensor<OutputDumpInfo>(data, 2U, static_cast<int32_t>(DumpDataType::DT_UINT8), 0, {2});
    invalidOutput.memory.address = 0U;
    inputOnly.outputList.emplace_back(invalidOutput);
    EXPECT_EQ(writer.DumpOp(inputOnly), RuntimeThreadAicpuStatus::OK);
    EXPECT_EQ(GetRegularFiles(inputDirectory.Path()).size(), 1U);
}

TEST(DataDumpWriterTest, ReportsAddressTensorDirectoryAndOpenFailures)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    uint8_t data = 1U;
    DataDumpWriter writer;

    OpDumpInfo invalidAddress = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    InputDumpInfo addressTensor = MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1});
    addressTensor.memory.address = 0U;
    invalidAddress.inputList.emplace_back(addressTensor);
    EXPECT_EQ(writer.DumpOp(invalidAddress), RuntimeThreadAicpuStatus::DATADUMP_ADDRESS_INVALID);

    OpDumpInfo invalidTensor = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::STATS);
    InputDumpInfo emptyTensor = MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1});
    emptyTensor.memory.size = 0U;
    invalidTensor.inputList.emplace_back(emptyTensor);
    EXPECT_EQ(writer.DumpOp(invalidTensor), RuntimeThreadAicpuStatus::DATADUMP_TENSOR_INVALID);

    OpDumpInfo directoryFailure =
        MakeWriterOp("/proc/runtime_thread_aicpu_datadump_invalid", DumpMode::INPUT, DumpOutputType::STATS);
    directoryFailure.inputList.emplace_back(MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1}));
    EXPECT_EQ(writer.DumpOp(directoryFailure), RuntimeThreadAicpuStatus::DATADUMP_CREATE_DIR_FAILED);

    OpDumpInfo openFailure = MakeWriterOp("/proc", DumpMode::INPUT, DumpOutputType::STATS);
    openFailure.inputList.emplace_back(MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1}));
    EXPECT_EQ(writer.DumpOp(openFailure), RuntimeThreadAicpuStatus::DATADUMP_OPEN_FILE_FAILED);

    uint64_t dataAddress = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&data));
    OpDumpInfo traditional = MakeWriterOp(tempDirectory.Path(), DumpMode::INPUT, DumpOutputType::TENSOR);
    InputDumpInfo traditionalTensor = MakeTensor<InputDumpInfo>(&data, 1U, 4, 0, {1});
    traditionalTensor.memory.addressType = AddressType::TRADITIONAL_ADDR;
    traditionalTensor.memory.address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&dataAddress));
    traditional.inputList.emplace_back(traditionalTensor);
    ASSERT_EQ(writer.DumpOp(traditional), RuntimeThreadAicpuStatus::OK);
    const std::vector<std::string> files = GetRegularFiles(tempDirectory.Path());
    ASSERT_EQ(files.size(), 1U);
    const std::vector<uint8_t> contents = ReadBinaryFile(files[0]);
    const size_t prefixOffset = sizeof(uint64_t) + sizeof(uint32_t) + sizeof(uint32_t) +
                                sizeof(file_format::TlvHeader) + sizeof(file_format::ListPrefix);
    ASSERT_GE(contents.size(), prefixOffset + sizeof(file_format::InputDescPrefix) + sizeof(data));
    file_format::InputDescPrefix prefix = {};
    std::memcpy(&prefix, contents.data() + prefixOffset, sizeof(prefix));
    EXPECT_EQ(prefix.addressType, static_cast<int32_t>(AddressType::TRADITIONAL_ADDR));
    EXPECT_EQ(prefix.address, dataAddress);
    EXPECT_EQ(contents.back(), data);
}

TEST(DataDumpWriterTest, RejectsInvalidResolvedTraditionalOutputAddress)
{
    TempDirectory tempDirectory;
    ASSERT_FALSE(tempDirectory.Path().empty());
    OpDumpInfo op = MakeWriterOp(tempDirectory.Path(), DumpMode::OUTPUT, DumpOutputType::TENSOR);
    uint64_t addressSlot = 0U;
    auto& output = op.outputList.emplace_back();
    output.memory.addressType = AddressType::TRADITIONAL_ADDR;
    output.memory.address = reinterpret_cast<uintptr_t>(&addressSlot);
    output.memory.size = 2U;
    DataDumpWriter writer;

    EXPECT_EQ(writer.DumpOp(op), RuntimeThreadAicpuStatus::DATADUMP_ADDRESS_INVALID);
    EXPECT_TRUE(GetRegularFiles(tempDirectory.Path()).empty());

    const uint64_t maxAddress = std::numeric_limits<uintptr_t>::max();
    addressSlot = maxAddress - 1U;
    testing::internal::CaptureStdout();
    const auto status = writer.DumpOp(op);
    const std::string log = testing::internal::GetCapturedStdout();

    const std::string expected = "resolved_address=" + std::to_string(addressSlot) +
                                 ", max_address=" + std::to_string(maxAddress) + ", size=2 bytes.";
    EXPECT_EQ(status, RuntimeThreadAicpuStatus::DATADUMP_ADDRESS_INVALID);
    EXPECT_NE(log.find(expected), std::string::npos) << log;
    EXPECT_TRUE(GetRegularFiles(tempDirectory.Path()).empty());
}

} // namespace
