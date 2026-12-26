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
#include <map>
#include <string>
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "dev_info_manage.h"
#include "soc_info.h"
#define private public
#include "raw_device.hpp"
#undef private
#include "npu_driver_dcache_lock.hpp"
#include "ini_parse_utils.h"
#include "api_impl_david.hpp"
#include "context.hpp"
#include "driver.hpp"
#include "runtime.hpp"
#include "../../common/rt_utest_context_reset_helper.hpp"

using namespace cce::runtime;

extern int32_t stubPlatformManagerV2GetSocSpec(
    const std::string& socVersion, const std::string& label, const std::string& key, std::string& value);

namespace {
int32_t GetDebugMemorySocSpec(
    const std::string& socVersion, const std::string& label, const std::string& key, std::string& value)
{
    if ((label != "AICoreSpec") || (socVersion == "missing")) {
        return RT_ERROR_NOT_FOUND;
    }
    if (socVersion == "query_error") {
        return RT_ERROR_INVALID_VALUE;
    }
    // Synthetic capacities distinguish each platform; these are not hardware specifications.
    if ((socVersion == "arch9202") || (socVersion == "david")) {
        const std::map<std::string, std::string> sizes = {
            {"l0_a_size", (socVersion == "david") ? "32768" : "131072"},
            {"l0_b_size", (socVersion == "david") ? "131072" : "32768"},
            {"l0_c_size", (socVersion == "david") ? "524288" : "393216"},
            {"l1_size", (socVersion == "david") ? "1048576" : "262144"},
            {"ub_size", (socVersion == "david") ? "253952" : "196608"}};
        const auto it = sizes.find(key);
        if (it == sizes.end()) {
            return RT_ERROR_NOT_FOUND;
        }
        value = it->second;
    } else if (socVersion == "partial") {
        if (key != "ub_size") {
            return RT_ERROR_NOT_FOUND;
        }
        value = "196608";
    } else {
        value = socVersion;
    }
    return RT_ERROR_NONE;
}

} // namespace

namespace {
uint64_t g_dcacheAllocSize = 0ULL;

static rtError_t StubGetChipTypeFromPlatform(const char_t* const socName, rtChipType_t& chipType)
{
    (void)socName;
    chipType = CHIP_CLOUD_V6;
    return RT_ERROR_NONE;
}

rtError_t StubAllocAddrForDcache(const uint32_t deviceId, void*& dcacheAddr, const uint64_t size, void*& drvHandle)
{
    UNUSED(deviceId);
    UNUSED(dcacheAddr);
    UNUSED(drvHandle);
    g_dcacheAllocSize = size;
    return RT_ERROR_NONE;
}
} // namespace

class Arch9202DieTest : public testing::Test {
protected:
    void SetUp() override
    {
        GlobalMockObject::reset();
        MOCKER(GetChipTypeFromPlatform).stubs().will(invoke(StubGetChipTypeFromPlatform));
        g_dcacheAllocSize = 0ULL;
    }

    void TearDown() override
    {
        if (runtime_ != nullptr) {
            ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
            runtime_->SetDisableThread(savedDisableThread_);
        }
        GlobalMockObject::verify();
    }

    void InitDebugMemoryDevice()
    {
        runtime_ = static_cast<Runtime*>(Runtime::Instance());
        savedDisableThread_ = runtime_->GetDisableThread();
        runtime_->SetDisableThread(true);
        ASSERT_EQ(rtSetDevice(0), ACL_RT_SUCCESS);
        Context* const ctx = runtime_->CurrentContext();
        ASSERT_NE(ctx, nullptr);
        ASSERT_NE(ctx->Device_(), nullptr);
        ASSERT_EQ(ctx->Device_()->GetChipType(), CHIP_CLOUD_V6);
    }

