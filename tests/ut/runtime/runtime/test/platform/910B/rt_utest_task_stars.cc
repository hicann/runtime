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
#include "securec.h"
#define protected public
#define private public
#include "base.hpp"
#include "task.hpp"
#include "stars.hpp"
#include "hwts.hpp"
#include "rt_unwrap.h"
#include "notify.hpp"
#include "count_notify.hpp"
#undef protected
#undef private
#include "ffts_task.h"
#include "rt_utest_stub.h"
#include "h2d_copy_mgr.hpp"
#include "task_info_v100.h"
#include "rdma_task.h"
#include "stream_task.h"
#include "runtime_dump_task.h"
#include "cond_op_stream_task.h"
#include "cond_op_label_task.h"
#include "maintenance_task.h"
#include "ringbuffer_maintain_task.h"
#include "common_task.h"
#include "model_execute_task.h"
#include "model_maintaince_task.h"
#include "event_task.h"
#include "notify_task.h"
#include "context.hpp"
#include "runtime.hpp"
#include "uma_arg_loader.hpp"
#include "stars_cond_isa_define.hpp"
#include "thread_local_container.hpp"
#include "raw_device.hpp"
#include "ctrl_sq.hpp"
#include "task_execute_time.h"
#include "capture_model_utils.hpp"
#include "stars_cond_isa_helper.hpp"
#include "../../rt_utest_config_define.hpp"
#include "task_res.hpp"
#include "davinci_kernel_task.h"
#include "dvpp_c.hpp"
#include "../../task_test_helper.h"
#include "../../common/rt_utest_context_reset_helper.hpp"
#include "memory_task.h"
#include "stars_external_event_cond_isa_helper.hpp"
#include "../../common/scoped_log_level.hpp"
#include "npu_driver.hpp"
#include "rt_utest_stub.h"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "stars_engine.hpp"

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

using namespace testing;
using namespace cce::runtime;

namespace {
class ScopedMixQosConfig {
public:
    explicit ScopedMixQosConfig(RawDevice* device)
        : config_(const_cast<qos_master_config_t&>(device->GetQosCfg())), previous_(config_)
    {}

    ~ScopedMixQosConfig() { config_ = previous_; }

private:
    // SetQosCfg cannot restore isAicoreQosConfiged=false; retain the complete original snapshot.
    qos_master_config_t& config_;
    const qos_master_config_t previous_;
};

class ScopedMixLogRecords {
public:
    ScopedMixLogRecords() { ClearLastDlogRecordLine(); }
    ~ScopedMixLogRecords() { ClearLastDlogRecordLine(); }
};

rtError_t CopyMixContextForTest(
    cce::runtime::NpuDriver* driver, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
{
    (void)driver;
    EXPECT_TRUE(kind == RT_MEMCPY_HOST_TO_HOST || kind == RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(size, sizeof(rtFftsPlusMixAicAivCtx_t));
    return memcpy_s(dst, destMax, src, size) == EOK ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE;
}
} // namespace

rtError_t stubGetHardVerBySocVer(const uint32_t deviceId, int64_t& hardwareVersion)
{
    hardwareVersion = PLATFORMCONFIG_CLOUD_V2;
    return DRV_ERROR_NONE;
}

class StarsTaskTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "StarsTaskTest start" << std::endl; }

    static void TearDownTestCase() { std::cout << "StarsTaskTest end" << std::endl; }

    virtual void SetUp()
    {
        GlobalMockObject::verify();
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        int32_t devId = -1;
        rtSetDevice(0);
        ut::ClearCurrentContextStatusForReset();
        ut::ClearCurrentDefaultStreamPending();
        rtGetDevice(&devId);
        dev_ = ((Runtime*)Runtime::Instance())->DeviceRetain(devId, 0);
        old = dev_->GetChipType();
        dev_->SetChipType(CHIP_910_B_93);

        const rtError_t streamRet = rtStreamCreate(&streamHandle_, 0);
        ASSERT_EQ(streamRet, RT_ERROR_NONE);
        stream_ = rt_ut::UnwrapOrNull<Stream>(streamHandle_);
        ASSERT_NE(stream_, nullptr);
        ctx_ = Runtime::Instance()->CurrentContext();
        std::cout << "RtsStApi test start start. old chiptype=" << old << std::endl;
    }
    virtual void TearDown()
    {
        GlobalMockObject::verify();
        EXPECT_EQ(rtStreamDestroy(streamHandle_), RT_ERROR_NONE);
        dev_->SetChipType(old);
        ((Runtime*)Runtime::Instance())->DeviceRelease(dev_);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        stream_ = nullptr;
        streamHandle_ = nullptr;
        dev_ = nullptr;
        std::cout << "RtsStApi test start end" << std::endl;
    }

protected:
    rtChipType_t oriChipType;
    Stream* stream_ = nullptr;
    rtStream_t streamHandle_ = nullptr;
    Device* dev_ = nullptr;
    Context* ctx_ = nullptr;
    rtChipType_t old;
};

// 这些用例只验证 LogicSq 字段，暂停回收线程，避免它在全局 feature mock 装卸时进入被替换的函数。
class StarsLogicSqTaskTest : public StarsTaskTest {
protected:
    void SetUp() override
    {
        StarsTaskTest::SetUp();
        engine_ = static_cast<StarsEngine*>(static_cast<RawDevice*>(dev_)->Engine_());
        engine_->DestroyRecycleThread();
    }

    void TearDown() override
    {
        EXPECT_NO_THROW(GlobalMockObject::verify());
        EXPECT_EQ(engine_->CreateRecycleThread(), RT_ERROR_NONE);
        StarsTaskTest::TearDown();
    }

private:
    StarsEngine* engine_ = nullptr;
};

TEST_F(StarsLogicSqTaskTest, StreamActiveLogicSqWithoutTargetStreamUsesTaskDevice)
{
    MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));
    LogicSq* logicSq = nullptr;
    const ScopeGuard cleanup([this, &logicSq]() {
        if (logicSq != nullptr) {
            dev_->GetLogicSqManage()->FreeLogicSq(logicSq->Id_());
        }
    });
    ASSERT_EQ(dev_->GetLogicSqManage()->CreateLogicSq(logicSq), RT_ERROR_NONE);
    ASSERT_NE(logicSq->GetExecutedTimesSvm(), nullptr);
    constexpr uint16_t targetSqId = 123U;
    constexpr uint64_t sqRegAddr = 0x12340000ULL;
    logicSq->SetRtsqId(targetSqId);
    logicSq->SetSqRegVirtualAddr(sqRegAddr);

    TaskInfo task = {};
    task.stream = stream_;
    task.u.streamactiveTask.activeStream = nullptr;
    task.u.streamactiveTask.activeLogicSqId = logicSq->Id_();
    task.u.streamactiveTask.activeStreamSqId = UINT32_MAX;
    int64_t chipId = 2;
    int64_t dieId = 1;
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::GetDevInfo)
        .expects(once())
        .with(eq(dev_->Id_()), eq(MODULE_TYPE_SYSTEM), eq(INFO_TYPE_PHY_CHIP_ID), outBoundP(&chipId))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::GetDevInfo)
        .expects(once())
        .with(eq(dev_->Id_()), eq(MODULE_TYPE_SYSTEM), eq(INFO_TYPE_PHY_DIE_ID), outBoundP(&dieId))
        .will(returnValue(RT_ERROR_NONE));

    rtStarsStreamActiveFcPara_t fcPara = {};
    EXPECT_EQ(InitFuncCallParaForStreamActiveTask(&task, fcPara, CHIP_910_B_93), RT_ERROR_NONE);
    const auto& props = dev_->GetDevProperties();
    EXPECT_EQ(fcPara.sqId, targetSqId);
    EXPECT_EQ(task.u.streamactiveTask.activeStreamSqId, targetSqId);
    EXPECT_EQ(fcPara.streamExecTimesAddr, RtPtrToValue(logicSq->GetExecutedTimesSvm()));
    EXPECT_EQ(fcPara.rtSqEnableAddr, props.rtsqVirtualAddr.rtSqEnableAddr + sqRegAddr);
    EXPECT_EQ(fcPara.rtSqTailAddr, props.rtsqVirtualAddr.rtSqTailAddr + sqRegAddr);
    EXPECT_EQ(fcPara.rtSqHeadAddr, props.rtsqVirtualAddr.rtSqHeadAddr + sqRegAddr);
    EXPECT_EQ(
        fcPara.rtSqFsmStateAddr, props.rtsqVirtualAddr.rtSqFsmStateAddr + dev_->GetChipAddr() +
                                     dev_->GetChipOffset() * static_cast<uint64_t>(chipId) +
                                     dev_->GetDieOffset() * static_cast<uint64_t>(dieId));
}

TEST_F(StarsLogicSqTaskTest, LogicSqCounterUsesPhysicalSqPoolWhenDecouplingEnabled)
{
    uint16_t counters[2048] = {};
    MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(true));
    MOCKER_CPP_VIRTUAL(dev_, &Device::GetSqExecTimesSvmBaseAddr_)
        .stubs()
        .will(returnValue(static_cast<void*>(counters)));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemFree)
        .expects(never())
        .with(eq(static_cast<void*>(counters + 123U)), mockcpp::any());

    LogicSq logicSq(dev_);
    ASSERT_EQ(logicSq.SetUp(1U, 32U), RT_ERROR_NONE);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), nullptr);
    logicSq.SetRtsqId(123U);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), counters + 123U);
    logicSq.SetRtsqId(456U);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), counters + 456U);
    logicSq.SetRtsqId(UINT16_MAX);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), nullptr);
}

TEST_F(StarsLogicSqTaskTest, LogicSqCounterKeepsAllocationWithoutDecoupling)
{
    MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport)
        .stubs()
        .with(eq(TS_FEATURE_SUPPORT_ACLGRAPH_DECOUPLING))
        .will(returnValue(false));

    LogicSq logicSq(dev_);
    ASSERT_EQ(logicSq.SetUp(1U, 32U), RT_ERROR_NONE);
    uint16_t* const counter = logicSq.GetExecutedTimesSvm();
    ASSERT_NE(counter, nullptr);
    logicSq.SetRtsqId(123U);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), counter);
    logicSq.SetRtsqId(UINT16_MAX);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), counter);
}

TEST_F(StarsTaskTest, CheckSqeSize)
{
    constexpr size_t sqeSize = 64;
    EXPECT_EQ(sizeof(rtStarsSqe_t), sqeSize);
    EXPECT_EQ(sizeof(cce::runtime::rtStarsCommonSqe_t), sqeSize);
    EXPECT_EQ(sizeof(RtStarsKernelSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsAicpuKernelSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsPhSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsEventSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsNotifySqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsWriteValueSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsMemcpyAsyncSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsStreamSwitchSqe), sqeSize);
    EXPECT_EQ(sizeof(RtStarsRdmaSinkSqe1), sqeSize);
    EXPECT_EQ(sizeof(RtStarsRdmaSinkSqe2), sqeSize);
    EXPECT_EQ(sizeof(RtStarsStreamResetHeadSqe), sqeSize);
}

TEST_F(StarsTaskTest, EnterBindStreamFailureClearsModel)
{
    rtModel_t modelHandle = nullptr;
    rtError_t ret = rtModelCreate(&modelHandle, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    Model* model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ASSERT_NE(model, nullptr);
    ASSERT_TRUE(dev_->IsStarsPlatform());
    ASSERT_TRUE(dev_->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_DEVICE_CTRL_SQ));

    MOCKER_CPP(&CtrlSQ::SendModelBindMsg).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    ret = model->EnterBindStream(stream_, 0);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(stream_->Model_(), nullptr);
    EXPECT_FALSE(stream_->GetBindFlag());

    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, StreamSwitch)
{
    Stream* trueStream = new Stream(dev_, 0);
    trueStream->Setup();

    std::vector<rtCondition_t> conds = {RT_EQUAL, RT_NOT_EQUAL,    RT_GREATER, RT_GREATER_OR_EQUAL,
                                        RT_LESS,  RT_LESS_OR_EQUAL};
    // stars cond op is not same as runtime.
    // when condition is true, it jump to end adn do nothing, but runtime is need jump to true stream.
    std::vector<rtStarsCondIsaBranchFunc3_t> expectStarsConds = {
        RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE,
        RT_STARS_COND_ISA_BRANCH_FUNC3_BLT, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE, RT_STARS_COND_ISA_BRANCH_FUNC3_BLT};

    ASSERT_EQ(conds.size(), expectStarsConds.size());

    int64_t varData = 0;
    int64_t value = 0;
    for (int i = 0; i < conds.size(); ++i) {
        TaskInfo task = {};
        task.id = i;
        InitByStream(&task, stream_);
        rtError_t ret = StreamSwitchTaskInitV1(&task, &varData, conds[i], value, trueStream);
        EXPECT_EQ(ret, RT_ERROR_NONE);
        rtStarsSqe_t sqe = {};
        auto& streamSwitchSqe = sqe.fuctionCallSqe;
        ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
        PrintErrorInfo(&task, dev_->Id_());
        TaskUnInitProc(&task);
    }
    DeleteStream(trueStream);
}

