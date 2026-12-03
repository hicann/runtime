/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <functional>
#include <vector>
#include <string>
#include "thread_local_container.hpp"

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "runtime/rt.h"
#include "runtime/rt_external_mem.h"
#include "runtime.hpp"
#include "device.hpp"
#include "stream.hpp"
#include "rt_unwrap.h"

#include "raw_device.hpp"
#include "model.hpp"
#include <cstring>
#include "stars.hpp"
#include "driver.hpp"
#include "context.hpp"
#include "inner_thread_local.hpp"
#include "../../common/rt_utest_context_reset_helper.hpp"

using namespace cce::runtime;

namespace {
std::function<void(const halTaskSendInfo&)> starsObserver;
uint32_t starsFailures = 0U;
uint32_t starsFailSubtype = 0U;
class RtUtestRdmaLaunch : public testing::Test {
protected:
    void SetUp() override
    {
        savedTaskId_ = InnerThreadLocalContainer::GetLastTaskId();
        savedStreamId_ = InnerThreadLocalContainer::GetLastStreamId();
        auto* runtime = Runtime::Instance();
        savedChipType_ = GlobalContainer::GetRtChipType();
        savedSocVersion_ = GlobalContainer::GetSocVersion();
        savedUserSocVersion_ = GlobalContainer::GetUserSocVersion();
        savedHardwareSocVersion_ = GlobalContainer::GetHardwareSocVersion();
        savedRawSocVersion_ = runtime->GetRawSocVersion();
        savedUserSetSocVersion_ = runtime->GetIsUserSetSocVersion();
        savedRuntimeChipType_ = runtime->GetChipType();
        savedRuntimeSocVersion_ = runtime->GetSocVersion();
        GlobalContainer::SetHardwareSocVersion("");
        ASSERT_EQ(rtSetSocVersion("Ascend910B1"), ACL_RT_SUCCESS);
        Runtime::Instance()->SetIsUserSetSocVersion(false);
        ASSERT_EQ(rtSetDevice(0), ACL_RT_SUCCESS);
        ut::ClearCurrentContextStatusForReset();
        ut::ClearCurrentDefaultStreamPending();
        ASSERT_EQ(rtStreamCreate(&stream_, 0), ACL_RT_SUCCESS);
        raw_ = rt_ut::UnwrapOrNull<Stream>(stream_);
        ASSERT_NE(raw_, nullptr);
        raw_->SetFailureMode(CONTINUE_ON_FAILURE);
        starsObserver = [this](const halTaskSendInfo& info) {
            if (info.sqe_addr == nullptr) {
                return;
            }
            const auto* sqes = reinterpret_cast<const rtStarsSqe_t*>(info.sqe_addr);
            for (uint32_t i = 0; i < info.sqe_num; ++i) {
                if (info.sqId == raw_->GetSqId() ||
                    (raw_->GetCaptureStream() != nullptr && info.sqId == raw_->GetCaptureStream()->GetSqId())) {
                    commands_.push_back(sqes[i]);
                }
            }
        };
    }
    void TearDown() override
    {
        starsObserver = {};
        starsFailures = 0U;
        starsFailSubtype = 0U;
        GlobalMockObject::verify();
        if (stream_ != nullptr) {
            EXPECT_EQ(rtStreamDestroy(stream_), ACL_RT_SUCCESS);
        }
        Runtime::Instance()->SetIsUserSetSocVersion(false);
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        auto* runtime = Runtime::Instance();
        GlobalContainer::SetRtChipType(savedChipType_);
        GlobalContainer::SetSocVersion(savedSocVersion_);
        GlobalContainer::SetUserSocVersion(savedUserSocVersion_);
        GlobalContainer::SetHardwareSocVersion(savedHardwareSocVersion_);
        runtime->SetSocVersion(savedRawSocVersion_);
        runtime->SetIsUserSetSocVersion(savedUserSetSocVersion_);
        if (!savedRuntimeSocVersion_.empty() && savedRuntimeChipType_ != CHIP_END) {
            runtime->UpdateDevProperties(savedRuntimeChipType_, savedRuntimeSocVersion_);
        }
        InnerThreadLocalContainer::SetLastTaskId(savedTaskId_);
        InnerThreadLocalContainer::SetLastStreamId(savedStreamId_);
    }
    void CreatePersistentStream()
    {
        ASSERT_EQ(rtStreamDestroy(stream_), ACL_RT_SUCCESS);
        stream_ = nullptr;
        ASSERT_EQ(rtStreamCreateWithFlags(&stream_, 0, RT_STREAM_PERSISTENT), ACL_RT_SUCCESS);
        raw_ = rt_ut::UnwrapOrNull<Stream>(stream_);
        ASSERT_NE(raw_, nullptr);
        raw_->SetFailureMode(CONTINUE_ON_FAILURE);
    }

