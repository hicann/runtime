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
#include <cstdlib>
#include <cstring>
#include "mockcpp/mockcpp.hpp"
#include "operator_dumper.h"
#include "runtime/rt.h"
#include "rts/rts_device.h"
#include "rts/rts_stream.h"
#include "rts/rts_kernel.h"
#include "dump_manager.h"
#include "runtime_stub.h"
#include "dump_ability_probe.h"

using namespace Adx;

class OperatorDumperUtest : public testing::Test {
protected:
    virtual void SetUp()
    {
        // 默认构造普通单算子流场景：非capture、无PERSISTENT标志，保持同步行为
        SetStubStreamState(RT_STREAM_CAPTURE_STATUS_NONE, 0U);
        // 设备开关是文件级全局：用例之间互不影响
        OperatorDumper::FreeDevMemCache();
        MOCKER_CPP(&DumpAbilityProbe::IsNewDumpPathSupported).stubs().will(returnValue(false));
    }

    virtual void TearDown()
    {
        // 恢复桩默认值，兼容其他用例文件（如dump_manager_utest依赖capture默认ACTIVE）
        SetStubStreamState(RT_STREAM_CAPTURE_STATUS_ACTIVE, 0U);
        OperatorDumper::FreeDevMemCache();
        GlobalMockObject::verify();
    }
};

class OperatorDumperBuilder {
public:
    OperatorDumperBuilder() = default;
    OperatorDumperBuilder& OpType(const std::string& opType)
    {
        opType_ = opType;
        return *this;
    }

    OperatorDumperBuilder& OpName(const std::string& opName)
    {
        opName_ = opName;
        return *this;
    }

    OperatorDumperBuilder& DumpPath(const std::string& dumpPath)
    {
        dumpPath_ = dumpPath;
        return *this;
    }

    OperatorDumperBuilder& DumpMode(const std::string& dumpMode)
    {
        dumpMode_ = dumpMode;
        return *this;
    }

    OperatorDumperBuilder& DumpData(const std::string& dumpData)
    {
        dumpData_ = dumpData;
        return *this;
    }

    OperatorDumperBuilder& SetDumpType(const DumpType& dumpType)
    {
        dumpType_ = dumpType;
        return *this;
    }

    OperatorDumperBuilder& AddInputTensor(AddressType addrType = AddressType::TRADITIONAL)
    {
        TensorInfo tensor = {};
        tensor.tensorAddr = (int64_t*)0x1234;
        tensor.tensorSize = 1;
        tensor.type = TensorType::INPUT;
        tensor.placement = TensorPlacement::kOnDeviceHbm;
        tensor.addrType = addrType;
        tensor.shape.push_back(1);
        tensor.originShape.push_back(1);
        TensorInfoV2 tensorV2;
        DumpManager::Instance().ConvertTensorInfo(tensor, tensorV2);
        inputDumpTensors_.emplace_back(tensorV2);
        return *this;
    }

    OperatorDumperBuilder& AddOutputTensor(AddressType addrType = AddressType::TRADITIONAL)
    {
        TensorInfo tensor = {};
        tensor.tensorAddr = (int64_t*)0x1234;
        tensor.tensorSize = 2;
        tensor.type = TensorType::OUTPUT;
        tensor.placement = TensorPlacement::kOnDeviceHbm;
        tensor.addrType = addrType;
        tensor.shape.push_back(2);
        tensor.originShape.push_back(2);
        TensorInfoV2 tensorV2;
        DumpManager::Instance().ConvertTensorInfo(tensor, tensorV2);
        outputDumpTensors_.emplace_back(tensorV2);
        return *this;
    }

    OperatorDumperBuilder& Stream(rtStream_t stream)
    {
        stream_ = stream;
        return *this;
    }

    OperatorDumper Build()
    {
        OperatorDumper opDumper(opType_, opName_);
        opDumper.SetDumpSetting(GetDumpSetting())
            .InputDumpTensor(inputDumpTensors_)
            .OutputDumpTensor(outputDumpTensors_)
            .RuntimeStream(stream_);
        return opDumper;
    }

