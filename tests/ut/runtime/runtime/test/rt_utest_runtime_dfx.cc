/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <memory>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"

#define private public
#define protected public
#include "runtime.hpp"
#include "device.hpp"
#include "program.hpp"
#include "module.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "osal.hpp"
#include "global_state_manager.hpp"
#include "common/thread_local_container.hpp"
#include "common/rt_utest_context_reset_helper.hpp"
#undef private
#undef protected

using namespace testing;
using namespace cce::runtime;

namespace {
rtError_t StubReadFaultEventHbm(
    const int32_t deviceId, uint32_t timeout, const rtDmsEventFilter* filter, rtDmsFaultEvent* dmsEvent)
{
    (void)deviceId;
    (void)timeout;
    (void)filter;
    dmsEvent->eventId = HBM_ECC_NOTIFY_EVENT_ID;
    dmsEvent->deviceId = 0U;
    dmsEvent->assertion = 1U;
    return RT_ERROR_NONE;
}
rtError_t StubGetPageFaultCountHigh(const uint32_t deviceId, uint32_t* const value)
{
    (void)deviceId;
    *value = 6000U;
    return RT_ERROR_NONE;
}
} // namespace

class RtUtestRuntimeDfx : public testing::Test {
protected:
    void SetUp() override
    {
        rt_ = Runtime::Instance();
        ASSERT_NE(rt_, nullptr);
        (void)rtSetDevice(0);
        rt_->DestroyReportRasThread();
        originChipType_ = rt_->GetChipType();
        rt_->moduleBackupList_.clear();
        rt_->hbmRasThreadRunFlag_ = false;
        rt_->hbmRasProcFlag_ = HBM_RAS_WORKING;
        rt_->pageFaultSupportFlag_ = false;
    }

    void TearDown() override
    {
        rt_->DestroyReportRasThread();
        rt_->moduleBackupList_.clear();
        rt_->hbmRasThreadRunFlag_ = false;
        rt_->hbmRasProcFlag_ = HBM_RAS_WORKING;
        rt_->pageFaultSupportFlag_ = false;
        rt_->SetChipType(originChipType_);
        GlobalContainer::SetRtChipType(originChipType_);
        GlobalMockObject::verify();
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
    }

    Runtime* rt_ = nullptr;
    rtChipType_t originChipType_ = CHIP_END;
};

