/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstddef>
#include <sstream>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "aicpu_context.h"
#define private public
#include "hwts_kernel_cust_so.h"
#include "aicpusd_feature_ctrl.h"
#include "aicpusd_event_manager.h"
#include "aicpusd_event_process.h"
#include "aicpusd_cust_so_manager.h"
#undef private
#include "aicpusd_util.h"
#include "hwts_kernel_register.h"
#include "aicpusd_interface.h"

namespace AicpuSchedule {
namespace {
constexpr uint32_t kChipBeforeAscend950 = 14U;
constexpr uint32_t kAscend950 = 15U;
constexpr uint32_t kDavid121 = 16U;
constexpr uint32_t kAscend350 = 19U;
constexpr uint32_t kDavid122 = 22U;
constexpr uint32_t kFutureChip = 23U;
constexpr uint32_t kMaximumChip = 255U;
constexpr uint32_t kChipOffset = 8U;
constexpr size_t kSwitchArgsSize = 4U;
constexpr size_t kReservedOffset = 2U;
constexpr uint8_t kInvalidSwitch = 2U;
constexpr uint8_t kPrivilegeEnabledResult = 0U;
constexpr uint8_t kDefaultErrorResult = 1U;
constexpr uint8_t kVerificationNotClosedResult = 2U;
constexpr uint8_t kUnsupportedChipResult = 3U;
static_assert(sizeof(CustomOpPrivSwitchArgs) == kSwitchArgsSize, "switch ABI size");
static_assert(alignof(CustomOpPrivSwitchArgs) == 1U, "switch ABI packed");
static_assert(offsetof(CustomOpPrivSwitchArgs, switchFlag) == 0U, "switch ABI flag");
static_assert(offsetof(CustomOpPrivSwitchArgs, retCode) == 1U, "switch ABI result");
static_assert(offsetof(CustomOpPrivSwitchArgs, rsv) == kReservedOffset, "switch ABI reserved");

aicpu::status_t ProcessMode(uint32_t& mode)
{
    mode = aicpu::PROCESS_PCIE_MODE;
    return aicpu::AICPU_ERROR_NONE;
}

constexpr uint32_t kResponseMailbox = 7U;
constexpr uint64_t kResponseSerial = 456U;
constexpr uint32_t kDispatchBlock = 3U;
constexpr uint32_t kDispatchBlocks = 8U;
int32_t dispatchResult = AICPU_SCHEDULE_OK;
int32_t CheckCustomDispatch(const void* info)
{
    const auto* task = static_cast<const aicpu::HwtsTsKernel*>(info);
    EXPECT_EQ(task->kernelType, aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC);
    EXPECT_EQ(task->kernelBase.cceKernel.blockId, kDispatchBlock);
    EXPECT_EQ(task->kernelBase.cceKernel.blockNum, kDispatchBlocks);
    return dispatchResult;
}
bool CheckCustomResponse(const hwts_response_t& response)
{
    return (response.mailbox_id == kResponseMailbox) && (response.serial_no == kResponseSerial) &&
           (response.result == static_cast<uint32_t>(dispatchResult)) &&
           (response.status == static_cast<uint32_t>(dispatchResult == AICPU_SCHEDULE_OK ? TASK_SUCC : TASK_FAIL));
}
template <aicpu::KernelType kernelType>
bool CheckKfcProfile(const aicpu::aicpuProfContext_t& context)
{
    return context.kernelType == kernelType;
}

class CustomPrivTest : public testing::Test {
protected:
    void SetUp() override
    {
        savedMode_ = FeatureCtrl::aicpuSchedMode_;
        savedChipType_ = static_cast<uint32_t>(FeatureCtrl::chipType_);
        savedBind_ = FeatureCtrl::aicpuFeatureBindPidByHal_;
        savedMsq_ = FeatureCtrl::aicpuFeatureUseMsqV2_;
        FeatureCtrl::chipType_ = static_cast<ChipType>(kAscend950);
        FeatureCtrl::aicpuSchedMode_ = SCHED_MODE_INTERRUPT;
        (void)FeatureCtrl::SetCustomOpPrivilegeEnabled(false);
        MOCKER(CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled).stubs().will(returnValue(true));
    }
    void TearDown() override
    {
        GlobalMockObject::verify();
        FeatureCtrl::aicpuSchedMode_ = savedMode_;
        FeatureCtrl::chipType_ = static_cast<ChipType>(savedChipType_);
        FeatureCtrl::aicpuFeatureBindPidByHal_ = savedBind_;
        FeatureCtrl::aicpuFeatureUseMsqV2_ = savedMsq_;
        (void)FeatureCtrl::SetCustomOpPrivilegeEnabled(false);
    }
    int32_t Control(const uint8_t value)
    {
        args_.switchFlag = value;
        aicpu::HwtsTsKernel task{};
        task.kernelBase.cceKernel.paramBase = PtrToValue(&args_);
        return kernel_.Compute(task);
    }
    CustomOpPrivSwitchTsKernel kernel_;
    CustomOpPrivSwitchArgs args_{};
    uint32_t savedChipType_ = 0U;
    bool savedBind_ = false;
    bool savedMsq_ = false;
    AicpuSchedMode savedMode_ = SCHED_MODE_INTERRUPT;
};

TEST_F(CustomPrivTest, RegisteredControlUsesPackedArguments)
{
    auto& registry = HwTsKernelRegister::Instance();
    EXPECT_EQ(registry.CheckTsKernelSupported("CustomOpPrivSwitch"), AICPU_SCHEDULE_OK);
    args_.switchFlag = 1U;
    aicpu::HwtsTsKernel task{};
    task.kernelBase.cceKernel.paramBase = PtrToValue(&args_);
    EXPECT_EQ(registry.RunTsKernelTaskProcess(task, "CustomOpPrivSwitch"), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kPrivilegeEnabledResult);
}

TEST_F(CustomPrivTest, NullAndInvalidKeepCustomProcess)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    ASSERT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    aicpu::HwtsTsKernel task{};
    EXPECT_EQ(kernel_.Compute(task), AICPU_SCHEDULE_FAIL);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    ASSERT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    EXPECT_EQ(Control(kInvalidSwitch), AICPU_SCHEDULE_FAIL);
    EXPECT_EQ(args_.retCode, kDefaultErrorResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, SwitchResultTracksCustomProcessStartupRequest)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kPrivilegeEnabledResult);
    EXPECT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    ASSERT_EQ(Control(0U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kDefaultErrorResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kPrivilegeEnabledResult);
    EXPECT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, ChipBeforeAscend950KeepsCustomProcess)
{
    FeatureCtrl::chipType_ = static_cast<ChipType>(kChipBeforeAscend950);
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kUnsupportedChipResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    ASSERT_EQ(Control(0U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kDefaultErrorResult);
}

TEST_F(CustomPrivTest, ClosedVerificationDisablesCustomProcessStartup)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, SinglePreloadFailureDefersLoadingToKernelExecution)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    MOCKER_CPP(&AicpuCustSoManager::IsSupportCustAicpu).stubs().will(returnValue(true));
    MOCKER_CPP(&AicpuCustSoManager::CheckAndCreateSoFile).expects(once()).will(returnValue(AICPU_SCHEDULE_OK));
    MOCKER(aeBatchLoadKernelSo).expects(once()).will(returnValue(AE_STATUS_BAD_PARAM));