    void CheckConditionalAddress(const RtStarsRdmaSinkSqe2& sqe)
    {
        int64_t chipId = 0;
        ASSERT_EQ(
            raw_->Device_()->Driver_()->GetDevInfo(0, MODULE_TYPE_SYSTEM, INFO_TYPE_PHY_CHIP_ID, &chipId),
            RT_ERROR_NONE);
        const uint64_t expected = 0x2000000000ULL + 0x230ULL + raw_->Device_()->GetChipOffset() * chipId +
                                  raw_->Device_()->GetDieOffset() * raw_->Device_()->GetPhyDieId() +
                                  raw_->Device_()->GetChipAddr();
        const uint64_t actual = (static_cast<uint64_t>(sqe.lhwi2.immd) << 49U) |
                                (static_cast<uint64_t>(sqe.llwi2.immdHigh) << 32U) | sqe.llwi2.immdLow;
        EXPECT_EQ(actual, expected);
    }
    uint32_t DbIndex() const { return static_cast<uint32_t>(raw_->Device_()->GetPhyDieId()) << 16U; }
    uint32_t savedTaskId_ = 0U;
    uint32_t savedStreamId_ = 0U;
    rtChipType_t savedChipType_ = CHIP_END;
    rtChipType_t savedRuntimeChipType_ = CHIP_END;
    std::string savedSocVersion_;
    std::string savedUserSocVersion_;
    std::string savedHardwareSocVersion_;
    std::string savedRawSocVersion_;
    std::string savedRuntimeSocVersion_;
    bool savedUserSetSocVersion_ = false;
    rtStream_t stream_ = nullptr;
    Stream* raw_ = nullptr;
    std::vector<rtStarsSqe_t> commands_;
};
} // namespace

extern "C" drvError_t StubNotifyRdmaStars(const halTaskSendInfo* info)
{
    if (starsObserver && info != nullptr) {
        starsObserver(*info);
    }
    if (starsFailSubtype != 0U && info != nullptr && info->sqe_num > 0U) {
        const auto* sqe = reinterpret_cast<const rtStarsSqe_t*>(info->sqe_addr);
        if (sqe->phSqe.type == RT_STARS_SQE_TYPE_COND && sqe->rdmaSinkSqe1.condsSubType == starsFailSubtype) {
            return DRV_ERROR_INNER_ERR;
        }
    }
    if (starsFailures > 0U) {
        --starsFailures;
        return DRV_ERROR_INNER_ERR;
    }
    return DRV_ERROR_NONE;
}

TEST_F(RtUtestRdmaLaunch, SendSubmitsOnePlaceholder)
{
    ASSERT_EQ(rtRDMASend(0x11223344U, 0x55667788U, stream_), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 1U);
    EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(commands_[0].phSqe.rt_streamID, raw_->Id_());
    EXPECT_EQ(commands_[0].phSqe.wr_cqe, 1U);
}