TEST_F(RtUtestRuntimeDfx, SaveModuleDataInfoToList_BinAlignAddrAdded)
{
    PlainProgram prog;
    uint32_t dummy = 0U;
    prog.SetBinAlignBaseAddr(&dummy, 0U);

    EXPECT_EQ(rt_->SaveModuleDataInfoToList(&prog), RT_ERROR_NONE);
    EXPECT_FALSE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfx, SaveModuleAicpuInfo_AddsSoAndKernelNames)
{
    Device* device = rt_->GetDevice(0U, 0U);
    ASSERT_NE(device, nullptr);
    Module module(device);
    uint32_t soName = 0U;
    uint32_t kernelName = 0U;
    module.soNamesBaseAddr_ = &soName;
    module.soNamesSize_ = sizeof(soName);
    module.kernelNamesBaseAddr_ = &kernelName;
    module.kernelNamesSize_ = sizeof(kernelName);

    EXPECT_EQ(rt_->SaveModuleAicpuInfo(&module, 0U, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(rt_->moduleBackupList_.size(), 2U);
}

TEST_F(RtUtestRuntimeDfx, SaveModule_EmptyProgramPool)
{
    EXPECT_EQ(rt_->SaveModule(), RT_ERROR_NONE);
    EXPECT_TRUE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfx, SaveModule_ClearsExistingBackupBeforeSave)
{
    rt_->moduleBackupList_.push_back(std::make_unique<Runtime::ModuleMemInfo>());

    EXPECT_EQ(rt_->SaveModule(), RT_ERROR_NONE);
    EXPECT_TRUE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfx, SaveModelAllDataToHost_MemCopySuccess)
{
    rt_->moduleBackupList_.push_back(
        std::make_unique<Runtime::ModuleMemInfo>(0U, 16U, reinterpret_cast<const void*>(0x1000U), nullptr, false));
    Driver* driver = rt_->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(rt_->SaveModelAllDataToHost(), RT_ERROR_NONE);
    EXPECT_FALSE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfx, SaveModelAllDataToHost_MemCopyFailedClearsBackup)
{
    rt_->moduleBackupList_.push_back(
        std::make_unique<Runtime::ModuleMemInfo>(0U, 16U, reinterpret_cast<const void*>(0x1000U), nullptr, false));
    Driver* driver = rt_->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(rt_->SaveModelAllDataToHost(), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(rt_->moduleBackupList_.empty());
}

TEST_F(RtUtestRuntimeDfx, ReportHBMRasProc_WaitProcCallsProcHBMRas)
{
    rt_->hbmRasProcFlag_ = HBM_RAS_WAIT_PROC;
    rt_->hbmRasThreadRunFlag_ = false;

    rt_->ReportHBMRasProc();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_WORKING);
}

TEST_F(RtUtestRuntimeDfx, ReportHBMRasProc_WaitProcDeviceAbort)
{
    Device* device = rt_->GetDevice(0U, 0U);
    ASSERT_NE(device, nullptr);
    const rtError_t originStatus = device->GetDeviceStatus();
    device->SetDeviceStatus(RT_ERROR_DEVICE_TASK_ABORT);
    rt_->rasInfo_.devId = 0U;
    rt_->hbmRasProcFlag_ = HBM_RAS_WAIT_PROC;
    rt_->hbmRasThreadRunFlag_ = true;

    rt_->ReportHBMRasProc();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_WORKING);
    device->SetDeviceStatus(originStatus);
}

TEST_F(RtUtestRuntimeDfx, ProcPageFault_DisablesPageFaultSupport)
{
    Device* device = rt_->GetDevice(0U, 0U);
    ASSERT_NE(device, nullptr);
    rt_->pageFaultSupportFlag_ = true;

    rt_->ProcPageFault(device, 1U);

    EXPECT_FALSE(rt_->pageFaultSupportFlag_);
}

TEST_F(RtUtestRuntimeDfx, ReportHBMRasProc_ReadFaultEventNoResources)
{
    MOCKER(NpuDriver::ReadFaultEvent).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));

    rt_->ReportHBMRasProc();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_END);
}

TEST_F(RtUtestRuntimeDfx, ReportHBMRasProc_ReadFaultEventNotSupport)
{
    MOCKER(NpuDriver::ReadFaultEvent).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    rt_->ReportHBMRasProc();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_NOT_SUPPORT);
}

TEST_F(RtUtestRuntimeDfx, ReportHBMRasProc_ReadFaultEventHbmEnterWaitProc)
{
    MOCKER(NpuDriver::ReadFaultEvent).stubs().will(invoke(StubReadFaultEventHbm));

    rt_->ReportHBMRasProc();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_WAIT_PROC);
}

TEST_F(RtUtestRuntimeDfx, ReportRasRun_UnsupportedChipReturns)
{
    rt_->SetChipType(CHIP_END);
    GlobalContainer::SetRtChipType(CHIP_END);

    rt_->ReportRasRun();

    EXPECT_EQ(rt_->hbmRasProcFlag_.load(), HBM_RAS_WORKING);
    EXPECT_FALSE(rt_->hbmRasThreadRunFlag_.load());
}

TEST_F(RtUtestRuntimeDfx, ReportPageFaultProc_ExceedThresholdCallsProcPageFault)
{
    Device* device = rt_->GetDevice(0U, 0U);
    ASSERT_NE(device, nullptr);
    device->SetPageFaultBaseCnt(1U);
    device->SetPageFaultBaseTime(0U);
    rt_->pageFaultSupportFlag_ = true;
    MOCKER(NpuDriver::GetPageFaultCount).stubs().will(invoke(StubGetPageFaultCountHigh));

    rt_->ReportPageFaultProc();

    EXPECT_FALSE(rt_->pageFaultSupportFlag_);
}

TEST_F(RtUtestRuntimeDfx, CreateReportRasThread_AllocFailure)
{
    MOCKER(OsalFactory::CreateThread).stubs().will(returnValue(static_cast<Thread*>(nullptr)));

    EXPECT_EQ(rt_->CreateReportRasThread(), RT_ERROR_MEMORY_ALLOCATION);
    EXPECT_EQ(rt_->hbmRasThread_, nullptr);
}