TEST_F(StarsTaskTest, StreamSwitchEx)
{
    Stream* trueStreams = new Stream(dev_, 0);
    trueStreams->Setup();
    uint32_t trueStreamSqId = trueStreams->GetSqId();
    uint32_t currentStreamId = (uint32_t)stream_->Id_();
    uint32_t currentStreamSqId = stream_->GetSqId();

    std::vector<rtCondition_t> conds = {RT_EQUAL, RT_NOT_EQUAL,    RT_GREATER, RT_GREATER_OR_EQUAL,
                                        RT_LESS,  RT_LESS_OR_EQUAL};

    // stars cond op is not same as runtime.
    // when condition is true, it jump to end adn do nothing, but runtime is need jump to true stream.
    std::vector<rtStarsCondIsaBranchFunc3_t> expectStarsConds = {
        RT_STARS_COND_ISA_BRANCH_FUNC3_BNE, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE,
        RT_STARS_COND_ISA_BRANCH_FUNC3_BLT, RT_STARS_COND_ISA_BRANCH_FUNC3_BGE, RT_STARS_COND_ISA_BRANCH_FUNC3_BLT};

    ASSERT_EQ(conds.size(), expectStarsConds.size());

    int64_t varData = 0;
    int64_t value = 0;

    std::vector<rtSwitchDataType_t> dataTypes = {RT_SWITCH_INT32, RT_SWITCH_INT64};

    for (auto dataType : dataTypes) {
        rtStarsCondIsaLoadImmFunc3_t expectLdFunc3 =
            (dataType == RT_SWITCH_INT64) ? RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD : RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LW;
        for (int i = 0; i < conds.size(); ++i) {
            TaskInfo task = {};
            task.id = i;
            InitByStream(&task, stream_);
            rtError_t ret = StreamSwitchTaskInitV2(&task, &varData, conds[i], trueStreams, &value, dataType);
            EXPECT_EQ(ret, RT_ERROR_NONE);
            rtStarsSqe_t sqe = {};
            auto& streamSwitchExSqe = sqe.fuctionCallSqe;
            ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
            TaskUnInitProc(&task);
        }
    }
    DeleteStream(trueStreams);
}