TEST_F(RtUtestRdmaLaunch, DoorbellSubmitsOneWriteWithFullValueAndAddress)
{
    constexpr uint64_t VALUE = 0x1122334455667788ULL;
    ASSERT_EQ(rtRDMADBSend(DbIndex(), VALUE, stream_), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 1U);
    const auto& sqe = commands_[0].writeValueSqe;
    EXPECT_EQ(sqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(sqe.sub_type, RT_STARS_WRITE_VALUE_SUB_TYPE_RDMA_DB_SEND);
    EXPECT_EQ(sqe.awsize, RT_STARS_WRITE_VALUE_SIZE_TYPE_64BIT);
    EXPECT_EQ(sqe.va, 0U);
    EXPECT_EQ(sqe.write_value_part0, static_cast<uint32_t>(VALUE));
    EXPECT_EQ(sqe.write_value_part1, VALUE >> 32U);
    int64_t chipId = 0;
    ASSERT_EQ(
        raw_->Device_()->Driver_()->GetDevInfo(0, MODULE_TYPE_SYSTEM, INFO_TYPE_PHY_CHIP_ID, &chipId), RT_ERROR_NONE);
    const uint64_t address = 0x2000000000ULL + 0x230ULL + raw_->Device_()->GetChipOffset() * chipId +
                             raw_->Device_()->GetDieOffset() * raw_->Device_()->GetPhyDieId() +
                             raw_->Device_()->GetChipAddr();
    EXPECT_EQ(sqe.write_addr_low, static_cast<uint32_t>(address));
    EXPECT_EQ(sqe.write_addr_high, (address >> 32U) & 0x1FFFFULL);
}

TEST_F(RtUtestRdmaLaunch, DoorbellRejectsInvalidVfWithoutSubmission)
{
    EXPECT_EQ(rtRDMADBSend(DbIndex() | 1U, 0ULL, stream_), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(commands_.empty());
}

TEST_F(RtUtestRdmaLaunch, DoorbellRejectsOtherDieWithoutSubmission)
{
    EXPECT_EQ(rtRDMADBSend(DbIndex() ^ (1U << 16U), 0ULL, stream_), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_TRUE(commands_.empty());
}

TEST_F(RtUtestRdmaLaunch, DoorbellChipQueryFailureMarksSqeInvalid)
{
    MOCKER_CPP_VIRTUAL(raw_->Device_()->Driver_(), &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), eq(MODULE_TYPE_SYSTEM), eq(INFO_TYPE_PHY_CHIP_ID), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(rtRDMADBSend(DbIndex(), 0ULL, stream_), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 1U);
    EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_INVALID);
}

TEST_F(RtUtestRdmaLaunch, SendRetriesIdenticalSqeAfterHalFailure)
{
    starsFailures = 1U;
    ASSERT_EQ(rtRDMASend(1U, 2U, stream_), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 2U);
    EXPECT_EQ(memcmp(&commands_[0], &commands_[1], sizeof(rtStarsSqe_t)), 0);
}

TEST_F(RtUtestRdmaLaunch, DoorbellRetriesIdenticalSqeAfterHalFailure)
{
    starsFailures = 1U;
    ASSERT_EQ(rtRDMADBSend(DbIndex(), 0x1122334455667788ULL, stream_), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 2U);
    EXPECT_EQ(memcmp(&commands_[0], &commands_[1], sizeof(rtStarsSqe_t)), 0);
}

TEST_F(RtUtestRdmaLaunch, SendHalFailureStopsWhenDeviceCheckFails)
{
    starsFailures = 1U;
    MOCKER_CPP_VIRTUAL(raw_, &Stream::PrintStmDfxAndCheckDevice).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(rtRDMASend(1U, 2U, stream_), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(commands_.size(), 1U);
}

TEST_F(RtUtestRdmaLaunch, DoorbellHalFailureStopsWhenDeviceCheckFails)
{
    starsFailures = 1U;
    MOCKER_CPP_VIRTUAL(raw_, &Stream::PrintStmDfxAndCheckDevice).stubs().will(returnValue(RT_ERROR_DRV_ERR));
    EXPECT_EQ(rtRDMADBSend(DbIndex(), 0ULL, stream_), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    EXPECT_EQ(commands_.size(), 1U);
}

TEST_F(RtUtestRdmaLaunch, DoorbellHardwareCaptureRecordsTwoOrderedConditionalSqes)
{
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), ACL_RT_SUCCESS);
    commands_.clear();
    const rtError_t result = rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_);
    auto* captured = raw_->GetCaptureStream();
    EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), static_cast<uint32_t>(raw_->Id_()));
    EXPECT_EQ(result, ACL_RT_SUCCESS);
    EXPECT_NE(captured, nullptr);
    if (captured != nullptr) {
        EXPECT_EQ(captured->IsSoftwareSqEnable(), false);
        const auto* buffer = reinterpret_cast<const uint8_t*>(commands_.data());
        const uint32_t count = commands_.size();

        EXPECT_NE(buffer, nullptr);
        if (buffer != nullptr) {
            const auto* sqes = reinterpret_cast<const rtStarsSqe_t*>(buffer);
            std::vector<uint32_t> rdmaIndices;
            for (uint32_t i = 0U; i < count; ++i) {
                if (sqes[i].rdmaSinkSqe1.sqeHeader.type == RT_STARS_SQE_TYPE_COND &&
                    (sqes[i].rdmaSinkSqe1.condsSubType == CONDS_SUB_TYPE_RDMA_1 ||
                     sqes[i].rdmaSinkSqe1.condsSubType == CONDS_SUB_TYPE_RDMA_2)) {
                    rdmaIndices.push_back(i);
                }
            }
            EXPECT_EQ(rdmaIndices.size(), 2U);
            if (rdmaIndices.size() == 2U) {
                const auto& first = sqes[rdmaIndices[0]].rdmaSinkSqe1;
                const auto& second = sqes[rdmaIndices[1]].rdmaSinkSqe2;
                EXPECT_EQ(first.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
                EXPECT_EQ(first.condsSubType, CONDS_SUB_TYPE_RDMA_1);
                EXPECT_EQ(first.sqeHeader.l1_lock, 1U);
                EXPECT_EQ(first.sqeHeader.l1_unlock, 0U);
                EXPECT_EQ(first.csc, 1U);
                EXPECT_EQ(first.slli1.shamt, 6U);
                EXPECT_EQ(first.addi.immd, 5U);
                auto* model = captured->Model_();
                EXPECT_NE(model, nullptr);
                if (model != nullptr) {
                    const auto counter = reinterpret_cast<uintptr_t>(model->GetExecutedTimesSvm());
                    EXPECT_NE(counter, 0U);
                    EXPECT_EQ(first.lhu.immdAddrLow, counter & 0xFFFFFFFFULL);
                    EXPECT_EQ(first.lhu.immdAddrHigh, counter >> 32U);
                }
                EXPECT_EQ(second.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
                EXPECT_EQ(second.condsSubType, CONDS_SUB_TYPE_RDMA_2);
                EXPECT_EQ(second.sqeHeader.l1_lock, 0U);
                EXPECT_EQ(second.sqeHeader.l1_unlock, 1U);
                EXPECT_EQ(second.csc, 0U);
                CheckConditionalAddress(second);
                const uint64_t encodedValue = (static_cast<uint64_t>(second.lhwi1.immd) << 49U) |
                                              (static_cast<uint64_t>(second.llwi1.immdHigh) << 32U) |
                                              second.llwi1.immdLow;
                EXPECT_EQ(encodedValue, 0x1122000044556677ULL);
            }
        }
    }
    rtModel_t model = nullptr;
    EXPECT_EQ(rtStreamEndCapture(stream_, &model), ACL_RT_SUCCESS);
    if (model != nullptr) {
        EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
    }
}

TEST_F(RtUtestRdmaLaunch, DoorbellSoftwareCaptureRecordsTwoOrderedConditionalSqes)
{
    auto* const device = static_cast<RawDevice*>(raw_->Device_());
    // No public getter exposes the capability table, length and depth. Preserve ownership exactly.
    auto* const savedCapabilities = const_cast<uint8_t*>(device->tschCapability_);
    const auto savedLength = device->tschCapaLen_;
    const auto savedDepth = device->tschCapaDepth_;
    auto* capabilities = new uint8_t[128]();
    for (uint32_t feature = 0; feature <= TS_FEATURE_AICORE_SYNC_MATCH_CHECK; ++feature) {
        if (device->CheckFeatureSupport(feature)) {
            capabilities[feature / 8U] |= 1U << (feature % 8U);
        }
    }
    capabilities[TS_FEATURE_SOFTWARE_SQ_ENABLE / 8U] |= 1U << (TS_FEATURE_SOFTWARE_SQ_ENABLE % 8U);
    device->tschCapability_ = nullptr;
    const ScopeGuard restoreCapabilities(
        [=] { device->InitTschCapability(savedCapabilities, savedLength, savedDepth); });
    device->InitTschCapability(capabilities, 128U, 128U);
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), ACL_RT_SUCCESS);
    commands_.clear();
    const auto* previousCapture = raw_->GetCaptureStream();
    const uint32_t begin = previousCapture == nullptr ? 0U : previousCapture->GetCurSqPos();
    const rtError_t result = rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_);
    auto* captured = raw_->GetCaptureStream();
    EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), static_cast<uint32_t>(raw_->Id_()));
    EXPECT_EQ(result, ACL_RT_SUCCESS);
    EXPECT_NE(captured, nullptr);
    if (captured != nullptr) {
        EXPECT_EQ(captured->IsSoftwareSqEnable(), true);
        const auto* buffer = captured->GetSqeBuffer();
        const uint32_t count = captured->GetCurSqPos();

        EXPECT_NE(buffer, nullptr);
        if (buffer != nullptr) {
            const auto* sqes = reinterpret_cast<const rtStarsSqe_t*>(buffer);
            std::vector<uint32_t> rdmaIndices;
            for (uint32_t i = begin; i < count; ++i) {
                if (sqes[i].rdmaSinkSqe1.sqeHeader.type == RT_STARS_SQE_TYPE_COND &&
                    (sqes[i].rdmaSinkSqe1.condsSubType == CONDS_SUB_TYPE_RDMA_1 ||
                     sqes[i].rdmaSinkSqe1.condsSubType == CONDS_SUB_TYPE_RDMA_2)) {
                    rdmaIndices.push_back(i);
                }
            }
            EXPECT_EQ(rdmaIndices.size(), 2U);
            if (rdmaIndices.size() == 2U) {
                const auto& first = sqes[rdmaIndices[0]].rdmaSinkSqe1;
                const auto& second = sqes[rdmaIndices[1]].rdmaSinkSqe2;
                EXPECT_EQ(first.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
                EXPECT_EQ(first.condsSubType, CONDS_SUB_TYPE_RDMA_1);
                EXPECT_EQ(first.sqeHeader.l1_lock, 1U);
                EXPECT_EQ(first.sqeHeader.l1_unlock, 0U);
                EXPECT_EQ(first.csc, 1U);
                EXPECT_EQ(first.slli1.shamt, 6U);
                EXPECT_EQ(first.addi.immd, 5U);
                auto* model = captured->Model_();
                EXPECT_NE(model, nullptr);
                if (model != nullptr) {
                    const auto counter = reinterpret_cast<uintptr_t>(model->GetExecutedTimesSvm());
                    EXPECT_NE(counter, 0U);
                    EXPECT_EQ(first.lhu.immdAddrLow, counter & 0xFFFFFFFFULL);
                    EXPECT_EQ(first.lhu.immdAddrHigh, counter >> 32U);
                }
                EXPECT_EQ(second.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
                EXPECT_EQ(second.condsSubType, CONDS_SUB_TYPE_RDMA_2);
                EXPECT_EQ(second.sqeHeader.l1_lock, 0U);
                EXPECT_EQ(second.sqeHeader.l1_unlock, 1U);
                EXPECT_EQ(second.csc, 0U);
                CheckConditionalAddress(second);
                const uint64_t encodedValue = (static_cast<uint64_t>(second.lhwi1.immd) << 49U) |
                                              (static_cast<uint64_t>(second.llwi1.immdHigh) << 32U) |
                                              second.llwi1.immdLow;
                EXPECT_EQ(encodedValue, 0x1122000044556677ULL);
            }
        }
    }
    rtModel_t model = nullptr;
    EXPECT_EQ(rtStreamEndCapture(stream_, &model), ACL_RT_SUCCESS);
    if (model != nullptr) {
        EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
    }
}

TEST_F(RtUtestRdmaLaunch, DoorbellBoundModelSubmitsTwoConditionalSqes)
{
    ASSERT_NO_FATAL_FAILURE(CreatePersistentStream());
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), ACL_RT_SUCCESS);
    const rtError_t bind = rtModelBindStream(model, stream_, RT_HEAD_STREAM);
    EXPECT_EQ(bind, ACL_RT_SUCCESS);
    if (bind == ACL_RT_SUCCESS) {
        commands_.clear();
        EXPECT_EQ(rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_), ACL_RT_SUCCESS);
        EXPECT_EQ(commands_.size(), 2U);
        if (commands_.size() == 2U) {
            const auto& first = commands_[0].rdmaSinkSqe1;
            const auto& second = commands_[1].rdmaSinkSqe2;
            EXPECT_EQ(first.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
            EXPECT_EQ(first.condsSubType, CONDS_SUB_TYPE_RDMA_1);
            EXPECT_EQ(first.sqeHeader.l1_lock, 1U);
            EXPECT_EQ(first.csc, 1U);
            EXPECT_EQ(first.slli1.shamt, 6U);
            EXPECT_EQ(first.addi.immd, 5U);
            const auto address = reinterpret_cast<uintptr_t>(raw_->GetExecutedTimesSvm());
            EXPECT_EQ(first.lhu.immdAddrLow, address & 0xFFFFFFFFULL);
            EXPECT_EQ(first.lhu.immdAddrHigh, address >> 32U);
            EXPECT_EQ(second.sqeHeader.type, RT_STARS_SQE_TYPE_COND);
            EXPECT_EQ(second.condsSubType, CONDS_SUB_TYPE_RDMA_2);
            EXPECT_EQ(second.sqeHeader.l1_unlock, 1U);
            EXPECT_EQ(second.csc, 0U);
            CheckConditionalAddress(second);
            const uint64_t encodedValue = (static_cast<uint64_t>(second.lhwi1.immd) << 49U) |
                                          (static_cast<uint64_t>(second.llwi1.immdHigh) << 32U) | second.llwi1.immdLow;
            EXPECT_EQ(encodedValue, 0x1122000044556677ULL);
        }
        EXPECT_EQ(rtModelUnbindStream(model, stream_), ACL_RT_SUCCESS);
    }
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
}