    void CheckStackAllocSize(const uint8_t dieNum, const uint64_t expectedSize)
    {
        DevProperties props = {};
        ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, props), RT_ERROR_NONE);

        RawDevice device(0U);
        device.RefreshDevProperties(props);
        device.davidDieNum_ = dieNum;
        MOCKER(AllocAddrForDcache).expects(once()).will(invoke(StubAllocAddrForDcache));

        ASSERT_EQ(device.AllocStackPhyBaseDavid(), RT_ERROR_NONE);
        EXPECT_EQ(g_dcacheAllocSize, expectedSize);
    }

private:
    Runtime* runtime_ = nullptr;
    bool savedDisableThread_ = false;
};

namespace {
struct AtomicTopology {
    bool host;
    int64_t connection;
    bool supported;
};

void QueryAtomicCapabilities(
    AtomicTopology topology, const rtAtomicOperation* operations, uint32_t count, uint32_t* caps)
{
    Runtime* const runtime = Runtime::Instance();
    ASSERT_NE(runtime, nullptr);
    ASSERT_EQ(runtime->GetChipType(), CHIP_CLOUD_V6);
    Driver* const driver = runtime->driverFactory_.GetDriver(NPU_DRIVER);
    ASSERT_NE(driver, nullptr);

    if (topology.host) {
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topology.connection, sizeof(int64_t)))
            .will(returnValue(RT_ERROR_NONE));
        ASSERT_EQ(rtDeviceGetHostAtomicCapabilities(caps, operations, count, 0), ACL_RT_SUCCESS);
    } else {
        MOCKER_CPP_VIRTUAL(driver, &Driver::GetPairDevicesInfo)
            .stubs()
            .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&topology.connection, sizeof(int64_t)))
            .will(returnValue(RT_ERROR_NONE));
        ASSERT_EQ(rtDeviceGetP2PAtomicCapabilities(caps, operations, count, 0, 1), ACL_RT_SUCCESS);
    }
}

class Arch9202AtomicTest : public Arch9202DieTest, public testing::WithParamInterface<AtomicTopology> {};

TEST_P(Arch9202AtomicTest, ReturnsCapabilitiesInRequestOrder)
{
    // Query all operations, including sparse IDs and a repeated DMA_ADD.
    constexpr rtAtomicOperation operations[] = {
        RT_ATOMIC_OPERATION_DMA_ADD,
        RT_ATOMIC_OPERATION_INTEGER_ADD,
        RT_ATOMIC_OPERATION_INTEGER_MIN,
        RT_ATOMIC_OPERATION_INTEGER_MAX,
        RT_ATOMIC_OPERATION_INTEGER_INCREMENT,
        RT_ATOMIC_OPERATION_INTEGER_DECREMENT,
        RT_ATOMIC_OPERATION_AND,
        RT_ATOMIC_OPERATION_OR,
        RT_ATOMIC_OPERATION_XOR,
        RT_ATOMIC_OPERATION_EXCHANGE,
        RT_ATOMIC_OPERATION_CAS,
        RT_ATOMIC_OPERATION_FLOAT_ADD,
        RT_ATOMIC_OPERATION_FLOAT_MIN,
        RT_ATOMIC_OPERATION_FLOAT_MAX,
        RT_ATOMIC_OPERATION_DMA_MIN,
        RT_ATOMIC_OPERATION_DMA_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_ADD,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MIN,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_MAX,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_CAS,
        RT_ATOMIC_OPERATION_SIMD_SCALAR_EXCH,
        RT_ATOMIC_OPERATION_DMA_ADD};
    constexpr uint32_t expected[] = {0x39U, 0x63U, 0x63U, 0x63U, 0x62U, 0x62U, 0x63U, 0x63U, 0x63U, 0x63U, 0x63U,
                                     0x30U, 0x30U, 0x30U, 0x39U, 0x39U, 0x63U, 0x63U, 0x63U, 0x62U, 0x62U, 0x39U};
    constexpr uint32_t count = sizeof(operations) / sizeof(operations[0]);
    static_assert(count == sizeof(expected) / sizeof(expected[0]), "Missing expected capability");
    std::array<uint32_t, count> caps;
    caps.fill(UINT32_MAX);
    const auto topology = GetParam();
    ASSERT_NO_FATAL_FAILURE(QueryAtomicCapabilities(topology, operations, count, caps.data()));
    for (uint32_t i = 0U; i < count; ++i) {
        EXPECT_EQ(caps[i], topology.supported ? expected[i] : 0U) << "operation " << operations[i];
    }
}