TEST_F(StarsTaskTest, RdmaNoSink)
{
    TaskInfo rdmaNoSinkTask = {};
    uint32_t dbIndex = 0x6000U;
    uint64_t dbInfo = 0x500000001ULL;

    InitByStream(&rdmaNoSinkTask, stream_);
    rtError_t ret = RdmaDbSendTaskInit(&rdmaNoSinkTask, dbIndex, dbInfo, 0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t sqeNum = GetSendSqeNum(&rdmaNoSinkTask);
    EXPECT_EQ(sqeNum, 1U);

    TaskInfo* task = &rdmaNoSinkTask;
    rtStarsSqe_t command = {};
    RtStarsWriteValueSqe& sqe = command.writeValueSqe;
    ToConstructSqe(task, &command, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.header.wr_cqe, 0);
    EXPECT_EQ(sqe.va, 0U);
    EXPECT_EQ(sqe.write_value_part0, dbInfo & MASK_32_BIT);
    EXPECT_EQ(sqe.write_value_part1, dbInfo >> UINT32_BIT_NUM);

    ConstructSqeBase(&rdmaNoSinkTask, &command, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(command.phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
}

TEST_F(StarsTaskTest, RdmaSink)
{
    rtError_t ret;
    rtModel_t model;
    rtStream_t streamHandle = nullptr;
    Stream* stream = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ASSERT_NE(stream, nullptr);
    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelBindStream(model, streamHandle, 0);
    EXPECT_NE(ret, RT_ERROR_NONE);

    uint16_t* svm = stream->GetExecutedTimesSvm();
    uintptr_t svmAddr = (uintptr_t)svm;
    EXPECT_NE(svm, nullptr);

    TaskInfo rdmaSinkTask1 = {};
    TaskInfo rdmaSinkTask2 = {};
    rtRdmaDbIndex_t dbIndex;
    rtRdmaDbInfo_t dbInfo;
    dbInfo.cmd.sqProducerIdx = 5U;
    dbIndex.dbIndexStars.sqDepthBitWidth = 6U;
    dbIndex.dbIndexStars.vfId = 0U;
    dbIndex.dbIndexStars.dieId = 0U;

    stream->SetBindFlag(true);
    InitByStream(&rdmaSinkTask1, stream);
    ret = RdmaDbSendTaskInit(&rdmaSinkTask1, dbIndex.value, dbInfo.value, 1);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t sqeNum = GetSendSqeNum(&rdmaSinkTask1);
    EXPECT_EQ(sqeNum, 1U);

    TaskInfo* task1 = &rdmaSinkTask1;
    rtStarsSqe_t command1 = {};
    RtStarsRdmaSinkSqe1& sqe1 = command1.rdmaSinkSqe1;
    ToConstructSqe(task1, &command1, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe1.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
    EXPECT_EQ(sqe1.sqeHeader.wr_cqe, 0U);
    EXPECT_EQ(sqe1.sqeHeader.l1_lock, 1U);
    EXPECT_EQ(sqe1.sqeHeader.l1_unlock, 0U);
    EXPECT_EQ(sqe1.csc, 1U);
    EXPECT_EQ(sqe1.slli1.shamt, dbIndex.dbIndexStars.sqDepthBitWidth);
    EXPECT_EQ(sqe1.addi.immd, dbInfo.cmd.sqProducerIdx);
    EXPECT_EQ(sqe1.lhu.immdAddrHigh, svmAddr >> UINT32_BIT_NUM);
    EXPECT_EQ(sqe1.lhu.immdAddrLow, svmAddr & MASK_32_BIT);

    InitByStream(&rdmaSinkTask2, stream);
    ret = RdmaDbSendTaskInit(&rdmaSinkTask2, dbIndex.value, dbInfo.value, 2);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    sqeNum = GetSendSqeNum(&rdmaSinkTask2);
    EXPECT_EQ(sqeNum, 1U);

    TaskInfo* task2 = &rdmaSinkTask2;
    rtStarsSqe_t command2 = {};
    RtStarsRdmaSinkSqe2& sqe2 = command2.rdmaSinkSqe2;
    ToConstructSqe(task2, &command2, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe2.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
    EXPECT_EQ(sqe2.sqeHeader.wr_cqe, 0U);
    EXPECT_EQ(sqe2.sqeHeader.l1_lock, 0U);
    EXPECT_EQ(sqe2.sqeHeader.l1_unlock, 1U);
    EXPECT_EQ(sqe2.csc, 0U);

    ret = rtModelUnbindStream(model, streamHandle);
    EXPECT_NE(ret, ACL_RT_SUCCESS);
    stream->SetModel(nullptr);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Model>(model)->ModelRemoveStream(stream);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

class RdmaSinkCounterTest : public StarsTaskTest, public testing::WithParamInterface<int> {};

TEST_P(RdmaSinkCounterTest, SelectsModelCounterOnlyForCaptureModel)
{
    Model* model = nullptr;
    if (GetParam() != 0) {
        const ModelType type = GetParam() == 1 ? RT_MODEL_NORMAL : RT_MODEL_CAPTURE_MODEL;
        ASSERT_EQ(ctx_->ModelCreate(&model, type), RT_ERROR_NONE);
        ASSERT_NE(model, nullptr);
    }
    const ScopeGuard modelGuard([&]() {
        stream_->SetModel(nullptr);
        stream_->SetBindFlag(false);
        if (model != nullptr) {
            EXPECT_EQ(ctx_->ModelDestroy(model), RT_ERROR_NONE);
        }
    });
    if (GetParam() == 3) {
        model->FreeExecutedTimesSvm();
    }
    stream_->SetModel(model);
    stream_->SetBindFlag(true);
    const uint64_t expectedAddress =
        GetParam() == 2 ? RtPtrToValue(model->GetExecutedTimesSvm()) : RtPtrToValue(stream_->GetExecutedTimesSvm());
    ASSERT_NE(expectedAddress, 0ULL);
    TaskInfo task = {};
    InitByStream(&task, stream_);
    rtRdmaDbIndex_t dbIndex = {};
    dbIndex.dbIndexStars.sqDepthBitWidth = 6U;
    dbIndex.dbIndexStars.dieId = static_cast<uint32_t>(dev_->GetPhyDieId());
    rtRdmaDbInfo_t dbInfo = {};
    dbInfo.cmd.sqProducerIdx = 5U;
    ASSERT_EQ(RdmaDbSendTaskInit(&task, dbIndex.value, dbInfo.value, 1U), RT_ERROR_NONE);
    rtStarsSqe_t command = {};
    ToConstructSqe(&task, &command, TaskSqeInfo{0ULL, 0ULL});
    const RtStarsRdmaSinkSqe1& sqe = command.rdmaSinkSqe1;
    EXPECT_EQ(sqe.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
    EXPECT_EQ(sqe.lhu.immdAddrHigh, expectedAddress >> UINT32_BIT_NUM);
    EXPECT_EQ(sqe.lhu.immdAddrLow, expectedAddress & MASK_32_BIT);
}

INSTANTIATE_TEST_SUITE_P(ModelTypes, RdmaSinkCounterTest, testing::Values(0, 1, 2, 3));

TEST_F(StarsTaskTest, ModelExecute)
{
    rtError_t ret;
    rtModel_t model;
    TaskInfo mdlExecTask = {};

    rtStream_t headSreamHandle = nullptr;
    Stream* headSream = nullptr;
    ret = rtStreamCreate(&headSreamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    headSream = rt_ut::UnwrapOrNull<Stream>(headSreamHandle);
    ASSERT_NE(headSream, nullptr);

    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelBindStream(model, headSreamHandle, RT_HEAD_STREAM);
    EXPECT_NE(ret, RT_ERROR_NONE);
    headSream->SetBindFlag(true);

    InitByStream(&mdlExecTask, headSream);

    ret = ModelExecuteTaskInit(
        &mdlExecTask, rt_ut::UnwrapOrNull<Model>(model), rt_ut::UnwrapOrNull<Model>(model)->Id_(), 0);
    EXPECT_NE(ret, RT_ERROR_NONE);
    uint32_t sqeNum = GetSendSqeNum(&mdlExecTask);
    EXPECT_EQ(sqeNum, 1U);

    TaskInfo* task = &mdlExecTask;
    rtStarsSqe_t command[3] = {};
    ToConstructSqe(task, command, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_NE(ret, RT_ERROR_NONE);
    TaskUnInitProc(task);
    ret = rtModelUnbindStream(model, headSreamHandle);
    EXPECT_NE(ret, ACL_RT_SUCCESS);

    headSream->SetModel(nullptr);
    ret = rtStreamDestroy(headSreamHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Model>(model)->ModelRemoveStream(headSream);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, ModelExecute_failed)
{
    rtError_t ret;
    rtModel_t model;
    TaskInfo mdlExecTask = {};
    rtStream_t headSreamHandle = nullptr;
    Stream* headSream = nullptr;
    ret = rtStreamCreate(&headSreamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    headSream = rt_ut::UnwrapOrNull<Stream>(headSreamHandle);
    ASSERT_NE(headSream, nullptr);

    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelBindStream(model, headSreamHandle, RT_HEAD_STREAM);
    EXPECT_NE(ret, RT_ERROR_NONE);
    headSream->SetBindFlag(true);

    InitByStream(&mdlExecTask, headSream);
    MOCKER(memcpy_s).stubs().will(returnValue(EINVAL));
    ret = ModelExecuteTaskInit(
        &mdlExecTask, rt_ut::UnwrapOrNull<Model>(model), rt_ut::UnwrapOrNull<Model>(model)->Id_(), 0);
    EXPECT_NE(ret, RT_ERROR_SEC_HANDLE);

    ret = rtModelUnbindStream(model, headSreamHandle);
    EXPECT_NE(ret, RT_ERROR_NONE);

    headSream->SetModel(nullptr);
    ret = rtStreamDestroy(headSreamHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Model>(model)->ModelRemoveStream(headSream);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, FuncCallAllocDevMem_devMem_failed)
{
    rtError_t ret;
    rtModel_t model;
    TaskInfo mdlExecTask = {};
    rtStream_t headSreamHandle = nullptr;
    Stream* headSream = nullptr;
    ret = rtStreamCreate(&headSreamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    headSream = rt_ut::UnwrapOrNull<Stream>(headSreamHandle);
    ASSERT_NE(headSream, nullptr);

    ret = rtModelCreate(&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelBindStream(model, headSreamHandle, RT_HEAD_STREAM);
    EXPECT_NE(ret, RT_ERROR_NONE);
    headSream->SetBindFlag(true);

    InitByStream(&mdlExecTask, headSream);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_INPUT));
    ret = ModelExecuteTaskInit(
        &mdlExecTask, rt_ut::UnwrapOrNull<Model>(model), rt_ut::UnwrapOrNull<Model>(model)->Id_(), 0);
    EXPECT_NE(ret, RT_ERROR_DRV_INPUT);

    ret = rtModelUnbindStream(model, headSreamHandle);
    EXPECT_NE(ret, RT_ERROR_NONE);

    headSream->SetModel(nullptr);
    ret = rtStreamDestroy(headSreamHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Model>(model)->ModelRemoveStream(headSream);
    ret = rtModelDestroy(model);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, ExternalWaitSlotFuncCallZeroSatisfiedBeforeDereference)
{
    RtStarsExternalWaitFuncCall fc = {};
    RtStarsExternalWaitFuncCallPara para = {};
    para.waitRefreshAddr = 0x12340000U;
    para.maxLoop = 15U;
    para.sqIdMemAddr = 0x23450000U;
    para.sqHeadPre = 7U;

    ConstructExternalWaitFuncCall(fc, para);

    const uint8_t waitSuccessOffset =
        static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, end) / sizeof(uint32_t));
    const uint8_t waitFailedOffset =
        static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, gotoPreDynamic) / sizeof(uint32_t));
    EXPECT_LT(offsetof(RtStarsExternalWaitFuncCall, zeroSatisfied), offsetof(RtStarsExternalWaitFuncCall, loadActual));
    EXPECT_EQ(fc.zeroSatisfied.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ);
    EXPECT_EQ(fc.zeroSatisfied.jumpInstrOffset, waitSuccessOffset & 0xFU);
    EXPECT_EQ(fc.loadActual.func3, RT_STARS_COND_ISA_LOAD_FUNC3_LDR);
    EXPECT_EQ(fc.loadActual.rs1, RT_STARS_COND_ISA_REGISTER_R2);
    EXPECT_EQ(fc.loadActual.rd, RT_STARS_COND_ISA_REGISTER_R1);
    EXPECT_EQ(fc.maskLow8.func3, RT_STARS_COND_ISA_OP_IMM_FUNC3_ANDI);
    EXPECT_EQ(fc.maskLow8.immd, 0xFFU);
    EXPECT_EQ(fc.waitSatisfied.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU);
    EXPECT_EQ(fc.waitSatisfied.jumpInstrOffset, waitSuccessOffset & 0xFU);
    EXPECT_EQ(fc.loadMaxLoop.immd, para.maxLoop);
    EXPECT_EQ(fc.loopLimit.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU);
    EXPECT_EQ(fc.loopLimit.jumpInstrOffset, waitFailedOffset & 0xFU);
    EXPECT_EQ(fc.end.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(fc.end.func3, RT_STARS_COND_ISA_OP_IMM_FUNC3_NOP);
    EXPECT_EQ(fc.gotoPreDynamic.gotoDynamic.func3, RT_STARS_COND_ISA_STREAM_FUNC3_GOTO_R);
}

TEST_F(StarsTaskTest, ExternalWaitRebuildUsesOriginalTaskPosition)
{
    TaskInfo taskInfo = {};
    uint8_t funcCallMem[sizeof(RtStarsExternalWaitFuncCall)] = {};
    RtStarsMemWaitValueInstrFcPara fcPara = {};

    InitByStream(&taskInfo, stream_);
    taskInfo.type = TS_TASK_TYPE_CAPTURE_WAIT_EXTERNAL;
    taskInfo.pos = 0U;
    taskInfo.u.memWaitValueTask.funcCallSvmMem2 = funcCallMem;
    stream_->SetBindFlag(true);
    stream_->taskPersistentTail_.Set(6U);

    InitFuncCallParaForMemWaitTask(&taskInfo, fcPara);

    EXPECT_EQ(fcPara.sqHeadPre, 1U);
}

TEST_F(StarsTaskTest, ExternalWaitFuncCallDynamicBindLoadsSqId)
{
    RtStarsExternalWaitFuncCall fc = {};
    RtStarsExternalWaitFuncCallPara para = {};
    para.waitRefreshAddr = 0x12340000U;
    para.maxLoop = 15U;
    para.sqIdMemAddr = 0x23450000U;
    para.sqHeadPre = 7U;

    ConstructExternalWaitFuncCall(fc, para);

    const uint8_t waitFailedOffset =
        static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, gotoPreDynamic) / sizeof(uint32_t));
    const uint8_t waitSuccessOffset =
        static_cast<uint8_t>(offsetof(RtStarsExternalWaitFuncCall, end) / sizeof(uint32_t));
    EXPECT_EQ(fc.gotoPreDynamic.loadSqId.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    EXPECT_EQ(fc.gotoPreDynamic.loadSqId.rd, RT_STARS_COND_ISA_REGISTER_R3);
    EXPECT_EQ(fc.gotoPreDynamic.loadSqId.immdAddrHigh, (para.sqIdMemAddr >> 32U) & 0x1FFFFU);
    EXPECT_EQ(fc.gotoPreDynamic.loadSqId.immdAddrLow, para.sqIdMemAddr & 0xFFFFFFFFU);
    EXPECT_EQ(fc.gotoPreDynamic.llwiSqHead.immdLow, para.sqHeadPre);
    EXPECT_EQ(fc.gotoPreDynamic.gotoDynamic.func3, RT_STARS_COND_ISA_STREAM_FUNC3_GOTO_R);
    EXPECT_EQ(fc.gotoPreDynamic.gotoDynamic.rs1, RT_STARS_COND_ISA_REGISTER_R3);
    EXPECT_EQ(fc.jumpWaitFailed.csrrw.rs1, RT_STARS_COND_ISA_REGISTER_R1);
    EXPECT_EQ(fc.loadMaxLoop.func3, RT_STARS_COND_ISA_OP_IMM_FUNC3_ADDI);
    EXPECT_EQ(fc.loadMaxLoop.rs1, RT_STARS_COND_ISA_REGISTER_R0);
    EXPECT_EQ(fc.loadMaxLoop.rd, RT_STARS_COND_ISA_REGISTER_R5);
    EXPECT_EQ(fc.loadMaxLoop.immd, para.maxLoop);
    EXPECT_EQ(fc.loopLimit.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BGEU);
    EXPECT_EQ(fc.loopLimit.rs1, RT_STARS_COND_ISA_REGISTER_R4);
    EXPECT_EQ(fc.loopLimit.rs2, RT_STARS_COND_ISA_REGISTER_R5);
    EXPECT_EQ(fc.loopLimit.jumpInstrOffset, waitFailedOffset & 0xFU);
    EXPECT_EQ(fc.waitSatisfied.jumpInstrOffset, waitSuccessOffset & 0xFU);
}

TEST_F(StarsTaskTest, SoftwareSqDynamicProfMemWaitBuildsExtendedFuncCall)
{
    RtStarsMemWaitValueLastInstrFcExWithDynamicProf fc = {};
    RtStarsMemWaitValueInstrFcParaWithDynamicProf para = {};
    para.devAddr = 0x12340000U;
    para.value = 1U;
    para.maxLoop = 15U;
    para.sqIdMemAddr = 0x23450000U;
    para.profSwitchAddr = 0x34560000U;
    para.profDisableAddr = 0x45670000U;
    para.swapBufferBaseAddr = 0x56780000U;
    para.swapBufferProfCfgOffset = 0x40U;
    para.swapBufferUpdateAddr = 0x67890000U;
    para.swapBufferUpdateValue = 0x80000003U;
    para.sqSwapShift = 6U;
    para.sqId = 3U;
    para.sqHeadPre = 7U;

    ConstructMemWaitValueInstr2ExWithDynamicProf(fc, para);

    EXPECT_EQ(fc.loadProfDisableStatus1.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    EXPECT_EQ(fc.branch4.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BEQ);
    EXPECT_EQ(fc.loadProfDisableStatus2.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
    EXPECT_EQ(fc.branch6.func3, RT_STARS_COND_ISA_BRANCH_FUNC3_BNE);
    EXPECT_EQ(fc.loadSqId1.func3, RT_STARS_COND_ISA_LOAD_IMM_FUNC3_LD);
}

TEST_F(StarsTaskTest, ModelMaintaince)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtModelCreate(&modelHandle, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    rtStarsSqe_t sqe = {};

    InitByStream(&maintainceTask, stream_);
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_ADD, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.phSqe.pre_p, 1U);

    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_LOAD_COMPLETE, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_LOAD_COMPLETE, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_MODEL_ABORT, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    (void)ModelMaintainceTaskInit(&maintainceTask, MMT_STREAM_DEL, model, stream, RT_MODEL_HEAD_STREAM, 0U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(stream->GetBindFlag(), false);
    EXPECT_EQ(sqe.phSqe.pre_p, 1U);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, MaintainceTaskForceRecycle)
{
    TaskInfo maintainceTask = {};
    TaskInfo* task = &maintainceTask;
    rtStarsSqe_t sqe = {};

    InitByStream(&maintainceTask, stream_);
    (void)MaintenanceTaskInit(&maintainceTask, MT_STREAM_RECYCLE_TASK, 100U, 1U);
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.pre_p, 1U);
}

TEST_F(StarsTaskTest, WaitEndgraphError)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo task = {};
    InitByStream(&task, stream);
    ret = NotifyWaitTaskInit(&task, 0, 0, nullptr, nullptr, false);
    rtStarsSqe_t sqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint32_t errorcode = 10;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = 1U;
    wait_cqe.errorCode = 0U;

    SetStarsResult(&task, wait_cqe);
    Complete(&task, 0);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&execTask, cqe);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DoCompleteStarsError)
{
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo task = {};
    InitByStream(&task, stream);
    ret = NotifyWaitTaskInit(&task, 0, 0, nullptr, nullptr, false);
    rtStarsSqe_t sqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint32_t errorcode = 10;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = 1U;
    wait_cqe.errorCode = 1U;

    TaskInfo* errTask = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_KERNEL_AICORE, ret);
    dev_->GetTaskFactory()->SetSerialId(stream_, errTask);
    Kernel* kernel = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(errTask, kernel, kernel->GetKernelAttrType(), 1, nullptr);
    delete kernel;
    EXPECT_EQ(errTask->type, TS_TASK_TYPE_KERNEL_AICORE);

    rtStarsCqeSwStatus_t sw_status;
    sw_status.modelExec.streamId = errTask->stream->Id_();
    sw_status.modelExec.taskId = errTask->id;
    GetRealReportFaultTask(&task, static_cast<const void*>(&sw_status));
    (void)dev_->GetTaskFactory()->Recycle(errTask);
    SetStarsResult(&task, wait_cqe);
    Complete(&task, 0);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);
    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&execTask, cqe);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DoCompleteStarsError2)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate((rtModel_t*)&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo task = {};
    InitByStream(&task, stream);
    ret = NotifyWaitTaskInit(&task, 0, 0, nullptr, nullptr, false);
    rtStarsSqe_t sqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint32_t errorcode = 10;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = 1U;
    wait_cqe.errorCode = 2U;

    SetStarsResult(&task, wait_cqe);
    Complete(&task, 0);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);
    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&execTask, cqe);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DoCompleteStarsError3)
{
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate((rtModel_t*)&model, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo task = {};
    InitByStream(&task, stream);
    ret = NotifyWaitTaskInit(&task, 0, 0, nullptr, nullptr, false);
    rtStarsSqe_t sqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint32_t errorcode = 10;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = 1U;
    wait_cqe.errorCode = 3U;

    SetStarsResult(&task, wait_cqe);
    Complete(&task, 0);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);
    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&execTask, cqe);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DoCompleteStarsSdmaError)
{
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;

    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo task = {};
    InitByStream(&task, stream);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);

    execTask.errorCode = 0x221;
    execTask.mte_error = 0x221;
    MOCKER(GetRealReportFaultTaskForModelExecuteTask).stubs().will(returnValue(&execTask));
    Complete(&execTask, 0);

    GlobalMockObject::verify();

    execTask.errorCode = 0x221;
    execTask.mte_error = 0xFFFF;
    MOCKER(GetRealReportFaultTaskForModelExecuteTask).stubs().will(returnValue(&execTask));
    Complete(&execTask, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, RingBufferMaintain)
{
    TaskInfo task = {};
    rtStarsSqe_t sqe = {};
    uint64_t offset = 0x123400U;
    InitByStream(&task, stream_);
    ASSERT_EQ(RingBufferMaintainTaskInit(&task, reinterpret_cast<void*>(0x100U), 0, 10), RT_ERROR_NONE);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(eq(static_cast<int32_t>(dev_->Id_())), eq(uint64_t{0x100U}), outBoundP(&offset))
        .will(returnValue(RT_ERROR_NONE));

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.pre_p, 1U);
    EXPECT_EQ(sqe.phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.ringbuffer_offset, offset);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.total_len, 10U);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.ringbuffer_del_flag, 0U);
}

