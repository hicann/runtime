/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <sys/stat.h>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "aicpu_context.h"
#include "custom_priv_probe.h"
#define private public
#define protected public
#include "aicpusd_cust_so_manager.h"
#include "hwts_kernel_cust_so.h"
#include "aicpusd_feature_ctrl.h"
#include "aicpusd_event_manager.h"
#include "aicpusd_event_process.h"
#include "ae_kernel_lib_aicpu.hpp"
#include "ae_kernel_lib_aicpu_kfc.h"
#undef protected
#undef private

namespace {
using AicpuSchedule::AicpuCustSoManager;
using AicpuSchedule::AicpuDrvManager;
using AicpuSchedule::ChipType;
using AicpuSchedule::FeatureCtrl;
constexpr uint32_t kFlowDeviceId = 2U;
constexpr uint32_t kFlowVfId = 7U;
constexpr uint32_t kAscend950 = 15U;
constexpr pid_t kFlowHostPid = 1234;
aicpu::status_t PcieMode(uint32_t& mode)
{
    mode = aicpu::PROCESS_PCIE_MODE;
    return aicpu::AICPU_ERROR_NONE;
}
aicpu::status_t LocalContext(aicpu::aicpuContext_t* context)
{
    *context = {.deviceId = kFlowDeviceId, .tsId = 0U, .hostPid = kFlowHostPid, .vfId = kFlowVfId};
    return aicpu::AICPU_ERROR_NONE;
}

class CustomPrivFlowTest : public testing::Test {
protected:
    void SetUp() override
    {
        root_ = std::filesystem::current_path() / ("cp1_flow_" + std::to_string(getpid()));
        std::filesystem::create_directories(root_);
        SaveManagerState();
        SaveDriverState();
        ConfigureDriverState();
        savedChipType_ = static_cast<uint32_t>(FeatureCtrl::chipType_);
        FeatureCtrl::chipType_ = static_cast<ChipType>(kAscend950);
        EnablePolicy();
        MOCKER(aicpu::GetAicpuRunMode).stubs().will(invoke(PcieMode));
        MOCKER(aicpu::aicpuGetContext).stubs().will(invoke(LocalContext));
        MOCKER(aicpu::GetUniqueVfId).stubs().will(returnValue(kFlowVfId));
        MOCKER(halGrpQuery).expects(never());
        MOCKER(cce::SingleSoManager::GetRealCustSoPath).stubs().will(returnValue(root_.string() + "/lib/"));
        regular_ = cce::AIKernelsLibAiCpu::GetInstance();
        kfc_ = cce::AIKernelsLibAiCpuKFC::GetInstance();
        ASSERT_NE(regular_, nullptr);
        ASSERT_NE(kfc_, nullptr);
        ConfigurePaths(regular_->soMngr_);
        ConfigurePaths(kfc_->soMngr_);
        manager_.runMode_ = aicpu::PROCESS_PCIE_MODE;
        manager_.schedMode_ = SCHED_MODE_INTERRUPT;
        manager_.custSoRootPath_ = root_.string() + "/";
        std::string loaderDirectory;
        ASSERT_EQ(regular_->soMngr_.GetCustSoPath(loaderDirectory), AE_STATUS_SUCCESS);
        manager_.custSoDirName_ = manager_.GetPathForCustAicpuSoftLink();
        ASSERT_EQ(manager_.custSoDirName_, loaderDirectory);
        manager_.hashCalculator_.SetSoRootPath(manager_.custSoRootPath_);
        manager_.fileLocker_.InitFileLocker(manager_.custSoRootPath_ + "lib_locker");
        std::ifstream file(CUSTOM_PRIV_PROBE_FIRST, std::ios::binary);
        content_.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        ASSERT_FALSE(content_.empty());
        for (size_t index = 0U; index < names_.size(); ++index) {
            entries_[index] = {
                PtrToValue(content_.data()), static_cast<uint32_t>(content_.size()), PtrToValue(names_[index].data()),
                static_cast<uint32_t>(names_[index].size())};
        }
    }
    void TearDown() override
    {
        if (kfc_ != nullptr) {
            kfc_->apiCacher_.clear();
            ClearCache(kfc_->soMngr_);
        }
        if (regular_ != nullptr) {
            ClearCache(regular_->soMngr_);
        }
        RestoreManagerState();
        RestoreDriverState();
        FeatureCtrl::chipType_ = static_cast<ChipType>(savedChipType_);
        (void)FeatureCtrl::SetCustomOpPrivilegeEnabled(false);
        GlobalMockObject::verify();
        std::filesystem::remove_all(root_);
    }
    void SaveManagerState()
    {
        savedRoot_ = manager_.custSoRootPath_;
        savedDirectory_ = manager_.custSoDirName_;
        savedRunMode_ = manager_.runMode_;
        savedSchedMode_ = manager_.schedMode_;
        savedHash_ = manager_.hashCalculator_;
        savedLocker_ = manager_.fileLocker_.locker_;
    }
    void SaveDriverState()
    {
        savedDeviceVec_ = driver_.deviceVec_;
        savedHostPid_ = driver_.hostPid_;
        savedVfId_ = driver_.vfId_;
        savedUniqueVfId_ = driver_.uniqueVfId_;
        savedDriverInit_ = driver_.isInit_;
    }
    void ConfigureDriverState()
    {
        driver_.deviceVec_ = {kFlowDeviceId};
        driver_.hostPid_ = kFlowHostPid;
        driver_.vfId_ = kFlowVfId;
        driver_.uniqueVfId_ = kFlowVfId;
        driver_.isInit_ = true;
    }
    void EnablePolicy()
    {
        MOCKER(FeatureCtrl::GetAicpuSchedMode).stubs().will(returnValue(SCHED_MODE_INTERRUPT));
        MOCKER(AicpuSchedule::CustomOpPrivSwitchTsKernel::IsOpSignatureVerificationDisabled)
            .stubs()
            .will(returnValue(true));
        CustomOpPrivSwitchArgs args{};
        args.switchFlag = 1U;
        aicpu::HwtsTsKernel control{};
        control.kernelBase.cceKernel.paramBase = PtrToValue(&args);
        AicpuSchedule::CustomOpPrivSwitchTsKernel kernel;
        ASSERT_EQ(kernel.Compute(control), AicpuSchedule::AICPU_SCHEDULE_OK);
        ASSERT_EQ(args.retCode, 0U);
        ASSERT_TRUE(FeatureCtrl::IsCustomOpPrivilegeEnabled());
    }
    void RestoreManagerState()
    {
        manager_.custSoRootPath_ = savedRoot_;
        manager_.custSoDirName_ = savedDirectory_;
        manager_.runMode_ = savedRunMode_;
        manager_.schedMode_ = savedSchedMode_;
        manager_.hashCalculator_ = savedHash_;
        if (manager_.fileLocker_.locker_ != savedLocker_) {
            (void)close(manager_.fileLocker_.locker_);
        }
        manager_.fileLocker_.locker_ = savedLocker_;
    }
    void RestoreDriverState()
    {
        driver_.deviceVec_ = savedDeviceVec_;
        driver_.hostPid_ = savedHostPid_;
        driver_.vfId_ = savedVfId_;
        driver_.uniqueVfId_ = savedUniqueVfId_;
        driver_.isInit_ = savedDriverInit_;
    }
    void ConfigurePaths(cce::MultiSoManager& manager)
    {
        manager.custKernelPath_ = root_.string() + "/";
        manager.runMode_ = aicpu::PROCESS_PCIE_MODE;
    }
    void ClearCache(cce::MultiSoManager& manager)
    {
        for (const auto& entry : manager.soCacher_) {
            delete entry.second;
        }
        manager.soCacher_.clear();
        manager.custKernelPath_.clear();
    }
    void CheckLinks() const
    {
        for (const auto& name : names_) {
            const std::filesystem::path link = manager_.custSoDirName_ + name;
            EXPECT_TRUE(std::filesystem::is_symlink(link));
            EXPECT_EQ(std::filesystem::file_size(link), content_.size());
            const std::filesystem::path target = std::filesystem::read_symlink(link);
            EXPECT_EQ(target.parent_path(), root_ / "lib");
            const std::string suffix = "." + std::to_string(kFlowDeviceId) + "." + std::to_string(kFlowVfId) + "." +
                                       std::to_string(kFlowHostPid);
            EXPECT_NE(target.filename().string().find(suffix), std::string::npos);
            EXPECT_EQ(std::filesystem::canonical(link), std::filesystem::canonical(target));
            struct stat metadata {};
            ASSERT_EQ(stat(link.c_str(), &metadata), 0);
            constexpr mode_t kPermissionMask = 0777U;
            constexpr mode_t kExpectedPermission = 0640U;
            EXPECT_EQ(metadata.st_mode & kPermissionMask, kExpectedPermission);
        }
    }
    void ExecuteBothTypes()
    {
        constexpr uint32_t kInput = 41U;
        CustomPrivProbeResult output{kInput, 0U, 0};
        aicpu::HwtsTsKernel task{};
        task.kernelBase.cceKernel.kernelName = PtrToValue("CustomPrivProbe");
        task.kernelBase.cceKernel.paramBase = PtrToValue(&output);
        task.kernelBase.cceKernel.blockNum = 1U;
        event_info event{};
        size_t nameIndex = 0U;
        for (const auto type : {aicpu::KERNEL_TYPE_AICPU_CUSTOM, aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC}) {
            task.kernelType = type;
            task.kernelBase.cceKernel.kernelSo = PtrToValue(names_[nameIndex].data());
            output.output = 0U;
            const int32_t ret = (type == aicpu::KERNEL_TYPE_AICPU_CUSTOM) ?
                                    AicpuSchedule::AicpuEventProcess::GetInstance().ExecuteTsKernelTask(
                                        task, 0U, 0U, 0U, 1U, nameIndex + 1U) :
                                    AicpuSchedule::AicpuEventManager::GetInstance().ExecuteHWTSKFCEventTask(
                                        event, task, 0U, 1U, nameIndex + 1U);
            ASSERT_EQ(ret, AicpuSchedule::AICPU_SCHEDULE_OK);
            EXPECT_EQ(output.output, kInput + 1U);
            EXPECT_EQ(output.pid, getpid());
            aicpusd_run_info(
                "Custom AICPU kernel executed in the AICPU process, kernelType[%u], probePid[%d], "
                "currentPid[%d], output[%u].",
                static_cast<uint32_t>(type), output.pid, static_cast<int32_t>(getpid()), output.output);
            ++nameIndex;
        }
    }
    std::filesystem::path root_;
    AicpuCustSoManager& manager_ = AicpuCustSoManager::GetInstance();
    AicpuDrvManager& driver_ = AicpuDrvManager::GetInstance();
    std::string savedRoot_;
    std::string savedDirectory_;
    aicpu::AicpuRunMode savedRunMode_ = aicpu::INVALID_MODE;
    AicpuSchedMode savedSchedMode_ = SCHED_MODE_INTERRUPT;
    AicpuSchedule::HashCalculator savedHash_;
    int32_t savedLocker_ = -1;
    std::vector<uint32_t> savedDeviceVec_;
    pid_t savedHostPid_ = 0;
    uint32_t savedVfId_ = 0U;
    uint32_t savedUniqueVfId_ = 0U;
    uint32_t savedChipType_ = 0U;
    bool savedDriverInit_ = false;
    cce::AIKernelsLibAiCpu* regular_ = nullptr;
    cce::AIKernelsLibAiCpuKFC* kfc_ = nullptr;
    std::vector<char> content_;
    static constexpr size_t kLibraryCount = 2U;
    std::array<std::string, kLibraryCount> names_{"libcp1_flow_single.so", "libcp1_flow_batch.so"};
    std::array<LoadOpFromBufArgs, kLibraryCount> entries_{};
};

TEST_F(CustomPrivFlowTest, RestoreSingleAndBatchExecuteBothTypesAndDeleteByOriginalCommand)
{
    aicpu::HwtsTsKernel control{};
    control.kernelBase.cceKernel.kernelName = PtrToValue("loadOpFromBuf");
    control.kernelBase.cceKernel.paramBase = PtrToValue(&entries_[0]);
    AicpuSchedule::LoadOpFromBuffTsKernel single;
    ASSERT_EQ(single.Compute(control), AicpuSchedule::AICPU_SCHEDULE_OK);
    ASSERT_EQ(regular_->soMngr_.soCacher_.size(), 1U);
    EXPECT_EQ(regular_->soMngr_.soCacher_.count(names_[0]), 1U);
    BatchLoadOpFromBufArgs batchArgs{static_cast<uint32_t>(entries_.size()), PtrToValue(entries_.data())};
    control.kernelBase.cceKernel.kernelName = PtrToValue("batchLoadsoFrombuf");
    control.kernelBase.cceKernel.paramBase = PtrToValue(&batchArgs);
    AicpuSchedule::BatchLoadSoFromBuffTsKernel batch;
    ASSERT_EQ(batch.Compute(control), AicpuSchedule::AICPU_SCHEDULE_OK);
    ASSERT_EQ(regular_->soMngr_.soCacher_.size(), names_.size());
    for (const auto& name : names_) {
        EXPECT_EQ(regular_->soMngr_.soCacher_.count(name), 1U);
    }
    CheckLinks();
    ExecuteBothTypes();
    AicpuSchedule::DeleteCustOpTsKernel remove;
    ASSERT_EQ(remove.Compute(control), AicpuSchedule::AICPU_SCHEDULE_OK);
    for (const auto& name : names_) {
        EXPECT_FALSE(std::filesystem::exists(manager_.custSoDirName_ + name));
    }
}
} // namespace
