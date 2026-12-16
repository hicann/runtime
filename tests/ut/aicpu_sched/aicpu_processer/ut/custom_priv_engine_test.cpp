/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <filesystem>
#include <map>
#include <string>

#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "aicpu_context.h"
#include "custom_priv_probe.h"
#define private public
#define protected public
#include "ae_so_manager.hpp"
#include "ae_kernel_lib_aicpu.hpp"
#include "ae_kernel_lib_aicpu_kfc.h"
#undef protected
#undef private

namespace {
constexpr uint32_t kProbeInput = 41U;
constexpr uint32_t kProbeOutput = kProbeInput + 1U;
constexpr uint32_t kProbeBlockId = 3U;
constexpr uint32_t kProbeBlockNum = 8U;
constexpr uint32_t kProbeVfId = 7U;
constexpr uint32_t kPathDeviceId = 2U;
constexpr uint32_t kPathHostPid = 1234U;
constexpr uint32_t kFirstVirtualVfId = 32U;
constexpr uint32_t kSecondVirtualVfId = 33U;
constexpr uint32_t kLastVirtualVfId = 63U;
constexpr uint32_t kFirstNonVirtualVfId = 64U;
uint32_t observedBlock = 0U;
uint32_t observedCount = 0U;
uint32_t pathVfId = 0U;

aicpu::status_t SocketMode(uint32_t& mode)
{
    mode = aicpu::PROCESS_SOCKET_MODE;
    return aicpu::AICPU_ERROR_NONE;
}

aicpu::status_t PcieMode(uint32_t& mode)
{
    mode = aicpu::PROCESS_PCIE_MODE;
    return aicpu::AICPU_ERROR_NONE;
}

uint32_t PathVfId() { return pathVfId; }

aicpu::status_t PathContext(aicpu::aicpuContext_t* context)
{
    *context = {};
    context->deviceId = kPathDeviceId;
    context->hostPid = kPathHostPid;
    return aicpu::AICPU_ERROR_NONE;
}

aicpu::status_t BlockInfo(uint32_t block, uint32_t count)
{
    observedBlock = block;
    observedCount = count;
    return aicpu::AICPU_ERROR_NONE;
}

class CustomPrivEngineTest : public testing::Test {
protected:
    void SetUp() override
    {
        MOCKER(aicpu::GetAicpuRunMode).stubs().will(invoke(SocketMode));
        MOCKER(aicpu::SetBlockIdxAndBlockNum).stubs().will(invoke(BlockInfo));
        for (const auto* name : {"HOME", "ASCEND_AICPU_KERNEL_PATH", "ASCEND_CUST_AICPU_KERNEL_CACHE_PATH"}) {
            const auto* value = getenv(name);
            savedEnv_[name] = {value != nullptr, value == nullptr ? "" : value};
            ASSERT_EQ(unsetenv(name), 0);
        }
        root_ = std::filesystem::current_path() / ("cp1_custom_" + std::to_string(getpid()));
        std::filesystem::create_directories(root_);
        ASSERT_EQ(setenv("HOME", root_.c_str(), 1), 0);
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        for (const auto& entry : savedEnv_) {
            if (entry.second.first) {
                EXPECT_EQ(setenv(entry.first.c_str(), entry.second.second.c_str(), 1), 0);
            } else {
                EXPECT_EQ(unsetenv(entry.first.c_str()), 0);
            }
        }
        std::filesystem::remove_all(root_);
    }

    void Install(cce::MultiSoManager& manager, const char* name)
    {
        ASSERT_EQ(manager.Init(), AE_STATUS_SUCCESS);
        std::string directory;
        ASSERT_EQ(manager.GetCustSoPath(directory), AE_STATUS_SUCCESS);
        std::filesystem::create_directories(directory);
        std::filesystem::copy_file(
            CUSTOM_PRIV_PROBE_FIRST, std::filesystem::path(directory) / name,
            std::filesystem::copy_options::overwrite_existing);
    }

    aicpu::HwtsCceKernel Task(const char* name, CustomPrivProbeResult& output)
    {
        aicpu::HwtsCceKernel task{};
        task.kernelSo = PtrToValue(name);
        task.kernelName = PtrToValue("CustomPrivProbe");
        task.paramBase = PtrToValue(&output);
        task.blockId = kProbeBlockId;
        task.blockNum = kProbeBlockNum;
        return task;
    }