TEST_F(StarsTaskTest, RingBufferMaintainAddressTranslateFailure)
{
    TaskInfo task = {};
    rtStarsSqe_t sqe = {};
    InitByStream(&task, stream_);
    ASSERT_EQ(RingBufferMaintainTaskInit(&task, reinterpret_cast<void*>(0x100U), 0, 10), RT_ERROR_NONE);
    sqe.phSqe.u.ring_buffer_control_info.ringbuffer_offset = 0xABCDU;
    sqe.phSqe.u.ring_buffer_control_info.total_len = 20U;
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemAddressTranslate)
        .expects(once())
        .with(eq(static_cast<int32_t>(dev_->Id_())), eq(uint64_t{0x100U}), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR));

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.type, RT_STARS_SQE_TYPE_INVALID);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.ringbuffer_offset, 0xABCDU);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.total_len, 20U);
}

TEST_F(StarsTaskTest, RingBufferMaintainDeleteSkipsAddressTranslate)
{
    TaskInfo task = {};
    rtStarsSqe_t sqe = {};
    InitByStream(&task, stream_);
    ASSERT_EQ(RingBufferMaintainTaskInit(&task, reinterpret_cast<void*>(0x100U), 1, 10), RT_ERROR_NONE);
    sqe.phSqe.u.ring_buffer_control_info.ringbuffer_offset = 0xABCDU;
    sqe.phSqe.u.ring_buffer_control_info.total_len = 20U;
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemAddressTranslate).expects(never());

    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.ringbuffer_offset, 0U);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.total_len, 0U);
    EXPECT_EQ(sqe.phSqe.u.ring_buffer_control_info.ringbuffer_del_flag, RINGBUFFER_NEED_DEL);
}

TEST_F(StarsTaskTest, SetStarsEventWaitTask)
{
    TaskInfo execTask = {};
    execTask.errorCode = 1U;
    execTask.type = TS_TASK_TYPE_STREAM_WAIT_EVENT;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorCode = 3U;

    SetStarsResult(&execTask, wait_cqe);
    EXPECT_EQ(execTask.errorCode, 3U);
}

TEST_F(StarsTaskTest, DeviceSatMode)
{
    rtError_t ret;
    rtFloatOverflowMode_t mode = RT_OVERFLOW_MODE_UNDEF;

    ret = rtGetDeviceSatMode(&mode);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(mode, RT_OVERFLOW_MODE_INFNAN);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_INFNAN);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtGetDeviceSatMode(&mode);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(mode, RT_OVERFLOW_MODE_INFNAN);

    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtGetDeviceSatModeForStream(stream, &mode);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(mode, RT_OVERFLOW_MODE_INFNAN);
    ret = rtGetDeviceSatModeForStream(nullptr, &mode);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(mode, RT_OVERFLOW_MODE_INFNAN);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_UNDEF);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_SATURATION);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, OverflowSwitch)
{
    rtError_t ret;
    rtStream_t stream;
    ret = rtStreamCreate(&stream, 0);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    uint32_t flags = 0U;
    ret = rtGetStreamOverflowSwitch(stream, &flags);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(flags, 0U);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_INFNAN);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtSetStreamOverflowSwitch(stream, 1U);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtGetStreamOverflowSwitch(stream, &flags);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(flags, 1U);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_SATURATION);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtSetStreamOverflowSwitch(stream, 1U);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    ret = rtGetStreamOverflowSwitch(stream, &flags);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);
    EXPECT_EQ(flags, 1U);

    ret = rtStreamDestroy(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, OverflowSwitchSetTask)
{
    rtError_t ret;
    rtModel_t model;

    Stream* stm = new Stream(dev_, 0);
    // std::unique_ptr<Stream> streamGuard(stm);
    stm->Setup();
    TaskInfo tsk = {};
    InitByStream(&tsk, stm);
    ret = OverflowSwitchSetTaskInit(&tsk, stm, 1U);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStarsSqe_t command = {};
    ToConstructSqe(&tsk, &command, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(ret, RT_ERROR_NONE);
    DeleteStream(stm);
}

TEST_F(StarsTaskTest, DataDumpLoadInfoTask)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo task = {};
    InitByStream(&task, stream);
    ClearLastDlogRecordLine();
    DataDumpLoadInfoTaskInit(&task, nullptr, 1, 1);
    EXPECT_TRUE(DlogRecordContains("length=1 bytes"));

    uint32_t errorcode = 10;
    SetResult(&task, (const uint32_t*)&errorcode, 1);
    DoCompleteSuccess(&task, 0);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&task, cqe);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ClearLastDlogRecordLine();
}

void DvppGrpCallbackFunc(rtDvppGrpRptInfo_t* report) { UNUSED(report); }

TEST_F(StarsTaskTest, DvppGrpTestFail)
{
    rtError_t ret;
    rtStream_t stream;
    rtDvppGrp_t grp = nullptr;

    ret = rtStreamCreateByGrp(&stream, 0, 0, grp);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtDvppWaitGroupReport(grp, nullptr, -1);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);

    ret = rtDvppGroupDestory(grp);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(StarsTaskTest, WriteValueTaskTest)
{
    cce::runtime::rtStarsCommonSqe_t vpcSqe = {};
    rtError_t ret;

    vpcSqe.sqeHeader.type = RT_STARS_SQE_TYPE_VPC;
    StarsLaunch((void*)&vpcSqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream_, 0);

    uint8_t value[WRITE_VALUE_SIZE_MAX_LEN] = {};
    rtStarsSqe_t cmd;
    uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream_->GetDvppRRTaskAddr()));

    rtStreamSynchronize(streamHandle_);

    TaskInfo* writeValueTask = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_WRITE_VALUE, ret);
    ret = WriteValueTaskInit(writeValueTask, addr, WRITE_VALUE_SIZE_32_BYTE, value, TASK_WR_CQE_NEVER);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, &cmd, TaskSqeInfo{0ULL, 0ULL});

    ret = WriteValueTaskInit(writeValueTask, addr, WRITE_VALUE_SIZE_32_BYTE, value, TASK_WR_CQE_DEFAULT);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, &cmd, TaskSqeInfo{0ULL, 0ULL});

    ret = WriteValueTaskInit(writeValueTask, addr, WRITE_VALUE_SIZE_32_BYTE, value, TASK_WR_CQE_ALWAYS);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ToConstructSqe(writeValueTask, &cmd, TaskSqeInfo{0ULL, 0ULL});

    (void)dev_->GetTaskFactory()->Recycle(writeValueTask);
}

TEST_F(StarsTaskTest, CaptureRecordExternalTaskBuildsWriteValuePtrSqe)
{
    RtStarsWriteValuePtrDst recordSlot = {};
    rtError_t ret = RT_ERROR_NONE;
    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL, ret);
    ASSERT_NE(task, nullptr);
    ASSERT_EQ(WriteValuePtrTaskInit(task, nullptr, &recordSlot, TASK_WR_CQE_DEFAULT), RT_ERROR_NONE);
    task->type = TS_TASK_TYPE_CAPTURE_RECORD_EXTERNAL;

    rtStarsSqe_t sqes[2] = {};
    ToConstructSqe(task, sqes, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqes[0].writeValuePtrSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqes[0].writeValuePtrSqe.ptr_mode, 1U);
    EXPECT_EQ(sqes[0].writeValuePtrSqe.va, 1U);
    EXPECT_EQ(sqes[0].writeValuePtrSqe.write_addr_low, static_cast<uint32_t>(RtPtrToValue(&recordSlot) & MASK_32_BIT));
    EXPECT_EQ(
        sqes[0].writeValuePtrSqe.write_addr_high,
        static_cast<uint32_t>((RtPtrToValue(&recordSlot) >> UINT32_BIT_NUM) & MASK_17_BIT));
    EXPECT_EQ(sqes[1].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqes[1].phSqe.task_type, TS_TASK_TYPE_NOP);

    (void)dev_->GetTaskFactory()->Recycle(task);
}

TEST_F(StarsTaskTest, NotifyIpcTaskHccsTest)
{
    TaskInfo ntyRecordTask = {};
    InitByStream(&ntyRecordTask, stream_);
    SingleBitNotifyRecordInfo single_bit_notify_info = {true, false, false, false, false, false, 1, 0, false};
    Notify* single_notify = new (std::nothrow) Notify(0, 0);
    rtError_t ret =
        NotifyRecordTaskInit(&ntyRecordTask, 0, 1, 1, &single_bit_notify_info, nullptr, single_notify, false);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver drv;
    TaskInfo* task = &ntyRecordTask;
    rtStarsSqe_t sqe = {};

    single_notify->srvId_ = 0U;
    int64_t topologyType = TOPOLOGY_HCCS;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetPairDevicesInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topologyType, sizeof(topologyType)))
        .will(returnValue(RT_ERROR_NONE));
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint64_t addr = (uint64_t)sqe.writeValueSqe.write_addr_high << 32 | sqe.writeValueSqe.write_addr_low;
    EXPECT_EQ(addr & RT_STARS_BASE_ADDR, RT_STARS_BASE_ADDR);
    delete single_notify;
}

TEST_F(StarsTaskTest, NotifyIpcTaskPixTest)
{
    TaskInfo ntyRecordTask = {};
    InitByStream(&ntyRecordTask, stream_);
    SingleBitNotifyRecordInfo single_bit_notify_info = {true, false, false, false, false, false, 1, 0, false};
    Notify* single_notify = new (std::nothrow) Notify(0, 0);
    rtError_t ret =
        NotifyRecordTaskInit(&ntyRecordTask, 0, 1, 1, &single_bit_notify_info, nullptr, single_notify, false);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver drv;
    TaskInfo* task = &ntyRecordTask;
    rtStarsSqe_t sqe = {};

    single_notify->srvId_ = 0U;
    int64_t topologyType = TOPOLOGY_PIX;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetPairDevicesInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topologyType, sizeof(topologyType)))
        .will(returnValue(RT_ERROR_NONE));
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint64_t addr = (uint64_t)sqe.writeValueSqe.write_addr_high << 32 | sqe.writeValueSqe.write_addr_low;
    EXPECT_EQ(addr & RT_STARS_PCIE_BASE_ADDR, RT_STARS_PCIE_BASE_ADDR);
    delete single_notify;
}

TEST_F(StarsTaskTest, NotifyIpcTaskErrTest)
{
    TaskInfo ntyRecordTask = {};
    InitByStream(&ntyRecordTask, stream_);
    SingleBitNotifyRecordInfo single_bit_notify_info = {true, false, false, false, false, false, 1, 0, false};
    Notify* single_notify = new (std::nothrow) Notify(0, 0);
    rtError_t ret =
        NotifyRecordTaskInit(&ntyRecordTask, 0, 1, 1, &single_bit_notify_info, nullptr, single_notify, false);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    NpuDriver drv;
    TaskInfo* task = &ntyRecordTask;
    rtStarsSqe_t sqe = {};

    single_notify->srvId_ = 0U;
    int64_t topologyType = TOPOLOGY_UB;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::GetPairDevicesInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topologyType, sizeof(topologyType)))
        .will(returnValue(RT_ERROR_NONE));
    ToConstructSqe(task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint64_t addr = (uint64_t)sqe.writeValueSqe.write_addr_high << 32 | sqe.writeValueSqe.write_addr_low;
    EXPECT_EQ(addr, 0);
    delete single_notify;
}

