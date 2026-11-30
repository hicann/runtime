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
#include <cstring>
#include "mockcpp/mockcpp.hpp"
#include "driver/ascend_hal.h"
#include "securec.h"
#include "runtime/rt.h"
#include "runtime/event.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "api.hpp"
#include "api_impl.hpp"
#include "program.hpp"
#include "context.hpp"
#include "device.hpp"
#include "logger.hpp"
#include "engine.hpp"
#include "task.hpp"
#include "task_info.hpp"
#include "arg_loader.hpp"
#include "npu_driver.hpp"
#include "dev_info_manage.h"
#include "api_error.hpp"
#include "event.hpp"
#include "task_res.hpp"
#include "stream.hpp"
#include "notify.hpp"
#include "profiler.hpp"
#include "device_state_callback_manager.hpp"
#include "task_fail_callback_manager.hpp"
#include "subscribe.hpp"
#include "task_submit.hpp"
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "../../data/elf.h"
#undef protected
#undef private

using namespace testing;
using namespace cce::runtime;

errno_t MemcpySSuccessStub(void* dest, size_t destMax, const void* src, size_t count)
{
    if ((dest == nullptr) || (src == nullptr) || (count > destMax)) {
        return EINVAL;
    }
    std::memcpy(dest, src, count);
    return EOK;
}

rtError_t CheckSupportPcieBarCopyStub(NpuDriver* This, const uint32_t deviceId, uint32_t& val)
{
    UNUSED(deviceId);
    val = RT_CAPABILITY_SUPPORT;
    return RT_ERROR_NONE;
}

class ApiDCDisableThreadTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        Runtime* const runtime = Runtime::Instance();
        originalChip_ = runtime->chipType_;
        originalGlobalChip_ = GlobalContainer::GetRtChipType();
        originalSoc_ = GlobalContainer::GetSocVersion();
        originalRawSoc_ = runtime->GetRawSocVersion();
        originalUserSoc_ = GlobalContainer::GetUserSocVersion();
        originalHardwareSoc_ = GlobalContainer::GetHardwareSocVersion();
        originalUserSetSoc_ = runtime->GetIsUserSetSocVersion();
        originalDisableThread_ = runtime->GetDisableThread();
        originalRuntimeProperties_ = runtime->GetCurChipProperties();
        originalPendingMax_ = Runtime::starsPendingMax_;
        originalTimeoutInterval_ = runtime->GetTimeoutConfig().interval;
        originalTimeoutInitialized_ = runtime->GetTimeoutConfig().isInit;
        ASSERT_EQ(GET_DEV_PROPERTIES(CHIP_DC, originalDcProperties_), RT_ERROR_NONE);
        const auto dcProperties = runtime->propertiesMap_.find(CHIP_DC);
        originalDcCached_ = dcProperties != runtime->propertiesMap_.end();
        if (originalDcCached_) {
            originalCachedDcProperties_ = dcProperties->second;
        }
        originalDriver_ = runtime->driverFactory_.GetDriverIfCreated(NPU_DRIVER);
        if (originalDriver_ != nullptr) {
            originalDriverProperties_ = originalDriver_->GetDevProperties();
        }
        GlobalContainer::SetHardwareSocVersion("Ascend310P");
        (void)rtSetSocVersion("Ascend310P");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(CHIP_DC);
        GlobalContainer::SetRtChipType(CHIP_DC);

        // using for lite stream condition1 1 online mode
        driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::GetRunMode)
            .stubs()
            .will(returnValue((uint32_t)RT_RUN_MODE_ONLINE));

        // using for lite stream condition1 2 support picebar
        MOCKER_CPP_VIRTUAL((NpuDriver*)(driver_), &NpuDriver::CheckSupportPcieBarCopy)
            .stubs()
            .will(invoke(CheckSupportPcieBarCopyStub));

        (void)rtSetDevice(0);
        (void)rtSetTSDevice(0);

        rtError_t error1 = rtStreamCreate(&stream_, 0);
        rtError_t error2 = rtEventCreate(&event_);

        for (uint32_t i = 0; i < sizeof(binary_) / sizeof(uint32_t); i++) {
            binary_[i] = i;
        }

        rtDevBinary_t devBin;
        devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
        devBin.version = 2;
        devBin.data = (void*)elf_o;
        devBin.length = elf_o_len;
        rtError_t error3 = rtDevBinaryRegister(&devBin, &binHandle_);

        rtError_t error4 = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);

        MOCKER(memcpy_s).stubs().will(invoke(MemcpySSuccessStub));

        std::cout << "api test start:" << error1 << ", " << error2 << ", " << error3 << ", " << error4 << std::endl;
    }

    static void TearDownTestCase()
    {
        rtError_t error1 = rtStreamDestroy(stream_);
        rtError_t error2 = rtEventDestroy(event_);
        rtError_t error3 = rtDevBinaryUnRegister(binHandle_);
        std::cout << "api test start end : " << error1 << ", " << error2 << ", " << error3 << std::endl;
        rtDeviceReset(0);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(originalChip_);
        rtInstance->SetSocVersion(originalRawSoc_);
        GlobalContainer::SetRtChipType(originalGlobalChip_);
        GlobalContainer::SetSocVersion(originalSoc_);
        GlobalContainer::SetUserSocVersion(originalUserSoc_);
        GlobalContainer::SetHardwareSocVersion(originalHardwareSoc_);
        rtInstance->SetIsUserSetSocVersion(originalUserSetSoc_);
        rtInstance->SetDisableThread(originalDisableThread_);
        rtInstance->curChipProperties_ = originalRuntimeProperties_;
        Runtime::starsPendingMax_ = originalPendingMax_;
        rtInstance->timeoutConfig_.interval = originalTimeoutInterval_;
        rtInstance->timeoutConfig_.isInit = originalTimeoutInitialized_;
        SET_DEV_PROPERTIES(CHIP_DC, originalDcProperties_);
        if (originalDcCached_) {
            rtInstance->propertiesMap_[CHIP_DC] = originalCachedDcProperties_;
        } else {
            rtInstance->propertiesMap_.erase(CHIP_DC);
        }
        Driver* const driver = rtInstance->driverFactory_.GetDriverIfCreated(NPU_DRIVER);
        if (driver != nullptr) {
            driver->RefreshDevProperties(
                originalDriver_ != nullptr ? originalDriverProperties_ : originalRuntimeProperties_);
        }
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }

public:
    static rtStream_t stream_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
    static Driver* driver_;

private:
    inline static rtChipType_t originalChip_{CHIP_BEGIN};
    inline static rtChipType_t originalGlobalChip_{CHIP_BEGIN};
    inline static std::string originalSoc_;
    inline static std::string originalRawSoc_;
    inline static std::string originalUserSoc_;
    inline static std::string originalHardwareSoc_;
    inline static bool originalUserSetSoc_{false};
    inline static bool originalDisableThread_{false};
    inline static DevProperties originalRuntimeProperties_{};
    inline static uint32_t originalPendingMax_{0U};
    inline static float64_t originalTimeoutInterval_{0.0};
    inline static bool originalTimeoutInitialized_{false};
    inline static DevProperties originalDcProperties_{};
    inline static bool originalDcCached_{false};
    inline static DevProperties originalCachedDcProperties_{};
    inline static Driver* originalDriver_ = nullptr;
    inline static DevProperties originalDriverProperties_{};
};

rtStream_t ApiDCDisableThreadTest::stream_ = NULL;
rtEvent_t ApiDCDisableThreadTest::event_ = NULL;
void* ApiDCDisableThreadTest::binHandle_ = NULL;
char ApiDCDisableThreadTest::function_ = 'a';
uint32_t ApiDCDisableThreadTest::binary_[32] = {};
Driver* ApiDCDisableThreadTest::driver_ = NULL;

TEST_F(ApiDCDisableThreadTest, hwts_veresion_task_to_command_test)
{
    rtCommand_t command;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_GET_STARS_VERSION;

    rtStream_t stream = NULL;
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));

    ToCommand(&task, &command);
    Complete(&task, 0);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiDCDisableThreadTest, hwts_veresion_task_fail_to_command_test)
{
    rtCommand_t command;
    TaskInfo task = {};
    task.type = TS_TASK_TYPE_GET_STARS_VERSION;

    rtStream_t stream = NULL;
    rtError_t error;

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    InitByStream(&task, rt_ut::UnwrapOrNull<Stream>(stream));

    ToCommand(&task, &command);
    uint32_t errorcode[3] = {0};
    errorcode[0] = 1;
    SetResult(&task, (void*)&errorcode, 1);
    Complete(&task, 0);
    rtStreamDestroy(stream);
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