TEST_F(RtUtestRdmaLaunch, DoorbellFirstTaskFailureStopsSubmission)
{
    ASSERT_NO_FATAL_FAILURE(CreatePersistentStream());
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), ACL_RT_SUCCESS);
    const rtError_t bind = rtModelBindStream(model, stream_, RT_HEAD_STREAM);
    EXPECT_EQ(bind, ACL_RT_SUCCESS);
    if (bind == ACL_RT_SUCCESS) {
        commands_.clear();
        starsFailSubtype = CONDS_SUB_TYPE_RDMA_1;
        MOCKER_CPP_VIRTUAL(raw_, &Stream::PrintStmDfxAndCheckDevice).stubs().will(returnValue(RT_ERROR_DRV_ERR));
        EXPECT_EQ(rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
        EXPECT_EQ(commands_.size(), 1U);
        if (!commands_.empty()) {
            EXPECT_EQ(commands_[0].rdmaSinkSqe1.condsSubType, CONDS_SUB_TYPE_RDMA_1);
        }
        starsFailSubtype = 0U;
        GlobalMockObject::verify();
        EXPECT_EQ(rtModelUnbindStream(model, stream_), ACL_RT_SUCCESS);
    }
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
}

TEST_F(RtUtestRdmaLaunch, DoorbellSecondTaskFailureKeepsFirstSubmission)
{
    ASSERT_NO_FATAL_FAILURE(CreatePersistentStream());
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), ACL_RT_SUCCESS);
    const rtError_t bind = rtModelBindStream(model, stream_, RT_HEAD_STREAM);
    EXPECT_EQ(bind, ACL_RT_SUCCESS);
    if (bind == ACL_RT_SUCCESS) {
        commands_.clear();
        starsFailSubtype = CONDS_SUB_TYPE_RDMA_2;
        MOCKER_CPP_VIRTUAL(raw_, &Stream::PrintStmDfxAndCheckDevice).stubs().will(returnValue(RT_ERROR_DRV_ERR));
        EXPECT_EQ(rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_), ACL_ERROR_RT_DRV_INTERNAL_ERROR);
        EXPECT_EQ(commands_.size(), 2U);
        if (!commands_.empty()) {
            EXPECT_EQ(commands_[0].rdmaSinkSqe1.condsSubType, CONDS_SUB_TYPE_RDMA_1);
        }
        starsFailSubtype = 0U;
        GlobalMockObject::verify();
        EXPECT_EQ(rtModelUnbindStream(model, stream_), ACL_RT_SUCCESS);
    }
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
}