TEST_F(StarsTaskTest, NotifyIpcTaskErrTestDevid64)
{
    TaskInfo ntyRecordTask = {};
    InitByStream(&ntyRecordTask, stream_);
    SingleBitNotifyRecordInfo single_bit_notify_info = {true, false, false, false, false, false, 1, 0, false};
    Notify* single_notify = new (std::nothrow) Notify(0, 0);
    rtError_t ret =
        NotifyRecordTaskInit(&ntyRecordTask, 0, 1, 1, &single_bit_notify_info, nullptr, single_notify, false);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStarsSqe_t sqe = {};
    ToConstructSqe(&ntyRecordTask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    delete single_notify;
}

namespace {
constexpr uint32_t IPC_NOTIFY_ID = 17U;
constexpr uint32_t IPC_REMOTE_LOGICAL_ID = 1U;
constexpr uint32_t IPC_REMOTE_PHY_ID = 7U;
constexpr uint64_t IPC_NOTIFY_VA = 0x123456788000ULL;

rtError_t InitIpcSdmaTask(TaskInfo& task, Stream* stream, Notify& notify)
{
    notify.srvId_ = 1U;
    notify.isPod_ = true;
    notify.chipId_ = 0U;
    notify.dieId_ = 0U;

    InitByStream(&task, stream);

    SingleBitNotifyRecordInfo info = {};
    info.isIpc = true;
    info.isPod = true;
    info.lastLocalId = notify.GetLastLocalId();
    info.lastBaseAddr = notify.GetLastBaseAddr();
    info.lastIsPcie = notify.GetLastIsPcie();
    info.lastIsSdma = notify.GetLastIsSdma();

    return NotifyRecordTaskInit(
        &task, IPC_NOTIFY_ID, IPC_REMOTE_LOGICAL_ID, IPC_REMOTE_PHY_ID, &info, nullptr, &notify, false);
}
} // namespace

TEST_F(StarsTaskTest, NotifyIpcSdmaRecordAndCache)
{
    Notify notify(IPC_REMOTE_LOGICAL_ID, 0U);
    TaskInfo task = {};
    ASSERT_EQ(InitIpcSdmaTask(task, stream_, notify), RT_ERROR_NONE);

    NpuDriver driver;
    int64_t localServerId = 0;
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::GetDevInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&localServerId, sizeof(localServerId)))
        .will(returnValue(RT_ERROR_NONE));

    MOCKER(halResAddrMap)
        .expects(once())
        .will(invoke(
            +[](unsigned int devId, struct res_addr_info* info, unsigned long* va, unsigned int* len) -> drvError_t {
                EXPECT_EQ(devId, 0U);
                EXPECT_EQ(info->res_id, IPC_NOTIFY_ID);
                EXPECT_EQ(info->flag, TSDRV_FLAG_SHR_ID_SHADOW);
                EXPECT_EQ(info->rudevid, IPC_REMOTE_PHY_ID);
                *va = IPC_NOTIFY_VA;
                *len = sizeof(uint32_t);
                return DRV_ERROR_NONE;
            }));

    rtStarsSqe_t sqe = {};
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    // 校验任务类型、目标地址和写入值。
    EXPECT_EQ(sqe.memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    EXPECT_EQ(sqe.memcpyAsyncSqe.opcode, RT_STARS_MEMCPY_ASYNC_OP_KIND_MEMSET);
    EXPECT_EQ(
        (static_cast<uint64_t>(sqe.memcpyAsyncSqe.src_addr_high) << 32U) | sqe.memcpyAsyncSqe.src_addr_low,
        IPC_NOTIFY_VA);
    EXPECT_EQ(sqe.memcpyAsyncSqe.dst_addr_low, 1U);
    EXPECT_EQ(sqe.memcpyAsyncSqe.length, sizeof(uint32_t));

    EXPECT_EQ(notify.GetLastBaseAddr(), IPC_NOTIFY_VA);
    EXPECT_EQ(notify.GetLastLocalId(), dev_->Id_());
    EXPECT_TRUE(notify.GetLastIsSdma());

    // 再次 Record：上面的 once() 同时验证没有重复查询驱动。
    TaskInfo cachedTask = {};
    ASSERT_EQ(InitIpcSdmaTask(cachedTask, stream_, notify), RT_ERROR_NONE);
    sqe = {};
    ToConstructSqe(&cachedTask, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.memcpyAsyncSqe.header.type, RT_STARS_SQE_TYPE_SDMA);
    EXPECT_EQ(
        (static_cast<uint64_t>(sqe.memcpyAsyncSqe.src_addr_high) << 32U) | sqe.memcpyAsyncSqe.src_addr_low,
        IPC_NOTIFY_VA);
}

class NotifyIpcMapFallbackTest : public StarsTaskTest, public testing::WithParamInterface<drvError_t> {};

TEST_P(NotifyIpcMapFallbackTest, FallsBackToWriteValue)
{
    Notify notify(IPC_REMOTE_LOGICAL_ID, 0U);
    TaskInfo task = {};
    ASSERT_EQ(InitIpcSdmaTask(task, stream_, notify), RT_ERROR_NONE);

    NpuDriver driver;
    int64_t localServerId = 0;
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::GetDevInfo)
        .expects(exactly(2))
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&localServerId, sizeof(localServerId)))
        .will(returnValue(RT_ERROR_NONE));

    // 驱动不支持映射或映射成功但地址为 0 时，都回退到旧地址。
    unsigned long mappedAddr = 0UL;
    unsigned int len = sizeof(uint32_t);
    MOCKER(halResAddrMap)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&mappedAddr, sizeof(mappedAddr)), outBoundP(&len, sizeof(len)))
        .will(returnValue(GetParam()));

    rtStarsSqe_t sqe = {};
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    // 远端 server=1、chip=0、die=0 对应的旧地址。
    const uint64_t expectedAddr = RT_CROSS_NODE_BASE_ADDR_48T + RT_SERVER_ADDR_OFFSET_1T +
                                  RT_NOTIFY_ADDR_OFFSET_PER_DIE_1100000 +
                                  static_cast<uint64_t>(IPC_NOTIFY_ID) * STARS_NOTIFY_OFFSET;

    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(
        (static_cast<uint64_t>(sqe.writeValueSqe.write_addr_high) << 32U) | sqe.writeValueSqe.write_addr_low,
        expectedAddr);
    EXPECT_FALSE(notify.GetLastIsSdma());
    EXPECT_EQ(notify.GetLastBaseAddr(), expectedAddr);
    EXPECT_EQ(notify.GetLastLocalId(), dev_->Id_());
}

INSTANTIATE_TEST_SUITE_P(
    DriverResults, NotifyIpcMapFallbackTest, testing::Values(DRV_ERROR_NOT_SUPPORT, DRV_ERROR_NONE));

TEST_F(StarsTaskTest, InvalidatesSqeWithoutCaching)
{
    Notify notify(IPC_REMOTE_LOGICAL_ID, 0U);
    TaskInfo task = {};
    ASSERT_EQ(InitIpcSdmaTask(task, stream_, notify), RT_ERROR_NONE);

    NpuDriver driver;
    int64_t localServerId = 0;
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::GetDevInfo)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&localServerId, sizeof(localServerId)))
        .will(returnValue(RT_ERROR_NONE));

    unsigned long mappedAddr = static_cast<unsigned long>(IPC_NOTIFY_VA);
    unsigned int len = sizeof(uint32_t);
    MOCKER(halResAddrMap)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&mappedAddr, sizeof(mappedAddr)), outBoundP(&len, sizeof(len)))
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtStarsSqe_t sqe = {};
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    EXPECT_EQ(sqe.writeValueSqe.header.type, RT_STARS_SQE_TYPE_INVALID);
    EXPECT_EQ(notify.GetLastLocalId(), MAX_UINT32_NUM);
    EXPECT_EQ(notify.GetLastBaseAddr(), 0ULL);
    EXPECT_FALSE(notify.GetLastIsSdma());
}

TEST_F(StarsTaskTest, EventResetTask_DoCompleteSuccess)
{
    rtError_t ret;
    Stream* stream;
    rtStream_t streamHandle = nullptr;
    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);

    TaskInfo task = {};
    InitByStream(&task, stream);
    Event event(dev_, 0, ctx_);
    EventResetTaskInit(&task, &event, false, -1);

    uint32_t errorcode = 10;
    SetResult(&task, (const uint32_t*)&errorcode, 1);
    Complete(&task, 0);

    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&task, cqe);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, MemcpyAsyncTask_sdma_posion_error)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream_->GetDvppRRTaskAddr()));

    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MEMCPY, error);
    MemcpyAsyncTaskInitV1(task, nullptr, RT_MEMCPY_HOST_TO_DEVICE);
    task->errorCode = 0x221;
    task->mte_error = 0x221;
    ConstructPcieDmaSqe(task, &cmd);
    Complete(task, 0);

    task->errorCode = 0x220;
    task->mte_error = 0x220;
    ConstructPcieDmaSqe(task, &cmd);
    Complete(task, 0);

    task->errorCode = 0x217;
    task->mte_error = 0x217;
    ConstructPcieDmaSqe(task, &cmd);
    Complete(task, 0);

    rtError_t ret;
    ret = dev_->GetTaskFactory()->Recycle(task);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, MemcpyAsyncTask_ConstructPcieDmaSqe)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream_->GetDvppRRTaskAddr()));

    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MEMCPY, error);
    MemcpyAsyncTaskInitV1(task, nullptr, RT_MEMCPY_HOST_TO_DEVICE);
    ConstructPcieDmaSqe(task, &cmd);

    Complete(task, 0);
    rtError_t ret;
    ret = dev_->GetTaskFactory()->Recycle(task);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, MemcpyAsyncTask_ConstructPcieDmaSqe_2)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream_->GetDvppRRTaskAddr()));

    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MEMCPY, error);
    MemcpyAsyncTaskInitV1(task, nullptr, RT_MEMCPY_HOST_TO_DEVICE);
    task->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = true;

    ConstructPcieDmaSqe(task, &cmd);
    Complete(task, 0);
    rtError_t ret;
    ret = dev_->GetTaskFactory()->Recycle(task);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, MemcpyAsyncTask_ConstructPcieDmaSqe_3)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    uint64_t addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream_->GetDvppRRTaskAddr()));

    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_MEMCPY, error);
    MemcpyAsyncD2HTaskInit(task, nullptr, 40U, 2U, 3U);
    task->u.memcpyAsyncTaskInfo.dmaKernelConvertFlag = false;
    task->u.memcpyAsyncTaskInfo.dsaSqeUpdateFlag = true;

    ConstructPcieDmaSqe(task, &cmd);
    Complete(task, 0);
    rtError_t ret;
    ret = dev_->GetTaskFactory()->Recycle(task);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, stars_label_switch_by_index)
{
    rtStream_t stream = NULL;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtLabel_t label;
    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, stream, 0);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label, model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TaskInfo task = {};

    uint64_t ptr = 0;
    uint32_t max = 1;
    uint32_t labelInfoPtr[16] = {0};
    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    rtStarsSqe_t sqe;
    InitByStream(&task, streamObj);
    error = StreamLabelSwitchByIndexTaskInit(&task, (void*)&ptr, max, (void*)labelInfoPtr);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    error = rtLabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);
    TaskUnInitProc(&task);
    error = rtModelUnbindStream(model, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    streamObj->SetModel(nullptr);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rt_ut::UnwrapOrNull<Model>(model)->ModelRemoveStream(streamObj);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, stars_wait_env)
{
    TaskInfo task = {};
    TaskInfo waittask = {};
    rtError_t error;
    rtStream_t stream = NULL;
    Event evt;
    uint32_t event_id = 0;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* streamObj = rt_ut::UnwrapOrNull<Stream>(stream);
    rtStarsSqe_t sqe;
    InitByStream(&task, streamObj);
    NotifyWaitTaskInit(&task, 0, 0, nullptr, nullptr, false);
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});

    InitByStream(&waittask, streamObj);
    EventWaitTaskInit(&waittask, &evt, event_id, 0, 0);
    ToConstructSqe(&waittask, &sqe, TaskSqeInfo{0ULL, 0ULL});
    waittask.u.eventWaitTaskInfo.event->DeleteWaitFromMap(&waittask);

    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DsaErrorProc)
{
    cce::runtime::rtStarsCommonSqe_t sqe = {};
    rtStarsDsaSqe_t* dsaSqe = (rtStarsDsaSqe_t*)&sqe;
    dsaSqe->sqeHeader.type = RT_STARS_SQE_TYPE_DSA;
    dsaSqe->paramAddrValBitmap = 0x1f;
    TaskInfo task = {};
    InitByStream(&task, stream_);
    StarsCommonTaskInit(&task, sqe, 0U);
    EXPECT_EQ(task.type, TS_TASK_TYPE_STARS_COMMON);
    PrintErrorInfo(&task, dev_->Id_());
}

TEST_F(StarsTaskTest, DsaFftsplusErrorProc)
{
    rtFftsPlusTaskErrInfo_t errInfo = {};
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {};
    rtStarsDsaSqe_t* dsa_sqe = (rtStarsDsaSqe_t*)&errInfo.dsaSqe;
    dsa_sqe->sqeHeader.type = RT_STARS_SQE_TYPE_DSA;
    dsa_sqe->paramAddrValBitmap = 0x1f;
    TaskInfo task = {};
    rtFftsPlusSqe_t fftsSqe = {};
    fftsPlusTaskInfo.fftsPlusSqe = &fftsSqe;

    MOCKER(FillFftsPlusSqe).stubs().will(returnValue(RT_ERROR_NONE));

    InitByStream(&task, stream_);
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(task.type, TS_TASK_TYPE_FFTS_PLUS);
    PrintDsaErrorInfoForFftsPlusTask(&task, errInfo, dev_->Id_());
}