INSTANTIATE_TEST_SUITE_P(
    HostAndPeer, Arch9202AtomicTest,
    testing::Values(
        AtomicTopology{true, HOST_DEVICE_CONNECT_TYPE_UB, true},
        AtomicTopology{true, HOST_DEVICE_CONNECT_TYPE_PCIE, false},
        AtomicTopology{true, HOST_DEVICE_CONNECT_TYPE_HCCS, false}, AtomicTopology{false, TOPOLOGY_UB, true},
        AtomicTopology{false, TOPOLOGY_HCCS, true}, AtomicTopology{false, TOPOLOGY_SIO, true},
        AtomicTopology{false, TOPOLOGY_HCCS_SW, true}, AtomicTopology{false, TOPOLOGY_PIX, false},
        AtomicTopology{false, TOPOLOGY_PIB, false}, AtomicTopology{false, TOPOLOGY_PHB, false},
        AtomicTopology{false, TOPOLOGY_SYS, false}, AtomicTopology{true, INT64_MAX, false},
        AtomicTopology{false, INT64_MAX, false}));

class Arch9202AtomicCountTest : public Arch9202DieTest, public testing::WithParamInterface<AtomicTopology> {};

TEST_P(Arch9202AtomicCountTest, SingleOperationWritesOnlyOneResult)
{
    const rtAtomicOperation operations[] = {RT_ATOMIC_OPERATION_SIMD_SCALAR_EXCH, RT_ATOMIC_OPERATION_DMA_ADD};
    uint32_t caps[] = {UINT32_MAX, UINT32_MAX};
    ASSERT_NO_FATAL_FAILURE(QueryAtomicCapabilities(GetParam(), operations, 1U, caps));
    EXPECT_EQ(caps[0], 0x62U);
    EXPECT_EQ(caps[1], UINT32_MAX);
}

TEST_P(Arch9202AtomicCountTest, SubsetReturnsOnlyRequestedCapabilities)
{
    const rtAtomicOperation operations[] = {
        RT_ATOMIC_OPERATION_DMA_MIN, RT_ATOMIC_OPERATION_INTEGER_ADD, RT_ATOMIC_OPERATION_FLOAT_MAX};
    uint32_t caps[] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
    ASSERT_NO_FATAL_FAILURE(QueryAtomicCapabilities(GetParam(), operations, 3U, caps));
    EXPECT_EQ(caps[0], 0x39U);
    EXPECT_EQ(caps[1], 0x63U);
    EXPECT_EQ(caps[2], 0x30U);
    EXPECT_EQ(caps[3], UINT32_MAX);
}

INSTANTIATE_TEST_SUITE_P(
    HostAndPeer, Arch9202AtomicCountTest,
    testing::Values(
        AtomicTopology{true, HOST_DEVICE_CONNECT_TYPE_UB, true}, AtomicTopology{false, TOPOLOGY_HCCS, true}));
} // namespace

TEST_F(Arch9202DieTest, RegisteredCoreNumPerDie)
{
    DevProperties props = {};
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, props), RT_ERROR_NONE);
    EXPECT_EQ(props.aicNumPerDie, 18U); // 18 AICs per die
    EXPECT_EQ(props.aivNumPerDie, 36U); // 36 AIVs per die
    EXPECT_EQ(props.aicNum, 36U);       // 2 dies
    EXPECT_EQ(props.aivNum, 72U);       // 2 dies
}

TEST_F(Arch9202DieTest, RuntimeAllocStreamIdAndModelIdFeature)
{
    EXPECT_TRUE(IS_SUPPORT_CHIP_FEATURE(
        CHIP_CLOUD_V6, RtOptionalFeatureType::RT_FEATURE_SUPPORT_RUNTIME_ALLOC_STREAMID_AND_MODELID));
}