TEST_F(RtUtestRdmaLaunch, BoundDoorbellChipQueryFailureInvalidatesOnlySecondSqe)
{
    ASSERT_NO_FATAL_FAILURE(CreatePersistentStream());
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), ACL_RT_SUCCESS);
    const rtError_t bind = rtModelBindStream(model, stream_, RT_HEAD_STREAM);
    EXPECT_EQ(bind, ACL_RT_SUCCESS);
    if (bind == ACL_RT_SUCCESS) {
        commands_.clear();
        MOCKER_CPP_VIRTUAL(raw_->Device_()->Driver_(), &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), eq(MODULE_TYPE_SYSTEM), eq(INFO_TYPE_PHY_CHIP_ID), mockcpp::any())
            .will(returnValue(RT_ERROR_DRV_ERR));
        EXPECT_EQ(rtRDMADBSend(DbIndex() | 0x6000U, 0x1122000544556677ULL, stream_), ACL_RT_SUCCESS);
        EXPECT_EQ(commands_.size(), 2U);
        if (commands_.size() == 2U) {
            EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_COND);
            EXPECT_EQ(commands_[0].rdmaSinkSqe1.condsSubType, CONDS_SUB_TYPE_RDMA_1);
            EXPECT_EQ(commands_[1].phSqe.type, RT_STARS_SQE_TYPE_INVALID);
        }
        GlobalMockObject::verify();
        EXPECT_EQ(rtModelUnbindStream(model, stream_), ACL_RT_SUCCESS);
    }
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
}