    DumpSetting GetDumpSetting() const
    {
        struct DumpConfig dumpConf;
        dumpConf.dumpPath = dumpPath_;
        dumpConf.dumpStatus = "on";
        dumpConf.dumpMode = dumpMode_;
        dumpConf.dumpData = dumpData_;
        DumpSetting setting;
        (void)setting.Init(dumpType_, dumpConf);
        return setting;
    }

private:
    std::string opType_{"TestOpType"};
    std::string opName_{"TestOpName"};
    std::string dumpPath_{"/path/to/dump/"};
    std::string dumpMode_{"all"};
    std::string dumpData_{"tensor"};
    DumpType dumpType_ = DumpType::OPERATOR;
    std::vector<DumpTensor> inputDumpTensors_;
    std::vector<DumpTensor> outputDumpTensors_;
    rtStream_t stream_{nullptr};
};

// 其它拷贝的桩错误码（runtime_stub.cpp 里的 RT_ERROR_STUB_FAILURE 是翻译单元内私有的）
static constexpr rtError_t STUB_COPY_FAILED = static_cast<rtError_t>(-1);

// 抓设备开关 H2D 写的源值：按目标地址过滤到开关那块设备内存。
static uint64_t g_switchWrittenValue = 0U;
static int32_t g_switchWriteCount = 0;
static void* g_switchDeviceAddr = nullptr;

// 记为"开关内存"的分配：8 字节 HBM 那块（InitDevMemDumpSwitch 里的 rtMalloc）。
static rtError_t CaptureSwitchMallocStub(void** devPtr, uint64_t size, rtMemType_t type, const uint16_t moduleId)
{
    (void)type;
    (void)moduleId;
    if ((devPtr == nullptr) || (size == 0U)) {
        return STUB_COPY_FAILED;
    }
    *devPtr = std::malloc(static_cast<size_t>(size));
    if (*devPtr == nullptr) {
        return STUB_COPY_FAILED;
    }
    // 只认首次：开关是下发路径上第一个 8 字节分配（InitDevMemDumpSwitch 早于 FillOpMappingInfo）；
    // 后面 CopyHostToDevice(&protoSize, sizeof(size_t)) 同样是 8 字节，不能覆盖这个地址。
    if ((size == sizeof(uint64_t)) && (g_switchDeviceAddr == nullptr)) {
        g_switchDeviceAddr = *devPtr;
    }
    return RT_ERROR_NONE;
}

static rtError_t CaptureSwitchWriteStub(void* dst, uint64_t destMax, const void* src, uint64_t cnt, rtMemcpyKind_t kind)
{
    // 只认开关内存的写：protoSize / proto 也是 8 字节 H2D，单看尺寸会误捕，必须按目标地址过滤。
    if (g_switchDeviceAddr != nullptr && dst == g_switchDeviceAddr) {
        if (src != nullptr) {
            g_switchWrittenValue = *static_cast<const uint64_t*>(src);
        }
        ++g_switchWriteCount;
    }
    // 其余拷贝保持原桩语义（真做一次拷贝）：老链路的 proto 下发抖同样走 rtMemcpy，
    // 若一律返回成功却不拷贝，后续会拿着未初始化的缓冲区继续跑。
    if ((dst == nullptr) || (src == nullptr)) {
        return STUB_COPY_FAILED;
    }
    (void)destMax;
    return std::memcpy(dst, src, static_cast<size_t>(cnt)) == dst ? RT_ERROR_NONE : STUB_COPY_FAILED;
}