TEST_F(StarsTaskTest, FftsPlusTaskInitTest)
{
    rtError_t error;
    rtFftsPlusTaskErrInfo_t errInfo = {};
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {};
    rtStarsDsaSqe_t* dsa_sqe = (rtStarsDsaSqe_t*)&errInfo.dsaSqe;
    dsa_sqe->sqeHeader.type = RT_STARS_SQE_TYPE_DSA;
    dsa_sqe->paramAddrValBitmap = 0x1f;
    TaskInfo task = {};
    rtFftsPlusSqe_t fftsSqe = {};
    fftsPlusTaskInfo.fftsPlusSqe = &fftsSqe;

    MOCKER(FillFftsPlusSqe).stubs().will(returnValue(RT_ERROR_NONE));

    InitByStream(&task, stream_);
    error = FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    std::vector<uint8_t> descBuf(CONTEXT_LEN, 0U);
    auto* const ctx = reinterpret_cast<rtFftsPlusComCtx_t*>(descBuf.data());
    ctx->contextType = RT_CTX_TYPE_AICORE;
    fftsPlusTaskInfo.descBuf = descBuf.data();
    fftsPlusTaskInfo.descBufLen = descBuf.size();
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    error = FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ctx->contextType = RT_CTX_TYPE_DSA;
    error = FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(StarsTaskTest, FftsPlusRejectsTruncatedHostContext)
{
    uint8_t descriptor[CONTEXT_LEN - 1U] = {};
    rtFftsPlusSqe_t sqe = {};
    rtFftsPlusTaskInfo_t info = {};
    info.fftsPlusSqe = &sqe;
    info.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;
    info.descBuf = descriptor;
    info.descBufLen = sizeof(descriptor);
    TaskInfo task = {};
    InitByStream(&task, stream_);

    ClearLastDlogRecordLine();
    EXPECT_EQ(FftsPlusTaskInit(&task, &info, 0U), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(DlogRecordContains(
        "desc_buf_len=" + std::to_string(sizeof(descriptor)) + ", expected multiple of CONTEXT_LEN(" +
        std::to_string(CONTEXT_LEN) + ")."));
}

TEST_F(StarsTaskTest, FftsPlusIgnoresNullErrorRecord)
{
    std::vector<rtFftsPlusTaskErrInfo_t> records;
    TaskInfo task = {};
    task.u.fftsPlusTask.errInfo = &records;

    ClearLastDlogRecordLine();
    PushBackErrInfoForFftsPlusTask(&task, nullptr, sizeof(rtFftsPlusTaskErrInfo_t));
    EXPECT_TRUE(records.empty());
    EXPECT_TRUE(DlogRecordContains("errInfo is null."));
}

class FftsPlusLogTest : public StarsTaskTest, public WithParamInterface<bool> {};

TEST_P(FftsPlusLogTest, LogsHandleOnlyWithDebugEnabled)
{
    H2DCopyMgr allocator(dev_, COPY_POLICY_DEFAULT);
    Handle handle = {};
    handle.freeArgs = true;
    handle.argsAlloc = &allocator;
    std::vector<void*> handles = {&handle};
    TaskInfo task = {};
    InitByStream(&task, stream_);
    task.u.fftsPlusTask.argsHandleInfoPtr = &handles;
    MOCKER_CPP(&Stream::AllocTask).stubs().will(returnValue(&task));
    MOCKER(FftsPlusTaskInit).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));

    const rtFftsPlusTaskInfo_t info = {};
    const FftsPlusLaunchParams params = {&info, 0U};
    MOCKER(CheckLogLevel).defaults().will(returnValue(1));
    MOCKER(CheckLogLevel)
        .stubs()
        .with(eq(static_cast<int>(RUNTIME)), eq(static_cast<int>(DLOG_DEBUG)))
        .will(returnValue(static_cast<int>(GetParam())));
    const auto previousCount = stream_->fftsMemFreeCnt;
    ClearLastDlogRecordLine();
    EXPECT_EQ(FftsPlusLaunchHandler(stream_, &params), RT_ERROR_NONE);
    EXPECT_EQ(stream_->fftsMemFreeCnt, previousCount + 1U);
    EXPECT_EQ(DlogRecordContains("HandleInfoPtr="), GetParam());
}

TEST_P(FftsPlusLogTest, DumpsHostContextOnlyWithInfoEnabled)
{
    uint32_t descriptor[CONTEXT_LEN / sizeof(uint32_t)] = {};
    descriptor[31] = 0x1234U;
    rtFftsPlusSqe_t sqe = {};
    rtFftsPlusTaskInfo_t info = {};
    info.fftsPlusSqe = &sqe;
    info.descAddrType = RT_FFTS_PLUS_CTX_DESC_ADDR_TYPE_HOST;
    info.descBuf = descriptor;
    info.descBufLen = sizeof(descriptor);
    TaskInfo task = {};
    InitByStream(&task, stream_);

    MOCKER(CheckLogLevel).defaults().will(returnValue(0));
    MOCKER(CheckLogLevel)
        .stubs()
        .with(eq(static_cast<int>(RUNTIME)), eq(static_cast<int>(DLOG_INFO)))
        .will(returnValue(static_cast<int>(GetParam())));
    ClearLastDlogRecordLine();
    EXPECT_EQ(FftsPlusTaskInit(&task, &info, 0U), RT_ERROR_NONE);
    EXPECT_EQ(DlogRecordContains("descAlignBuf="), GetParam());
    EXPECT_EQ(
        DlogRecordContains("FftsPlusTask-begin-context,descBufLen_=" + std::to_string(sizeof(descriptor))), GetParam());
    EXPECT_EQ(DlogRecordContains("FftsPlusTask-The 0 context:"), GetParam());
    EXPECT_EQ(DlogRecordContains("FftsPlusTask-The 0 context-buf[31]=0x00001234."), GetParam());
    EXPECT_EQ(DlogRecordContains("FftsPlusTask-end-context"), GetParam());
    FftsPlusTaskUnInit(&task);
}

INSTANTIATE_TEST_SUITE_P(LogEnabled, FftsPlusLogTest, Bool());

TEST_F(StarsTaskTest, FillFftsPlusSqeTest)
{
    TaskInfo task = {};
    stream_->context_ = ctx_;
    InitByStream(&task, stream_);
    FftsPlusTaskInfo* fftsPlusTask = &task.u.fftsPlusTask;
    fftsPlusTask->fftsSqe.subType = RT_STARS_FFTSPLUS_HCCL_WITHOUT_AICAIV_FLAG;
    std::vector<cce::runtime::rtFftsPlusTaskErrInfo_t>* ss = new std::vector<rtFftsPlusTaskErrInfo_t>();
    fftsPlusTask->errInfo = ss;

    MOCKER_CPP_VIRTUAL(dev_, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    uint16_t timeout = 180;
    fftsPlusTask->fftsSqe.timeout = timeout;
    FillFftsPlusSqe(&task, NULL);
    EXPECT_EQ(fftsPlusTask->fftsSqe.timeout, timeout);

    // 0转换为1770
    timeout = 0U;
    fftsPlusTask->fftsSqe.timeout = timeout;
    FillFftsPlusSqe(&task, NULL);
    EXPECT_EQ(fftsPlusTask->fftsSqe.timeout, RT_STARS_DEFAULT_HCCL_FFTSPLUS_TIMEOUT);

    // 65535转换为0
    timeout = 65535U;
    fftsPlusTask->fftsSqe.timeout = timeout;
    FillFftsPlusSqe(&task, NULL);
    EXPECT_EQ(fftsPlusTask->fftsSqe.timeout, 0U);
    delete ss;
}

TEST_F(StarsTaskTest, StarsVersionTask)
{
    rtError_t ret;

    TaskInfo starsVersionTask = {};
    InitByStream(&starsVersionTask, stream_);
    ret = StarsVersionTaskInit(&starsVersionTask);
    starsVersionTask.type = TS_TASK_TYPE_GET_STARS_VERSION;
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStarsSqe_t command = {};
    ToConstructSqe(&starsVersionTask, &command, TaskSqeInfo{0ULL, 0ULL});

    RtStarsPhSqe* const sqe = &(command.phSqe);

    EXPECT_EQ(sqe->type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(sqe->pre_p, 1U);
    EXPECT_EQ(sqe->task_type, TS_TASK_TYPE_GET_STARS_VERSION);

    rtCqReport_t logicCq = {0};
    logicCq.errorCode = 16;
    logicCq.sqeType = 3;

    SetStarsResultForStarsVersionTask(&starsVersionTask, logicCq);
    EXPECT_EQ(starsVersionTask.errorCode, 16);

    DoCompleteSuccessForStarsVersionTask(&starsVersionTask, 0);
}

TEST_F(StarsTaskTest, HCCLFftsPlusTaskInitTest)
{
    rtFftsPlusSqe_t fftsSqe = {{0}, 0};
    fftsSqe.subType = 90;
    fftsSqe.timeout = 151;
    void* descBuf = malloc(256);
    uint32_t descBufLen = 256;
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {&fftsSqe, descBuf, descBufLen, {NULL, NULL, 0, 0}};
    TaskInfo task = {};

    rtStream_t stm;
    Stream* stream = nullptr;
    dev_->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_FFTSPLUS_TIMEOUT);
    rtStreamCreate(&stm, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(stm);

    InitByStream(&task, stream);

    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    std::vector<cce::runtime::rtFftsPlusTaskErrInfo_t>* ss = new std::vector<rtFftsPlusTaskErrInfo_t>();
    task.stream->SetBindFlag(false);
    task.u.fftsPlusTask.errInfo = ss;
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(task.type, TS_TASK_TYPE_FFTS_PLUS);
    rtStreamDestroy(stm);
    dev_->SetTschVersion(0);
    free((void*)fftsPlusTaskInfo.descBuf);
    stream = nullptr;
    delete ss;
}
TEST_F(StarsTaskTest, HCCLFftsPlusTaskInitTest2)
{
    rtFftsPlusSqe_t fftsSqe = {{0}, 0};
    rtStarsSqe_t cmd;
    fftsSqe.subType = 90;
    void* descBuf = malloc(256);
    uint32_t descBufLen = 256;
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {&fftsSqe, descBuf, descBufLen, {NULL, NULL, 0, 0}};
    TaskInfo task = {};
    rtStream_t stm;
    Stream* stream = nullptr;
    dev_->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_FFTSPLUS_TASKID_SAME_FIX);
    rtStreamCreate(&stm, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(stm);
    InitByStream(&task, stream);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    std::vector<cce::runtime::rtFftsPlusTaskErrInfo_t>* ss = new std::vector<rtFftsPlusTaskErrInfo_t>();
    task.u.fftsPlusTask.errInfo = ss;
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(task.type, TS_TASK_TYPE_FFTS_PLUS);
    ToConstructSqe(&task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    stream->hcclIndex_ = 0xFFFFU;
    ToConstructSqe(&task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    MOCKER_CPP_VIRTUAL(dev_, &Device::AllocHcclIndex).stubs().will(returnValue(false));
    stream->hcclIndex_ = 0xFFFFU;
    ToConstructSqe(&task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    fftsSqe.subType = 0U;
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(task.type, TS_TASK_TYPE_FFTS_PLUS);
    ToConstructSqe(&task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    stream->hcclIndex_ = 0x0U;
    rtStreamDestroy(stm);
    dev_->FreeHcclIndex(0);
    dev_->SetTschVersion(0);
    free((void*)fftsPlusTaskInfo.descBuf);
    stream = nullptr;
    delete ss;
}

TEST_F(StarsTaskTest, SameTaskIdForAll)
{
    rtFftsPlusSqe_t fftsSqe = {{0}, 0};
    rtStarsSqe_t cmd;
    fftsSqe.subType = 90;
    void* descBuf = malloc(256);
    uint32_t descBufLen = 256;
    rtFftsPlusTaskInfo_t fftsPlusTaskInfo = {&fftsSqe, descBuf, descBufLen, {NULL, NULL, 0, 0}};
    TaskInfo task = {};
    rtStream_t stm;
    Stream* stream = nullptr;
    dev_->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_TASK_SAME_FOR_ALL);
    rtStreamCreate(&stm, 0);
    stream = rt_ut::UnwrapOrNull<Stream>(stm);
    InitByStream(&task, stream);
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::DevMemAllocWithBackupFlag).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(dev_->Driver_(), &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));
    std::vector<cce::runtime::rtFftsPlusTaskErrInfo_t>* ss = new std::vector<rtFftsPlusTaskErrInfo_t>();
    task.u.fftsPlusTask.errInfo = ss;
    FftsPlusTaskInit(&task, &fftsPlusTaskInfo, 0);
    EXPECT_EQ(task.type, TS_TASK_TYPE_FFTS_PLUS);
    ToConstructSqe(&task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    rtStreamDestroy(stm);
    dev_->SetTschVersion(0);
    free((void*)fftsPlusTaskInfo.descBuf);
    stream = nullptr;
    delete ss;
}

TEST_F(StarsTaskTest, TransExeTimeoutCfgToKernelCredit_Test)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = rtInstance->GetSocVersion();
    rtInstance->SetSocVersion("AS31XM1X");
    RtTimeoutConfig originTimeout;
    originTimeout.isCfgOpExcTaskTimeout = Runtime::Instance()->timeoutConfig_.isCfgOpExcTaskTimeout;
    originTimeout.opExcTaskTimeout = Runtime::Instance()->timeoutConfig_.opExcTaskTimeout;
    originTimeout.isOpTimeoutMs = Runtime::Instance()->timeoutConfig_.isOpTimeoutMs;

    rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = true;
    rtInstance->timeoutConfig_.opExcTaskTimeout = 10;
    GetAicoreKernelCredit(0);
    uint16_t kernelCredit = GetAicoreKernelCredit(UINT64_MAX); // never timeout
    EXPECT_EQ(kernelCredit, RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);

    rtInstance->timeoutConfig_.opExcTaskTimeout = 0UL;
    rtInstance->timeoutConfig_.isOpTimeoutMs = false;
    kernelCredit = GetAicoreKernelCredit(0UL); // max timeout
    EXPECT_EQ(kernelCredit, RT_STARS_MAX_KERNEL_CREDIT);

    rtInstance->timeoutConfig_.isOpTimeoutMs = true;
    kernelCredit = GetAicoreKernelCredit(0UL); // never timeout
    EXPECT_EQ(kernelCredit, RT_STARS_NEVER_TIMEOUT_KERNEL_CREDIT);

    rtInstance->SetSocVersion(socVersion);
    Runtime::Instance()->timeoutConfig_.isCfgOpExcTaskTimeout = originTimeout.isCfgOpExcTaskTimeout;
    Runtime::Instance()->timeoutConfig_.opExcTaskTimeout = originTimeout.opExcTaskTimeout;
    Runtime::Instance()->timeoutConfig_.isOpTimeoutMs = originTimeout.isOpTimeoutMs;
}

TEST_F(StarsTaskTest, streamclear_ConstructSqe)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    TaskInfo rtCommonCmdTask = {0};
    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_COMMON_CMD, error);
    CommonCmdTaskInfo cmdInfo;
    cmdInfo.streamId = 1;
    cmdInfo.step = RT_STREAM_STOP;
    CommonCmdTaskInit(task, PhCmdType::CMD_STREAM_CLEAR, &cmdInfo);
    EXPECT_EQ(task->type, TS_TASK_TYPE_COMMON_CMD);
    ToConstructSqe(task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    Complete(task, 0);
    (void)dev_->GetTaskFactory()->Recycle(task);
}

TEST_F(StarsTaskTest, notifyreset_ConstructSqe)
{
    rtError_t error = RT_ERROR_NONE;
    rtStarsSqe_t cmd;
    TaskInfo rtCommonCmdTask = {0};
    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_COMMON_CMD, error);
    CommonCmdTaskInfo cmdInfo;
    cmdInfo.notifyId = 1;
    CommonCmdTaskInit(task, PhCmdType::CMD_NOTIFY_RESET, &cmdInfo);
    EXPECT_EQ(task->type, TS_TASK_TYPE_COMMON_CMD);
    ToConstructSqe(task, &cmd, TaskSqeInfo{0ULL, 0ULL});
    Complete(task, 0);
    (void)dev_->GetTaskFactory()->Recycle(task);
}

TEST_F(StarsTaskTest, hcclIndexAlloc)
{
    Device* device = new RawDevice(0);
    device->Init();
    uint16_t hcclIndex = UINT16_MAX;
    uint16_t stmid = 0;
    bool result;
    device->FreeHcclIndex(1);
    result = device->AllocHcclIndex(hcclIndex, stmid);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 0);
    result = device->AllocHcclIndex(hcclIndex, stmid + 1);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 1);
    result = device->AllocHcclIndex(hcclIndex, stmid + 2);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 2);
    result = device->AllocHcclIndex(hcclIndex, stmid + 3);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 3);
    result = device->AllocHcclIndex(hcclIndex, stmid + 4);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 4);
    result = device->AllocHcclIndex(hcclIndex, stmid + 5);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 5);
    result = device->AllocHcclIndex(hcclIndex, stmid + 6);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 6);
    result = device->AllocHcclIndex(hcclIndex, stmid + 7);
    EXPECT_EQ(result, true);
    EXPECT_EQ(hcclIndex, 7);
    result = device->AllocHcclIndex(hcclIndex, stmid + 8);
    EXPECT_EQ(result, false);
    const ut::ScopedLogLevel logLevel(static_cast<int>(RUNTIME), DLOG_ERROR);
    ClearLastDlogRecordLine();
    device->PrintExceedLimitHcclStream();
    EXPECT_TRUE(DlogRecordContains("hccl streams greater than 8!, no index stream_id=8"));
    for (uint16_t index = 0U; index < MAX_HCCL_STREAM_NUM; ++index) {
        EXPECT_TRUE(DlogRecordContains("index=" + std::to_string(index) + ", Hccl stream_id=" + std::to_string(index)));
    }

    ClearLastDlogRecordLine();
    device->PrintExceedLimitHcclStream();
    EXPECT_FALSE(DlogRecordContains("hccl streams greater than"));
    EXPECT_FALSE(DlogRecordContains("Hccl stream_id="));

    EXPECT_FALSE(device->AllocHcclIndex(hcclIndex, stmid + 9));
    device->PrintExceedLimitHcclStream();
    EXPECT_TRUE(DlogRecordContains("hccl streams greater than 8!, no index stream_id=9"));

    EXPECT_FALSE(device->AllocHcclIndex(hcclIndex, stmid + 8));
    device->FreeHcclIndex(stmid + 8);
    device->FreeHcclIndex(stmid + 7);
    ClearLastDlogRecordLine();
    device->PrintExceedLimitHcclStream();
    EXPECT_TRUE(DlogRecordContains("hccl streams greater than 8!, no index stream_id=8"));
    EXPECT_TRUE(DlogRecordContains("index=6, Hccl stream_id=6"));
    EXPECT_FALSE(DlogRecordContains("index=7, Hccl stream_id="));

    ClearLastDlogRecordLine();
    device->PrintExceedLimitHcclStream();
    EXPECT_FALSE(DlogRecordContains("hccl streams greater than"));
    EXPECT_FALSE(DlogRecordContains("Hccl stream_id="));
    device->FreeHcclIndex(stmid + 6);
    device->FreeHcclIndex(stmid + 5);
    device->FreeHcclIndex(stmid + 4);
    device->FreeHcclIndex(stmid + 3);
    device->FreeHcclIndex(stmid + 2);
    device->FreeHcclIndex(stmid + 1);
    delete device;
}