TEST_F(RtUtestRdmaLaunch, DefaultStreamSubmitsBothInterfacesToDefaultQueue)
{
    raw_ = Runtime::Instance()->CurrentContext()->DefaultStream_();
    ASSERT_NE(raw_, nullptr);
    ASSERT_EQ(rtRDMASend(1U, 2U, nullptr), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 1U);
    EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
    EXPECT_EQ(commands_[0].phSqe.rt_streamID, raw_->Id_());
    EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), static_cast<uint32_t>(raw_->Id_()));
    commands_.clear();
    ASSERT_EQ(rtRDMADBSend(DbIndex(), 0x1122334455667788ULL, nullptr), ACL_RT_SUCCESS);
    ASSERT_EQ(commands_.size(), 1U);
    EXPECT_EQ(commands_[0].writeValueSqe.header.type, RT_STARS_SQE_TYPE_WRITE_VALUE);
    EXPECT_EQ(commands_[0].writeValueSqe.write_value_part0, 0x55667788U);
    EXPECT_EQ(commands_[0].writeValueSqe.write_value_part1, 0x11223344U);
    EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), static_cast<uint32_t>(raw_->Id_()));
}

TEST_F(RtUtestRdmaLaunch, SendBoundModelStillSubmitsOnePlaceholder)
{
    ASSERT_NO_FATAL_FAILURE(CreatePersistentStream());
    rtModel_t model = nullptr;
    ASSERT_EQ(rtModelCreate(&model, 0), ACL_RT_SUCCESS);
    const rtError_t bind = rtModelBindStream(model, stream_, RT_HEAD_STREAM);
    EXPECT_EQ(bind, ACL_RT_SUCCESS);
    if (bind == ACL_RT_SUCCESS) {
        commands_.clear();
        EXPECT_EQ(rtRDMASend(1U, 2U, stream_), ACL_RT_SUCCESS);
        EXPECT_EQ(commands_.size(), 1U);
        if (commands_.size() == 1U) {
            EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        }
        EXPECT_EQ(rtModelUnbindStream(model, stream_), ACL_RT_SUCCESS);
    }
    EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
}

TEST_F(RtUtestRdmaLaunch, SendCaptureStillSubmitsOnePlaceholderAndReportsCaptureStream)
{
    ASSERT_EQ(rtStreamBeginCapture(stream_, RT_STREAM_CAPTURE_MODE_GLOBAL), ACL_RT_SUCCESS);
    commands_.clear();
    EXPECT_EQ(rtRDMASend(1U, 2U, stream_), ACL_RT_SUCCESS);
    Stream* const captured = raw_->GetCaptureStream();
    EXPECT_NE(captured, nullptr);
    EXPECT_EQ(commands_.size(), 1U);
    if (commands_.size() == 1U && captured != nullptr) {
        EXPECT_EQ(commands_[0].phSqe.type, RT_STARS_SQE_TYPE_PLACE_HOLDER);
        EXPECT_EQ(InnerThreadLocalContainer::GetLastStreamId(), static_cast<uint32_t>(captured->Id_()));
    }
    rtModel_t model = nullptr;
    EXPECT_EQ(rtStreamEndCapture(stream_, &model), ACL_RT_SUCCESS);
    if (model != nullptr) {
        EXPECT_EQ(rtModelDestroy(model), ACL_RT_SUCCESS);
    }
}