    std::filesystem::path root_;
    std::map<std::string, std::pair<bool, std::string>> savedEnv_;
};

TEST_F(CustomPrivEngineTest, BothTypesLoadAndExecuteRealSoInCurrentProcess)
{
    cce::AIKernelsLibAiCpu regular;
    cce::AIKernelsLibAiCpuKFC kfc;
    const char* const soName = "libcp1_probe.so";
    Install(regular.soMngr_, soName);
    Install(kfc.soMngr_, soName);
    CustomPrivProbeResult output{kProbeInput, 0U, 0};
    auto task = Task(soName, output);
    EXPECT_EQ(regular.CallKernelApi(aicpu::KERNEL_TYPE_AICPU_CUSTOM, &task), AE_STATUS_SUCCESS);
    EXPECT_EQ(output.output, kProbeOutput);
    EXPECT_EQ(output.pid, getpid());
    output.output = 0U;
    EXPECT_EQ(kfc.CallKernelApi(aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC, &task), AE_STATUS_SUCCESS);
    EXPECT_EQ(output.output, kProbeOutput);
    EXPECT_EQ(output.pid, getpid());
    EXPECT_EQ(observedBlock, kProbeBlockId);
    EXPECT_EQ(observedCount, kProbeBlockNum);
    EXPECT_EQ(regular.soMngr_.soCacher_.count(soName), 1U);
    EXPECT_EQ(kfc.soMngr_.soCacher_.count(soName), 1U);
}

TEST_F(CustomPrivEngineTest, LoadAndSymbolFailuresAreReported)
{
    cce::MultiSoManager manager;
    Install(manager, "libcp1_good.so");
    EXPECT_NE(manager.LoadSo(aicpu::KERNEL_TYPE_AICPU_CUSTOM, "../escape.so"), AE_STATUS_SUCCESS);
    EXPECT_NE(manager.LoadSo(aicpu::KERNEL_TYPE_AICPU_CUSTOM_KFC, "libcp1_missing.so"), AE_STATUS_SUCCESS);
    void* function = nullptr;
    EXPECT_NE(
        manager.GetApi(aicpu::KERNEL_TYPE_AICPU_CUSTOM, "libcp1_good.so", "MissingPrivSymbol", &function),
        AE_STATUS_SUCCESS);
    EXPECT_EQ(function, nullptr);
}

TEST_F(CustomPrivEngineTest, CustomSessionPathKeepsDeviceVfAndHostIdentity)
{
    cce::MultiSoManager manager;
    ASSERT_EQ(manager.Init(), AE_STATUS_SUCCESS);
    constexpr uint32_t kDeviceId = 2U;
    constexpr uint32_t kHostPid = 1234U;
    MOCKER(aicpu::GetUniqueVfId).stubs().will(returnValue(kProbeVfId));
    aicpu::aicpuContext_t context{};
    context.deviceId = kDeviceId;
    context.hostPid = kHostPid;
    MOCKER(aicpu::aicpuGetContext)
        .stubs()
        .with(outBoundP(&context, sizeof(context)))
        .will(returnValue(aicpu::AICPU_ERROR_NONE));
    std::string directory;
    ASSERT_EQ(manager.GetCustSoPath(directory), AE_STATUS_SUCCESS);
    const std::string session = "cust_aicpu_" + std::to_string(kDeviceId) + "_" + std::to_string(kProbeVfId) + "_" +
                                std::to_string(kHostPid) + "/";
    EXPECT_EQ(directory, root_.string() + std::to_string(kProbeVfId) + "/" + session);
}

TEST(CustomPrivPathTest, PcieLoaderMatchesSchedulerSessionLayout)
{
    MOCKER(aicpu::GetAicpuRunMode).stubs().will(invoke(PcieMode));
    MOCKER(aicpu::GetUniqueVfId).stubs().will(invoke(PathVfId));
    MOCKER(aicpu::aicpuGetContext).stubs().will(invoke(PathContext));
    cce::MultiSoManager manager;
    const std::map<uint32_t, std::string> roots = {
        {0U, "/home/CustAiCpuUser/"},
        {kProbeVfId, "/home/CustAiCpuUser7/"},
        {kFirstVirtualVfId, "/home/CustAiCpuUser1/"},
        {kSecondVirtualVfId, "/home/CustAiCpuUser2/"},
        {39U, "/home/CustAiCpuUser8/"},
        {48U, "/home/CustAiCpuUser9/"},
        {55U, "/home/CustAiCpuUser16/"},
        {kLastVirtualVfId, "/home/CustAiCpuUser24/"},
        {kFirstNonVirtualVfId, "/home/CustAiCpuUser64/"},
    };
    for (const auto& entry : roots) {
        pathVfId = entry.first;
        std::string directory;
        ASSERT_EQ(manager.GetCustSoPath(directory), AE_STATUS_SUCCESS);
        const std::string session = "cust_aicpu_" + std::to_string(kPathDeviceId) + "_" + std::to_string(pathVfId) +
                                    "_" + std::to_string(kPathHostPid) + "/";
        EXPECT_EQ(directory, entry.second + session);
    }
    GlobalMockObject::verify();
}
} // namespace

namespace aicpu {
status_t SetBlockIdxAndBlockNum(uint32_t block, uint32_t count) { return BlockInfo(block, count); }
} // namespace aicpu