TEST_F(Arch9202DieTest, AllocStackPhyBaseForSingleDie) { CheckStackAllocSize(1U, 32ULL * 1024ULL * (18ULL + 36ULL)); }

TEST_F(Arch9202DieTest, AllocStackPhyBaseForDualDie)
{
    CheckStackAllocSize(2U, 32ULL * 1024ULL * 2ULL * (18ULL + 36ULL));
}

TEST_F(Arch9202DieTest, DebugReadAICoreUsesIniMemoryBoundaries)
{
    Runtime* const runtime = static_cast<Runtime*>(Runtime::Instance());
    ASSERT_EQ(runtime->GetChipType(), CHIP_CLOUD_V6);
    ASSERT_FALSE(ut::IsPrimaryDeviceActive());
    DevProperties originalProps;
    DevProperties originalDavidProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, originalProps), RT_ERROR_NONE);
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, originalDavidProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() {
        EXPECT_EQ(DevInfoManage::Instance().SetDevProperties(CHIP_CLOUD_V6, originalProps), RT_ERROR_NONE);
        EXPECT_EQ(DevInfoManage::Instance().SetDevProperties(CHIP_DAVID, originalDavidProps), RT_ERROR_NONE);
    });

    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));
    RtIniAttributes davidAttrs = {};
    ParseIniFile("david", davidAttrs);
    runtime->UpdateDevPropertiesFromIniAttrs(CHIP_DAVID, davidAttrs);

    RtIniAttributes iniAttrs = {};
    ParseIniFile("arch9202", iniAttrs);
    ASSERT_EQ(iniAttrs.l0ASize, 131072U);
    ASSERT_EQ(iniAttrs.l0BSize, 32768U);
    ASSERT_EQ(iniAttrs.l0CSize, 393216U);
    ASSERT_EQ(iniAttrs.l1Size, 262144U);
    ASSERT_EQ(iniAttrs.ubSize, 196608U);
    runtime->UpdateDevPropertiesFromIniAttrs(CHIP_CLOUD_V6, iniAttrs);

    DevProperties props;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, props), RT_ERROR_NONE);
    EXPECT_EQ(props.l0ASize, 131072U);
    EXPECT_EQ(props.l0BSize, 32768U);
    EXPECT_EQ(props.l0CSize, 393216U);
    EXPECT_EQ(props.l1Size, 262144U);
    EXPECT_EQ(props.ubSize, 196608U);
    DevProperties davidProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DAVID, davidProps), RT_ERROR_NONE);
    EXPECT_EQ(davidProps.l0ASize, 32768U);
    EXPECT_EQ(davidProps.l0BSize, 131072U);
    EXPECT_EQ(davidProps.l0CSize, 524288U);
    EXPECT_EQ(davidProps.l1Size, 1048576U);
    EXPECT_EQ(davidProps.ubSize, 253952U);

    // Load the properties through device initialization instead of refreshing the device in the test.
    ASSERT_NO_FATAL_FAILURE(InitDebugMemoryDevice());
    Context* const ctx = runtime->CurrentContext();
    ASSERT_NE(ctx, nullptr);
    Device* const device = ctx->Device_();
    ASSERT_NE(device, nullptr);
    ASSERT_EQ(device->GetChipType(), CHIP_CLOUD_V6);
    const DevProperties& deviceProps = device->GetDevProperties();
    EXPECT_EQ(deviceProps.l0ASize, 131072U);
    EXPECT_EQ(deviceProps.l0BSize, 32768U);
    EXPECT_EQ(deviceProps.l0CSize, 393216U);
    EXPECT_EQ(deviceProps.l1Size, 262144U);
    EXPECT_EQ(deviceProps.ubSize, 196608U);
    Driver* const driver = device->Driver_();
    device->SetCoredumpEnable();

    uint8_t buffer[4096U] = {};
    uint8_t output = 0U;
    void* deviceMemory = buffer;
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemAllocWithBackupFlag)
        .expects(exactly(5))
        .with(outBoundP(&deviceMemory, sizeof(deviceMemory)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DevMemFree).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemSetSync).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::MemCopySync).expects(exactly(5)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugSqTaskSend).expects(exactly(10)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::DebugCqReport).expects(exactly(10)).will(returnValue(RT_ERROR_NONE));

    const std::pair<rtDebugMemoryType_t, uint64_t> boundaries[] = {
        {RT_MEM_TYPE_L0A, 131072U},
        {RT_MEM_TYPE_L0B, 32768U},
        {RT_MEM_TYPE_L0C, 393216U},
        {RT_MEM_TYPE_L1, 262144U},
        {RT_MEM_TYPE_UB, 196608U}};
    ApiImplDavid api;
    for (const auto& boundary : boundaries) {
        SCOPED_TRACE(boundary.first);
        rtDebugMemoryParam_t param = {};
        param.debugMemType = boundary.first;
        param.dstAddr = PtrToValue(&output);
        param.srcAddr = boundary.second - 1U;
        param.memLen = 1U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_NONE);
        param.memLen = 2U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = boundary.second;
        param.memLen = 1U;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = UINT64_MAX;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
        param.srcAddr = 1U;
        param.memLen = UINT64_MAX;
        EXPECT_EQ(api.DebugReadAICore(&param), RT_ERROR_INVALID_VALUE);
    }
    GlobalMockObject::verify();
}