// 空的 DumpCfg：走 LaunchWithCfg 且不依赖 model/step 等属性
static DumpCfg MakeEmptyDumpCfg()
{
    static std::vector<DumpAttr> attrs;
    DumpCfg dumpCfg;
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    return dumpCfg;
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_Tensor_Success)
{
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_SUCCESS);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_Stats_Success)
{
    OperatorDumper opDumper = OperatorDumperBuilder().DumpData("stats").AddInputTensor(AddressType::NOTILING).Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_SUCCESS);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtGetDevice_Error)
{
    MOCKER(rtGetDevice).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtsGetThreadLastTaskId_Error)
{
    MOCKER(rtsGetThreadLastTaskId).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtsStreamGetId_Error)
{
    MOCKER(rtsStreamGetId).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtsDeviceGetCapability_Error)
{
    MOCKER(rtsDeviceGetCapability).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtMalloc_Error)
{
    MOCKER(rtMalloc).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().DumpData("stats").AddInputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtMemcpy_Error)
{
    MOCKER(rtMemcpy).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_With_rtCpuKernelLaunch_Error)
{
    MOCKER(rtCpuKernelLaunchWithFlag).stubs().will(returnValue(-1));
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Build();
    EXPECT_EQ(opDumper.Launch(), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_StaticGraph_Tensor_Success)
{
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    std::string modelName{"modelName"};
    std::string dumpStep{"0|1|3"};
    attrs.push_back({DUMP_ATTR_MODEL_NAME, {.modelName = const_cast<char*>(modelName.c_str())}});
    attrs.push_back({DUMP_ATTR_MODEL_NAMESIZE, {.modelNameSize = modelName.size()}});
    attrs.push_back({DUMP_ATTR_MODEL_ID, {.modelId = 10U}});
    attrs.push_back({DUMP_ATTR_STEP_ID_ADDR, {.stepIdAddr = 0x1234}});
    attrs.push_back({DUMP_ATTR_ITER_PER_LOOP_ADDR, {.iterPerLoopAddr = 0x1234}});
    attrs.push_back({DUMP_ATTR_LOOP_COND_ADDR, {.loopCondAddr = 0x1234}});
    attrs.push_back({DUMP_ATTR_DUMP_STEP, {.dumpStep = const_cast<char*>(dumpStep.c_str())}});
    attrs.push_back({DUMP_ATTR_DUMP_STEPSIZE, {.dumpStepSize = dumpStep.size()}});
    attrs.push_back({DUMP_ATTR_STREAM_MODEL, {.streamModel = 0U}});
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_SUCCESS);
    opDumper.FreeDevMemCache();
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_DynamicGraph_Tensor_Success)
{
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    attrs.push_back({DUMP_ATTR_STREAM_MODEL, {.streamModel = 1U}});
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder().AddInputTensor().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_SUCCESS);
    opDumper.FreeDevMemCache();
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_StaticGraph_Stats_Success)
{
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder().DumpData("stats").AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_SUCCESS);
    opDumper.FreeDevMemCache();
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_StaticGraph_OverFlow_Success)
{
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper =
        OperatorDumperBuilder().SetDumpType(DumpType::OP_OVERFLOW).AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_SUCCESS);
    opDumper.FreeDevMemCache();
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_InitDumpSwitch_rtMalloc_Error)
{
    MOCKER(rtMalloc).stubs().will(returnValue(-1));
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_FAILED);
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_InitDumpSwitch_rtMemcpy_Error)
{
    MOCKER(rtMemcpy).stubs().will(returnValue(-1));
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_FAILED);
}