    char kernelName[] = "loadOpFromBuf";
    LoadOpFromBufArgs soArgs{};
    aicpu::HwtsTsKernel task{};
    task.kernelBase.cceKernel.kernelName = PtrToValue(&kernelName[0]);
    task.kernelBase.cceKernel.paramBase = PtrToValue(&soArgs);
    LoadOpFromBuffTsKernel single;
    EXPECT_EQ(single.Compute(task), AICPU_SCHEDULE_OK);
    EXPECT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, BatchPreloadFailureDefersLoadingToKernelExecution)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    MOCKER_CPP(&AicpuCustSoManager::IsSupportCustAicpu).stubs().will(returnValue(true));
    MOCKER_CPP(&AicpuCustSoManager::CheckAndCreateSoFile).expects(once()).will(returnValue(AICPU_SCHEDULE_OK));
    MOCKER(aeBatchLoadKernelSo).expects(once()).will(returnValue(AE_STATUS_BAD_PARAM));

    LoadOpFromBufArgs soArgs{};
    BatchLoadOpFromBufArgs batchArgs{1U, PtrToValue(&soArgs)};
    char kernelName[] = "batchLoadsoFrombuf";
    aicpu::HwtsTsKernel task{};
    task.kernelBase.cceKernel.kernelName = PtrToValue(&kernelName[0]);
    task.kernelBase.cceKernel.paramBase = PtrToValue(&batchArgs);
    BatchLoadSoFromBuffTsKernel batch;
    EXPECT_EQ(batch.Compute(task), AICPU_SCHEDULE_OK);
    EXPECT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, DisableClearsEnabledPrivilegeWithoutReadingVerificationFlag)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    ASSERT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    GlobalMockObject::verify();
    MOCKER(CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled).expects(never());
    ASSERT_EQ(Control(0U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kDefaultErrorResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, BothCustomTypesRejectedBeforeEngineWhenCustomProcessIsRequired)
{
    MOCKER(aicpu::GetAicpuRunMode).stubs().will(invoke(ProcessMode));
    MOCKER(aeCallInterface).expects(never());
    aicpu::HwtsTsKernel task{};
    task.kernelType = aicpu::KERNEL_TYPE_AICPU_CUSTOM;
    EXPECT_EQ(
        AicpuEventProcess::GetInstance().ExecuteTsKernelTask(task, 0U, 0U, 0U, 0U, 0U),
        AICPU_SCHEDULE_ERROR_INNER_ERROR);
    MOCKER_CPP(&AicpuEventManager::SendResponse).stubs().will(returnValue(0));
    event_info event{};
    auto* const message = PtrToPtr<char, hwts_ts_task>(event.priv.msg);
    message->kernel_info.kernel_type = aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC;
    EXPECT_EQ(AicpuEventManager::GetInstance().ProcessHWTSKernelEvent(event, 0U), AICPU_SCHEDULE_OK);
}

TEST_F(CustomPrivTest, SupportedChipBoundaryUsesRealFeatureInitialization)
{
    const uint32_t chipTypes[] = {0U,        kChipBeforeAscend950, kAscend950,  kDavid121, kAscend350,
                                  kDavid122, kFutureChip,          kMaximumChip};
    for (const auto chip : chipTypes) {
        FeatureCtrl::Init(static_cast<int64_t>(chip) << kChipOffset, 0U);
        const bool supported = chip >= kAscend950;
        ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
        EXPECT_EQ(args_.retCode, supported ? kPrivilegeEnabledResult : kUnsupportedChipResult);
        EXPECT_EQ(FeatureCtrl::IsCustomOpPrivilegeEnabled(), supported);
    }
}

TEST_F(CustomPrivTest, VerificationOpenKeepsCustomProcess)
{
    GlobalMockObject::verify();
    MOCKER(CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled).stubs().will(returnValue(false));
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kVerificationNotClosedResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, VerificationEnabledTakesPriorityOnUnsupportedChip)
{
    FeatureCtrl::chipType_ = static_cast<ChipType>(kChipBeforeAscend950);
    GlobalMockObject::verify();
    MOCKER(CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled).expects(once()).will(returnValue(false));
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(args_.retCode, kVerificationNotClosedResult);
    EXPECT_FALSE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
}

TEST_F(CustomPrivTest, CustomKfcMailboxPreservesBlockInformation)
{
    event_info event{};
    auto* const message = PtrToPtr<char, hwts_ts_task>(event.priv.msg);
    message->kernel_info.kernel_type = aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC;
    constexpr uint32_t kBlockId = 3U;
    constexpr uint32_t kBlockNum = 8U;
    message->kernel_info.blockId = kBlockId;
    message->kernel_info.blockNum = kBlockNum;
    aicpu::HwtsTsKernel parsed{};
    uint32_t mailbox = 0U;
    uint64_t serial = 0U;
    uint32_t stream = 0U;
    uint64_t task = 0U;
    uint16_t dump = 0U;
    EXPECT_EQ(
        AicpuEventManager::GetInstance().HWTSKernelEventMessageParse(
            event, mailbox, parsed, serial, stream, task, dump),
        AICPU_SCHEDULE_OK);
    EXPECT_EQ(parsed.kernelType, aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC);
    EXPECT_EQ(parsed.kernelBase.cceKernel.blockId, kBlockId);
    EXPECT_EQ(parsed.kernelBase.cceKernel.blockNum, kBlockNum);
}

TEST_F(CustomPrivTest, NormalKfcDoesNotReadCustomOpPrivSwitch)
{
    MOCKER(FeatureCtrl::IsCustomOpPrivilegeEnabled).expects(never());
    MOCKER(aicpu::IsProfOpen).stubs().will(returnValue(false)).then(returnValue(true));
    MOCKER(aeCallInterface).expects(exactly(2)).will(returnValue(AICPU_SCHEDULE_OK));
    MOCKER_CPP(&AicpuEventManager::SendResponse).expects(exactly(2)).will(returnValue(0));
    MOCKER(AicpuUtil::SetProfData)
        .expects(once())
        .with(any(), checkWith(CheckKfcProfile<aicpu::KERNEL_TYPE_AICPU_KFC>), any());
    event_info event{};
    auto* const message = PtrToPtr<char, hwts_ts_task>(event.priv.msg);
    message->kernel_info.kernel_type = aicpu::KERNEL_TYPE_AICPU_KFC;
    EXPECT_EQ(AicpuEventManager::GetInstance().ProcessHWTSKernelEvent(event, 0U), AICPU_SCHEDULE_OK);
    EXPECT_EQ(AicpuEventManager::GetInstance().ProcessHWTSKernelEvent(event, 0U), AICPU_SCHEDULE_OK);
}

TEST_F(CustomPrivTest, CustomKfcDispatchPreservesResponseAndProfilingOnSuccessAndFailure)
{
    ASSERT_EQ(Control(1U), AICPU_SCHEDULE_OK);
    MOCKER(aicpu::GetAicpuRunMode).expects(never());
    MOCKER(aicpu::IsProfOpen).stubs().will(returnValue(true));
    MOCKER(aeCallInterface).expects(exactly(2)).will(invoke(CheckCustomDispatch));
    MOCKER(AicpuUtil::SetProfData)
        .expects(exactly(2))
        .with(any(), checkWith(CheckKfcProfile<aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC>), any());
    MOCKER_CPP(&AicpuEventManager::SendResponse)
        .expects(exactly(2))
        .with(any(), any(), checkWith(CheckCustomResponse))
        .will(returnValue(0));
    event_info event{};
    auto* const message = PtrToPtr<char, hwts_ts_task>(event.priv.msg);
    message->mailbox_id = kResponseMailbox;
    message->serial_no = kResponseSerial;
    message->kernel_info.kernel_type = aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC;
    message->kernel_info.blockId = kDispatchBlock;
    message->kernel_info.blockNum = kDispatchBlocks;
    for (const auto result : {AICPU_SCHEDULE_OK, AICPU_SCHEDULE_ERROR_INNER_ERROR}) {
        dispatchResult = result;
        EXPECT_EQ(AicpuEventManager::GetInstance().ProcessHWTSKernelEvent(event, 0U), AICPU_SCHEDULE_OK);
    }
}

TEST(CustomPrivPolicyTest, VerificationParserBoundary)
{
    const char* invalid[] = {
        "",
        "verify_flag=",
        "xverify_flag=0",
        "verify_flag=1",
        "verify_flag=-0",
        "verify_flag=0junk",
        "verify_flag=0\r",
        "verify_flag=0 ",
        "verify_flag=18446744073709551616",
        "verify_flag= 0"};
    for (const auto* text : invalid) {
        std::istringstream input(text);
        EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(input)) << text;
    }
    std::istringstream closed("other=value\nverify_flag=0\n");
    EXPECT_TRUE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(closed));
    std::istringstream padded("verify_flag=000");
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(padded));
    std::istringstream firstValueWins("verify_flag=1\nverify_flag=0\n");
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(firstValueWins));
    std::istringstream unreadable;
    unreadable.setstate(std::ios::badbit);
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(unreadable));
    std::istringstream failed;
    failed.setstate(std::ios::failbit);
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(failed));
    std::istringstream tenthLine("line1\nline2\nline3\nline4\nline5\nline6\nline7\nline8\nline9\nverify_flag=0\n");
    EXPECT_TRUE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(tenthLine));
    std::istringstream eleventhLine(
        "line1\nline2\nline3\nline4\nline5\nline6\nline7\nline8\nline9\nline10\nverify_flag=0\n");
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::ParseVerifyFlag(eleventhLine));
    EXPECT_FALSE(CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled(UINT32_MAX));
}

} // namespace
} // namespace AicpuSchedule