TEST_F(Arch9202DieTest, InvalidOrMissingMemoryIniKeepsProperties)
{
    ASSERT_NO_FATAL_FAILURE(InitDebugMemoryDevice());
    DevProperties originalProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, originalProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() { SET_DEV_PROPERTIES(CHIP_CLOUD_V6, originalProps); });
    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));

    for (const std::string& value : {"missing", "query_error", "invalid", "0", "-1", "4294967296"}) {
        SCOPED_TRACE(value);
        RtIniAttributes iniAttrs = {};
        ParseIniFile(value, iniAttrs);
        ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_CLOUD_V6, iniAttrs);
        DevProperties props;
        ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, props), RT_ERROR_NONE);
        EXPECT_EQ(props.l0ASize, originalProps.l0ASize);
        EXPECT_EQ(props.l0BSize, originalProps.l0BSize);
        EXPECT_EQ(props.l0CSize, originalProps.l0CSize);
        EXPECT_EQ(props.l1Size, originalProps.l1Size);
        EXPECT_EQ(props.ubSize, originalProps.ubSize);
    }
    GlobalMockObject::verify();
}

TEST_F(Arch9202DieTest, PartialMemoryIniOnlyUpdatesUb)
{
    ASSERT_NO_FATAL_FAILURE(InitDebugMemoryDevice());
    DevProperties originalProps;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, originalProps), RT_ERROR_NONE);
    ScopeGuard restoreProperties([&]() { SET_DEV_PROPERTIES(CHIP_CLOUD_V6, originalProps); });
    MOCKER(stubPlatformManagerV2GetSocSpec).stubs().will(invoke(GetDebugMemorySocSpec));

    RtIniAttributes iniAttrs = {};
    ParseIniFile("partial", iniAttrs);
    ((Runtime*)Runtime::Instance())->UpdateDevPropertiesFromIniAttrs(CHIP_CLOUD_V6, iniAttrs);
    DevProperties props;
    ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_CLOUD_V6, props), RT_ERROR_NONE);
    EXPECT_EQ(props.l0ASize, originalProps.l0ASize);
    EXPECT_EQ(props.l0BSize, originalProps.l0BSize);
    EXPECT_EQ(props.l0CSize, originalProps.l0CSize);
    EXPECT_EQ(props.l1Size, originalProps.l1Size);
    EXPECT_EQ(props.ubSize, 196608U);
    GlobalMockObject::verify();
}