// 重复 aclmdlSetDump 换配置（tensor -> stats）：设备开关在下次下发时刷新为新位图。
// 首次下发分配并写入 tensor 位图；改为 stats 后只置脏（配置链线程可能无 context）；
// 下一次下发把 stats 位图写到同一块已分配的设备内存。
TEST_F(OperatorDumperUtest, Test_DumpSwitch_Reconfigured_RefreshedOnNextLaunch)
{
    g_switchWrittenValue = 0U;
    g_switchWriteCount = 0;
    g_switchDeviceAddr = nullptr;
    MOCKER(rtMalloc).stubs().will(invoke(CaptureSwitchMallocStub));
    MOCKER(rtMemcpy).stubs().will(invoke(CaptureSwitchWriteStub));

    OperatorDumper tensorDumper = OperatorDumperBuilder().AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(tensorDumper.LaunchWithCfg(MakeEmptyDumpCfg()), ADUMP_SUCCESS);
    EXPECT_EQ(1, g_switchWriteCount);
    EXPECT_EQ(0x1U, g_switchWrittenValue); // 首次分配写入：tensor 位图

    // 同一 aclmdlInitDump 生命周期内换配置：SetDumpConfig 只置脏
    OperatorDumper::MarkDevMemSwitchDirty();
    OperatorDumper statsDumper = OperatorDumperBuilder().DumpData("stats").AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(statsDumper.LaunchWithCfg(MakeEmptyDumpCfg()), ADUMP_SUCCESS);
    EXPECT_EQ(2, g_switchWriteCount);      // 已分配且脏：补写一次
    EXPECT_EQ(0x2U, g_switchWrittenValue); // 写入的是新配置（stats）的位图

    OperatorDumper::FreeDevMemCache();
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

// 开关已分配且配置未变：后续下发不再写设备（常态零开销）
TEST_F(OperatorDumperUtest, Test_DumpSwitch_NotDirty_NoRewriteOnLaunch)
{
    g_switchWrittenValue = 0U;
    g_switchWriteCount = 0;
    g_switchDeviceAddr = nullptr;
    MOCKER(rtMalloc).stubs().will(invoke(CaptureSwitchMallocStub));
    MOCKER(rtMemcpy).stubs().will(invoke(CaptureSwitchWriteStub));
    OperatorDumper opDumper = OperatorDumperBuilder().DumpData("stats").AddOutputTensor(AddressType::RAW).Build();
    EXPECT_EQ(opDumper.LaunchWithCfg(MakeEmptyDumpCfg()), ADUMP_SUCCESS);
    EXPECT_EQ(1, g_switchWriteCount);      // 首次分配写入
    EXPECT_EQ(0x2U, g_switchWrittenValue); // stats 位图
    EXPECT_EQ(opDumper.LaunchWithCfg(MakeEmptyDumpCfg()), ADUMP_SUCCESS);
    EXPECT_EQ(1, g_switchWriteCount);      // 未置脏：不重复写
    OperatorDumper::FreeDevMemCache();
    GlobalMockObject::verify();
    GlobalMockObject::reset();
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_NormalStream_Sync)
{
    // 普通单算子流：保持原有同步行为（传非空stream句柄，避免deferred判定被跳过）
    OperatorDumper opDumper =
        OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Stream(reinterpret_cast<rtStream_t>(0x1)).Build();
    MOCKER(rtStreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(opDumper.Launch(), ADUMP_SUCCESS);
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_PersistentStream_DeferSync)
{
    // 下沉流（PERSISTENT flag，含GE下沉流与aclGraph capture流，后者创建时也带此flag）：
    // 不执行流同步，proto device内存延迟释放
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_NONE, RT_STREAM_PERSISTENT);
    OperatorDumper opDumper =
        OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Stream(reinterpret_cast<rtStream_t>(0x1)).Build();
    MOCKER(rtStreamSynchronize).expects(never());
    EXPECT_EQ(opDumper.Launch(), ADUMP_SUCCESS);
    OperatorDumper::FreeDevMemCache();
}

TEST_F(OperatorDumperUtest, Test_DumpTensor_GetFlagsError_KeepSync)
{
    // rtStreamGetFlags查询失败：保守回退，保持原有同步行为
    MOCKER(rtStreamGetFlags).stubs().will(returnValue(-1));
    OperatorDumper opDumper =
        OperatorDumperBuilder().AddInputTensor().AddOutputTensor().Stream(reinterpret_cast<rtStream_t>(0x1)).Build();
    MOCKER(rtStreamSynchronize).expects(once()).will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(opDumper.Launch(), ADUMP_SUCCESS);
}

TEST_F(OperatorDumperUtest, Test_DumpTensorWithCfg_DynamicGraph_OnPersistentStream_DeferSync)
{
    // 动态图（STREAM_MODEL=1要求同步）叠加下沉流：下沉流守卫优先生效，不执行流同步
    SetStubStreamState(RT_STREAM_CAPTURE_STATUS_NONE, RT_STREAM_PERSISTENT);
    DumpCfg dumpCfg;
    std::vector<DumpAttr> attrs;
    attrs.push_back({DUMP_ATTR_STREAM_MODEL, {.streamModel = 1U}});
    dumpCfg.attrs = attrs.data();
    dumpCfg.numAttrs = attrs.size();
    OperatorDumper opDumper = OperatorDumperBuilder()
                                  .AddInputTensor()
                                  .AddOutputTensor(AddressType::RAW)
                                  .Stream(reinterpret_cast<rtStream_t>(0x1))
                                  .Build();
    MOCKER(rtStreamSynchronize).expects(never());
    EXPECT_EQ(opDumper.LaunchWithCfg(dumpCfg), ADUMP_SUCCESS);
    opDumper.FreeDevMemCache();
}