TEST_F(StarsTaskTest, IsCapturedTask)
{
    rtError_t error = RT_ERROR_NONE;
    TaskInfo* task = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_KERNEL_AICORE, error);
    EXPECT_EQ(IsCapturedTask(stream_, task), false);
    (void)dev_->GetTaskFactory()->Recycle(task);
}

TEST_F(StarsTaskTest, DoCompleteStarsModelExcuteError)
{
    Model* model;
    Stream* stream;
    rtModel_t modelHandle = nullptr;
    rtStream_t streamHandle = nullptr;

    rtError_t ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);

    TaskInfo task = {};
    InitByStream(&task, stream);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);

    execTask.errorCode = TS_ERROR_AICORE_MTE_ERROR;
    execTask.mte_error = TS_ERROR_AICORE_MTE_ERROR;
    MOCKER(GetRealReportFaultTaskForModelExecuteTask).stubs().will(returnValue(&execTask));
    Complete(&execTask, 0);

    GlobalMockObject::verify();

    execTask.errorCode = TS_ERROR_AICORE_MTE_ERROR;
    execTask.mte_error = 0xFFFF;
    MOCKER(GetRealReportFaultTaskForModelExecuteTask).stubs().will(returnValue(&execTask));
    Complete(&execTask, 0);

    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, DoCompleteStarsError_1)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtError_t ret;
    Model* model;
    rtModel_t modelHandle = nullptr;
    Stream* stream;
    Notify* notify;
    rtStream_t streamHandle = nullptr;
    rtNotify_t notifyHandle = nullptr;

    ret = rtStreamCreate(&streamHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stream = rt_ut::UnwrapOrNull<Stream>(streamHandle);
    ret = rtModelCreate(&modelHandle, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    model = rt_ut::UnwrapOrNull<Model>(modelHandle);
    ret = rtNotifyCreate(0, &notifyHandle);

    EXPECT_EQ(ret, RT_ERROR_NONE);
    notify = rt_ut::UnwrapOrNull<Notify>(notifyHandle);
    notify->SetEndGraphModel(model);

    TaskInfo task = {};
    InitByStream(&task, stream);

    ret = EndGraphNotifyWaitTaskInit(&task, 0, 0, notify);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    rtStarsSqe_t sqe;
    ToConstructSqe(&task, &sqe, TaskSqeInfo{0ULL, 0ULL});
    uint32_t errorcode = 10;

    rtCqReport_t wait_cqe = {};
    wait_cqe.errorType = 1U;
    wait_cqe.errorCode = 1U;

    TaskInfo* errTask = dev_->GetTaskFactory()->Alloc(stream_, TS_TASK_TYPE_KERNEL_AICORE, ret);
    dev_->GetTaskFactory()->SetSerialId(stream_, errTask);
    Kernel* kernel2 = CreateTestKernel(RT_KERNEL_ATTR_TYPE_AICORE);
    AicTaskInit(errTask, kernel2, kernel2->GetKernelAttrType(), 1, nullptr);
    delete kernel2;
    EXPECT_EQ(errTask->type, TS_TASK_TYPE_KERNEL_AICORE);

    rtStarsCqeSwStatus_t sw_status;
    sw_status.modelExec.streamId = errTask->stream->Id_();
    sw_status.modelExec.taskId = errTask->id;
    GetRealReportFaultTask(&task, static_cast<const void*>(&sw_status));
    (void)dev_->GetTaskFactory()->Recycle(errTask);
    SetStarsResult(&task, wait_cqe);
    Complete(&task, 0);

    TaskInfo execTask = {};
    execTask.stream = stream;
    ModelExecuteTaskInit(&execTask, model, 0, 0);
    rtCqReport_t cqe = {};
    cqe.errorType = 1U;
    SetStarsResult(&execTask, cqe);

    ret = rtNotifyDestroy(notifyHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamDestroy(streamHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtModelDestroy(modelHandle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(StarsTaskTest, SQE_SET_SchedMode)
{
    TaskInfo taskInfo{};
    AicTaskInfo aicTaskInfo;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("f1", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);
    TaskCfg taskcfg = {};
    k1->SetMixType(NO_MIX);

    taskInfo.u.aicTaskInfo = aicTaskInfo;
    taskInfo.u.aicTaskInfo.kernel = k1;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;

    rtStarsSqe_t sqe;
    RtFftsPlusKernelSqe fftsPlusKernelSqe;
    sqe.fftsPlusKernelSqe = fftsPlusKernelSqe;

    rtStream_t stream = NULL;
    auto error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);

    // 优先级配置校验1
    k1->SetSchedMode(RT_SCHEM_MODE_BATCH);
    taskcfg.isBaseValid = 1;
    taskcfg.base.schemMode = RT_SCHEM_MODE_NORMAL;
    AicTaskInit(&taskInfo, k1, k1->GetKernelAttrType(), 1, &taskcfg, false);
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.fftsPlusKernelSqe.schem, RT_SCHEM_MODE_NORMAL);

    // 优先级配置校验2
    k1->SetSchedMode(RT_SCHEM_MODE_BATCH);
    AicTaskInit(&taskInfo, k1, k1->GetKernelAttrType(), 1, nullptr, false);
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});
    EXPECT_EQ(sqe.fftsPlusKernelSqe.schem, RT_SCHEM_MODE_BATCH);

    rtStreamDestroy(stream);
    delete k1;
}

TEST_F(StarsTaskTest, SchedMode_CheckBlockDim)
{
    TaskInfo taskInfo{};
    AicTaskInfo aicTaskInfo;
    PlainProgram stubProg(RT_KERNEL_ATTR_TYPE_AICPU);
    Program* program = &stubProg;
    int32_t fun1;
    Kernel* k1 = new Kernel("f1", 0ULL, program, RT_KERNEL_ATTR_TYPE_AICPU, 10);

    k1->SetMixType(NO_MIX);
    k1->SetSchedMode(RT_SCHEM_MODE_BATCH);

    taskInfo.u.aicTaskInfo = aicTaskInfo;
    taskInfo.u.aicTaskInfo.kernel = k1;
    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    taskInfo.u.aicTaskInfo.schemMode = RT_SCHEM_MODE_END;

    rtStarsSqe_t sqe;
    RtFftsPlusKernelSqe fftsPlusKernelSqe;
    sqe.fftsPlusKernelSqe = fftsPlusKernelSqe;

    rtStream_t stream = NULL;
    auto error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    taskInfo.stream = rt_ut::UnwrapOrNull<Stream>(stream);

    // blockDim校验
    taskInfo.u.aicTaskInfo.comm.dim = 10;
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    // sqeType
    k1->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    k1->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    k1->SetKernelAttrType(static_cast<rtKernelAttrType>(static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)));
    ConstructAicAivSqeForDavinciTask(&taskInfo, &sqe, TaskSqeInfo{0ULL, 0ULL});

    rtFftsPlusMixAicAivCtx_t fftsCtx;
    fftsCtx.contextType = RT_CTX_TYPE_MIX_AIC;
    uint32_t minStackSize = 0;
    taskInfo.u.aicTaskInfo.kernel->SetMixType(MIX_AIC);
    FillFftsAicAivCtxForDavinciTask(&taskInfo, &fftsCtx, minStackSize);

    taskInfo.u.aicTaskInfo.kernel->SetMixType(MIX_AIV);
    FillFftsAicAivCtxForDavinciTask(&taskInfo, &fftsCtx, minStackSize);

    taskInfo.u.aicTaskInfo.kernel->SetMixType(NO_MIX);
    FillFftsAicAivCtxForDavinciTask(&taskInfo, &fftsCtx, minStackSize);

    rtCommand_t command{};

    taskInfo.type = TS_TASK_TYPE_KERNEL_AICORE;
    ToCommandBodyForAicAivTask(&taskInfo, &command);

    taskInfo.type = TS_TASK_TYPE_KERNEL_AIVEC;
    ToCommandBodyForAicAivTask(&taskInfo, &command);

    taskInfo.type = TS_TASK_TYPE_KERNEL_MIX_AIC;
    ToCommandBodyForAicAivTask(&taskInfo, &command);

    rtStreamDestroy(stream);
    delete k1;
}

TEST_F(StarsTaskTest, ShowDavinciTaskMixDebug_LogsContextWhenDebugEnabled)
{
    const ut::ScopedLogLevel enableLogging(1);
    const ScopedMixLogRecords logRecords;
    rtFftsPlusMixAicAivCtx_t context = {};
    context.nonTailAicTaskStartPcL = 0x12345678U;

    ShowDavinciTaskMixDebug(&context);

    EXPECT_TRUE(DlogRecordContains("The DavinciTask Mix context-buf:"));
    EXPECT_TRUE(DlogRecordContains("0x12345678"));
}

TEST_F(StarsTaskTest, ShowDavinciTaskMixDebug_SkipsContextWhenDebugDisabled)
{
    const ut::ScopedLogLevel infoLogging(static_cast<int>(RUNTIME), DLOG_INFO);
    EXPECT_EQ(CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_INFO), 1);
    EXPECT_EQ(CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_DEBUG), 0);
    const ScopedMixLogRecords logRecords;
    rtFftsPlusMixAicAivCtx_t context = {};

    ShowDavinciTaskMixDebug(&context);

    EXPECT_FALSE(DlogRecordContains("The DavinciTask Mix context-buf:"));
}

TEST_F(StarsTaskTest, FillFftsAicAivCtx_InvalidMixTypeLogsValueAndPreservesOtherFields)
{
    const ut::ScopedLogLevel enableLogging(1);
    const ScopedMixLogRecords logRecords;
    Kernel kernel("invalid_mix", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetMixType(0xFEU);
    TaskInfo task = {};
    task.stream = stream_;
    task.id = 37U;
    task.u.aicTaskInfo.kernel = &kernel;
    rtFftsPlusMixAicAivCtx_t context = {};
    context.contextType = RT_CTX_TYPE_MIX_AIV;
    context.successorNum = 3U;
    context.successorList[0] = 11U;
    context.threadDim = 5U;
    context.aicTaskParamPtrL = 0x87654321U;
    context.pmg = 2U;
    context.partId = 17U;
    context.qos = 9U;
    uint32_t minStackSize = 0U;

    FillFftsAicAivCtxForDavinciTask(&task, &context, minStackSize);

#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("Invalid mixType=UNKNOWN(254)"));
#else
    EXPECT_TRUE(DlogRecordContains("Invalid mixType=254"));
#endif
    const std::string supported = "supported types={MIX_AIC(" + std::to_string(MIX_AIC) + "), MIX_AIV(" +
                                  std::to_string(MIX_AIV) + "), MIX_AIC_AIV_MAIN_AIC(" +
                                  std::to_string(MIX_AIC_AIV_MAIN_AIC) + "), MIX_AIC_AIV_MAIN_AIV(" +
                                  std::to_string(MIX_AIC_AIV_MAIN_AIV) + ")}";
    EXPECT_TRUE(DlogRecordContains(supported));
    EXPECT_TRUE(DlogRecordContains("device_id=" + std::to_string(dev_->Id_())));
    EXPECT_TRUE(DlogRecordContains("stream_id=" + std::to_string(stream_->Id_())));
    EXPECT_TRUE(DlogRecordContains("task_id=37"));
    EXPECT_EQ(context.contextType, RT_CTX_TYPE_MIX_AIV);
    EXPECT_EQ(context.successorNum, 3U);
    EXPECT_EQ(context.successorList[0], 11U);
    EXPECT_EQ(context.threadDim, 5U);
    EXPECT_EQ(context.aicTaskParamPtrL, 0x87654321U);
    EXPECT_EQ(static_cast<uint32_t>(context.pmg), 2U);
    EXPECT_EQ(static_cast<uint32_t>(context.partId), 17U);
    EXPECT_EQ(static_cast<uint32_t>(context.qos), 9U);
}

TEST_F(StarsTaskTest, FillFftsAicAivCtx_MixAicAndAivApplyMatchingQosModeZero)
{
    RawDevice* const device = static_cast<RawDevice*>(dev_);
    const ScopedMixQosConfig restoreQos(device);
    Kernel kernel("mix_qos", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    TaskInfo task = {};
    task.stream = stream_;
    task.type = TS_TASK_TYPE_KERNEL_AICORE;
    task.u.aicTaskInfo.kernel = &kernel;
    task.u.aicTaskInfo.comm.dim = 2U;
    task.u.aicTaskInfo.funcAddr = 0x12345678ULL;

    const uint8_t mixTypes[] = {MIX_AIC, MIX_AIV};
    const uint16_t contextTypes[] = {RT_CTX_TYPE_MIX_AIC, RT_CTX_TYPE_MIX_AIV};
    const QosMasterType masters[] = {QosMasterType::MASTER_AIC_INS, QosMasterType::MASTER_AIV_INS};
    for (uint32_t i = 0U; i < 2U; ++i) {
        QosMasterConfigType config = {};
        config.type = masters[i];
        config.mode = 0U;
        config.pmg = i + 1U;
        config.mpamId = i + 31U;
        config.qos = i + 7U;
        const uint32_t index = static_cast<uint32_t>(masters[i]) - static_cast<uint32_t>(QosMasterType::MASTER_AIC_DAT);
        ASSERT_EQ(device->SetQosCfg(config, index), RT_ERROR_NONE);
        kernel.SetMixType(mixTypes[i]);
        rtFftsPlusMixAicAivCtx_t context = {};
        uint32_t minStackSize = 0U;

        FillFftsAicAivCtxForDavinciTask(&task, &context, minStackSize);

        EXPECT_EQ(context.contextType, contextTypes[i]);
        EXPECT_EQ(static_cast<uint32_t>(context.pmg), config.pmg);
        EXPECT_EQ(static_cast<uint32_t>(context.partId), config.mpamId);
        EXPECT_EQ(static_cast<uint32_t>(context.qos), config.qos);
        EXPECT_EQ(context.nonTailBlockdim, 2U);
        EXPECT_EQ(context.tailBlockdim, 2U);
    }
}

TEST_F(StarsTaskTest, MixKernelUpdatePrepare_DebugEnabledCopiesOldContext)
{
    const ut::ScopedLogLevel enableLogging(1);
    const ScopedMixLogRecords logRecords;
    Kernel kernel("mix_update_debug", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetMixType(MIX_AIC);
    rtFftsPlusMixAicAivCtx_t oldContext = {};
    oldContext.nonTailAicTaskStartPcL = 0x12345678U;
    const void* const oldCtxAddr = &oldContext;
    constexpr uint64_t copySize = CONTEXT_LEN;
    rtFftsPlusMixAicAivCtx_t hostContext = {};
    const uint64_t ctxSize = sizeof(hostContext);
    void* hostBuffer = &hostContext;
    void* hostAddr = nullptr;
    TaskInfo task = {};
    task.stream = stream_;
    task.u.aicTaskInfo.kernel = &kernel;
    task.u.aicTaskInfo.descAlignBuf = &oldContext;
    task.u.aicTaskInfo.funcAddr = 0x87654321ULL;
    NpuDriver* const driver = static_cast<NpuDriver*>(dev_->Driver_());
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::HostMemAlloc)
        .expects(once())
        .with(outBoundP(&hostBuffer, sizeof(hostBuffer)), eq(sizeof(hostContext)), eq(dev_->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemCopySync)
        .expects(once())
        .with(eq(hostBuffer), eq(ctxSize), mockcpp::any(), eq(ctxSize), eq(RT_MEMCPY_HOST_TO_HOST))
        .will(invoke(CopyMixContextForTest));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemCopySync)
        .expects(once())
        .with(mockcpp::any(), eq(ctxSize), eq(oldCtxAddr), eq(copySize), eq(RT_MEMCPY_DEVICE_TO_HOST))
        .will(invoke(CopyMixContextForTest));

    EXPECT_EQ(MixKernelUpdatePrepare(&task, &hostAddr, sizeof(hostContext)), RT_ERROR_NONE);

    EXPECT_EQ(hostAddr, hostBuffer);
    EXPECT_EQ(hostContext.contextType, RT_CTX_TYPE_MIX_AIC);
    EXPECT_EQ(hostContext.nonTailAicTaskStartPcL, 0x87654321U);
    EXPECT_EQ(oldContext.nonTailAicTaskStartPcL, 0x12345678U);
    EXPECT_TRUE(DlogRecordContains("old context info"));
    EXPECT_TRUE(DlogRecordContains("new context info"));
    EXPECT_TRUE(DlogRecordContains("0x12345678"));
    EXPECT_TRUE(DlogRecordContains("0x87654321"));
}

TEST_F(StarsTaskTest, MixKernelUpdatePrepare_DebugDisabledSkipsOldContextCopy)
{
    const ut::ScopedLogLevel infoLogging(static_cast<int>(RUNTIME), DLOG_INFO);
    EXPECT_EQ(CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_INFO), 1);
    EXPECT_EQ(CheckLogLevel(static_cast<int32_t>(RUNTIME), DLOG_DEBUG), 0);
    const ScopedMixLogRecords logRecords;
    Kernel kernel("mix_update_no_debug", 0ULL, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 0U);
    kernel.SetMixType(MIX_AIC);
    rtFftsPlusMixAicAivCtx_t oldContext = {};
    rtFftsPlusMixAicAivCtx_t hostContext = {};
    const uint64_t ctxSize = sizeof(hostContext);
    void* hostBuffer = &hostContext;
    void* hostAddr = nullptr;
    TaskInfo task = {};
    task.stream = stream_;
    task.u.aicTaskInfo.kernel = &kernel;
    task.u.aicTaskInfo.descAlignBuf = &oldContext;
    task.u.aicTaskInfo.funcAddr = 0x87654321ULL;
    NpuDriver* const driver = static_cast<NpuDriver*>(dev_->Driver_());
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::HostMemAlloc)
        .expects(once())
        .with(outBoundP(&hostBuffer, sizeof(hostBuffer)), eq(sizeof(hostContext)), eq(dev_->Id_()))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemCopySync)
        .expects(once())
        .with(eq(hostBuffer), eq(ctxSize), mockcpp::any(), eq(ctxSize), eq(RT_MEMCPY_HOST_TO_HOST))
        .will(invoke(CopyMixContextForTest));
    MOCKER_CPP_VIRTUAL(driver, &NpuDriver::MemCopySync)
        .expects(never())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), eq(RT_MEMCPY_DEVICE_TO_HOST));

    EXPECT_EQ(MixKernelUpdatePrepare(&task, &hostAddr, sizeof(hostContext)), RT_ERROR_NONE);

    EXPECT_EQ(hostAddr, hostBuffer);
    EXPECT_EQ(hostContext.contextType, RT_CTX_TYPE_MIX_AIC);
    EXPECT_EQ(hostContext.nonTailAicTaskStartPcL, 0x87654321U);
    EXPECT_FALSE(DlogRecordContains("old context info"));
    EXPECT_FALSE(DlogRecordContains("new context info"));
    EXPECT_FALSE(DlogRecordContains("The DavinciTask Mix context-buf:"));
}
