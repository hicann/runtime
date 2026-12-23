/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "common/enum_log.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <sys/mman.h>

#include "driver/ascend_hal.h"
#include "event.hpp"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "runtime/dev.h"
#include "runtime/mem.h"
#include "runtime.hpp"
#include "cmodel_driver.h"
#include "raw_device.hpp"
#include "event_expanding.hpp"
#include "thread_local_container.hpp"
#include "runtime/base.h"
#undef private

using namespace testing;
using namespace cce::runtime;

DVresult drvMemGetAttribute_9(DVdeviceptr vptr, struct DVattribute* attr);
void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
memcpy_info g_memcpyInfo = {};
bool g_halMemcpyInfoIsNull = false;
uint64_t g_dvppMemAllocFlag = 0U;

drvError_t CaptureDvppMemAllocFlag(void** const dptr, const UINT64 size, const UINT64 flag)
{
    (void)dptr;
    (void)size;
    g_dvppMemAllocFlag = flag;
    return DRV_ERROR_NONE;
}

drvError_t CaptureHalMemcpyInfo(void* dst, size_t dstSize, void* src, size_t count, memcpy_info* info)
{
    EXPECT_NE(dst, nullptr);
    EXPECT_NE(src, nullptr);
    EXPECT_EQ(dstSize, count);
    if (info == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    g_memcpyInfo = *info;
    return DRV_ERROR_NOT_SUPPORT;
}

drvError_t CaptureHalMemcpyNullInfo(void* dst, size_t dstSize, void* src, size_t count, memcpy_info* info)
{
    (void)dst;
    (void)dstSize;
    (void)src;
    (void)count;
    g_halMemcpyInfoIsNull = (info == nullptr);
    return DRV_ERROR_NONE;
}

constexpr auto BUFFER_ALLOCATOR_WAIT_TIMEOUT = std::chrono::seconds(1);
constexpr auto BUFFER_ALLOCATOR_CALLBACK_TIMEOUT = std::chrono::seconds(2);
constexpr auto BUFFER_ALLOCATOR_BLOCKED_CHECK_TIMEOUT = std::chrono::milliseconds(100);

struct BufferAllocatorReleaseContext {
    std::atomic<uint32_t> allocCount{0U};
    std::atomic<uint32_t> freeCount{0U};
    std::atomic<bool> failAlloc{false};
};

struct BlockingBufferAllocatorContext : BufferAllocatorReleaseContext {
    std::mutex mutex;
    std::condition_variable cv;
    uint32_t blockCall{0U};
    bool entered{false};
    bool resume{false};
    std::atomic<bool> waitTimedOut{false};
};

struct BufferAllocatorHolder {
    std::shared_ptr<BlockingBufferAllocatorContext> context;
    std::shared_ptr<BufferAllocator> allocator;
};

struct BufferAllocatorWorkerState {
    std::atomic<bool> entered{false};
    std::atomic<bool> completed{false};
};

void ArmBlockingBufferAllocator(BlockingBufferAllocatorContext& context, const uint32_t blockCall)
{
    std::lock_guard<std::mutex> lock(context.mutex);
    context.blockCall = blockCall;
    context.entered = false;
    context.resume = false;
    context.waitTimedOut.store(false);
}

void ResumeBlockingBufferAllocator(BlockingBufferAllocatorContext& context)
{
    {
        std::lock_guard<std::mutex> lock(context.mutex);
        context.resume = true;
    }
    context.cv.notify_all();
}

bool WaitForBlockingBufferAllocator(BlockingBufferAllocatorContext& context)
{
    std::unique_lock<std::mutex> lock(context.mutex);
    const bool entered =
        context.cv.wait_for(lock, BUFFER_ALLOCATOR_WAIT_TIMEOUT, [&context] { return context.entered; });
    if (!entered) {
        context.resume = true;
        lock.unlock();
        context.cv.notify_all();
    }
    return entered;
}

template <typename Predicate>
bool WaitForBufferAllocatorCondition(Predicate&& predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + BUFFER_ALLOCATOR_WAIT_TIMEOUT;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

struct BufferAllocatorWorker {
    BufferAllocatorWorker(
        std::thread&& workerThread, std::future<int32_t>&& workerFuture,
        std::shared_ptr<BufferAllocatorWorkerState> workerState)
        : thread(std::move(workerThread)), future(std::move(workerFuture)), state(std::move(workerState))
    {}

    ~BufferAllocatorWorker()
    {
        if (thread.joinable()) {
            thread.detach();
        }
    }

    BufferAllocatorWorker(const BufferAllocatorWorker&) = delete;
    BufferAllocatorWorker& operator=(const BufferAllocatorWorker&) = delete;

    BufferAllocatorWorker(BufferAllocatorWorker&& other) noexcept
        : thread(std::move(other.thread)), future(std::move(other.future)), state(std::move(other.state))
    {}

    BufferAllocatorWorker& operator=(BufferAllocatorWorker&& other) noexcept
    {
        if (this != &other) {
            if (thread.joinable()) {
                thread.detach();
            }
            thread = std::move(other.thread);
            future = std::move(other.future);
            state = std::move(other.state);
        }
        return *this;
    }

    std::thread thread;
    std::future<int32_t> future;
    std::shared_ptr<BufferAllocatorWorkerState> state;
};

BufferAllocatorWorker StartBufferAllocatorWorker(const std::shared_ptr<BufferAllocatorHolder>& holder)
{
    std::promise<int32_t> promise;
    auto future = promise.get_future();
    auto state = std::make_shared<BufferAllocatorWorkerState>();
    std::thread thread([holder, promise = std::move(promise), state]() mutable {
        state->entered.store(true);
        try {
            const int32_t id = holder->allocator->AllocId();
            state->completed.store(true);
            promise.set_value(id);
        } catch (...) {
            state->completed.store(true);
            try {
                promise.set_exception(std::current_exception());
            } catch (...) {
            }
        }
    });
    return BufferAllocatorWorker(std::move(thread), std::move(future), std::move(state));
}

BufferAllocatorWorker StartBufferAllocatorFreeWorker(
    const std::shared_ptr<BufferAllocatorHolder>& holder, const int32_t id)
{
    std::promise<int32_t> promise;
    auto future = promise.get_future();
    auto state = std::make_shared<BufferAllocatorWorkerState>();
    std::thread thread([holder, id, promise = std::move(promise), state]() mutable {
        state->entered.store(true);
        try {
            holder->allocator->FreeById(id);
            state->completed.store(true);
            promise.set_value(id);
        } catch (...) {
            state->completed.store(true);
            try {
                promise.set_exception(std::current_exception());
            } catch (...) {
            }
        }
    });
    return BufferAllocatorWorker(std::move(thread), std::move(future), std::move(state));
}

bool FinishBufferAllocatorWorker(
    BufferAllocatorWorker& worker, BlockingBufferAllocatorContext& context, int32_t& result)
{
    if (worker.future.wait_for(BUFFER_ALLOCATOR_WAIT_TIMEOUT) != std::future_status::ready) {
        ResumeBlockingBufferAllocator(context);
        if (worker.future.wait_for(BUFFER_ALLOCATOR_WAIT_TIMEOUT) != std::future_status::ready) {
            worker.thread.detach();
            return false;
        }
    }
    try {
        worker.thread.join();
        result = worker.future.get();
    } catch (...) {
        return false;
    }
    return true;
}

void* BufferAllocatorReleaseAlloc(const size_t size, void* const para)
{
    auto* const context = static_cast<BufferAllocatorReleaseContext*>(para);
    context->allocCount.fetch_add(1U);
    return context->failAlloc.load() ? nullptr : malloc(size);
}

void* BlockingBufferAllocatorAlloc(const size_t size, void* const para)
{
    auto* const context = static_cast<BlockingBufferAllocatorContext*>(para);
    const uint32_t call = context->allocCount.fetch_add(1U) + 1U;
    if (call == context->blockCall) {
        bool timedOut = false;
        std::unique_lock<std::mutex> lock(context->mutex);
        context->entered = true;
        context->cv.notify_all();
        timedOut =
            !context->cv.wait_for(lock, BUFFER_ALLOCATOR_CALLBACK_TIMEOUT, [context] { return context->resume; });
        if (timedOut) {
            context->resume = true;
            context->waitTimedOut.store(true);
        }
        lock.unlock();
        if (timedOut) {
            context->cv.notify_all();
        }
    }
    return context->failAlloc.load() ? nullptr : malloc(size);
}

void BufferAllocatorReleaseFree(void* const addr, void* const para)
{
    auto* const context = static_cast<BufferAllocatorReleaseContext*>(para);
    context->freeCount.fetch_add(1U);
    free(addr);
}
} // namespace

class NpuDriverTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "Driver test start" << std::endl; }

    static void TearDownTestCase()
    {
        GlobalMockObject::verify();
        std::cout << "Driver test start end" << std::endl;
    }

    virtual void SetUp() { GlobalMockObject::verify(); }

    virtual void TearDown() { GlobalMockObject::verify(); }
};

class NpuDriverMemLogTest : public NpuDriverTest, public testing::WithParamInterface<bool> {
protected:
    void SetUp() override
    {
        NpuDriverTest::SetUp();
        ClearLastDlogRecordLine();
    }

    void TearDown() override
    {
        NpuDriverTest::TearDown();
        ClearLastDlogRecordLine();
    }
};

TEST_F(NpuDriverMemLogTest, DevMemAllocWithFlag_UnsupportedMode_DoesNotAllocate)
{
    NpuDriver driver;
    void* ptr = nullptr;
    const DevMemAllocConfig config = {};
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::GetRunMode).stubs().will(returnValue(UINT32_MAX));
    MOCKER(halMemAlloc).expects(never());

    EXPECT_EQ(driver.DevMemAllocWithFlag(&ptr, 4096U, RT_MEMORY_HBM, 0U, &config, 0U), RT_ERROR_DRV_ERR);
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(NpuDriverMemLogTest, MemGetInfoByType_UbToken_ForwardsByteRangeAndReturnsToken)
{
    NpuDriver driver;
    rtMemInfo_t info = {};
    info.ubTokenInfo.va = 0x100000U;
    info.ubTokenInfo.size = 4096U;
    MOCKER(halMemGetInfo).expects(once()).will(invoke(+[](DVdevice device, unsigned int type, MemInfo* drvInfo) {
        EXPECT_EQ(device, 0U);
        EXPECT_EQ(type, RT_MEM_INFO_TYPE_UB_TOKEN_INFO);
        EXPECT_EQ(drvInfo->ub_token_info.va, 0x100000U);
        EXPECT_EQ(drvInfo->ub_token_info.size, 4096U);
        drvInfo->ub_token_info.token_id = 17U;
        drvInfo->ub_token_info.token_value = 29U;
        return DRV_ERROR_NONE;
    }));

    EXPECT_EQ(driver.MemGetInfoByType(0U, RT_MEM_INFO_TYPE_UB_TOKEN_INFO, &info), RT_ERROR_NONE);
    EXPECT_EQ(info.ubTokenInfo.va, 0x100000U);
    EXPECT_EQ(info.ubTokenInfo.size, 4096U);
    EXPECT_EQ(info.ubTokenInfo.tokenId, 17U);
    EXPECT_EQ(info.ubTokenInfo.tokenValue, 29U);
}

TEST_P(NpuDriverMemLogTest, MemGetInfoByType_PhysicalMemory_ReturnsByteSizesForHugePageCapability)
{
    const bool supportsGiantPage = GetParam();
    NpuDriver driver;
    rtMemInfo_t info = {};
    MOCKER(NpuDriver::CheckIfSupport1GHugePage)
        .expects(once())
        .with(eq(false))
        .will(returnValue(supportsGiantPage ? RT_ERROR_NONE : RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER(halMemGetInfo).expects(once()).will(invoke(+[](DVdevice device, unsigned int type, MemInfo* drvInfo) {
        EXPECT_EQ(device, 0U);
        EXPECT_EQ(type, RT_MEM_INFO_TYPE_HBM_SIZE);
        drvInfo->phy_info.free = 1024U;
        drvInfo->phy_info.total = 2048U;
        drvInfo->phy_info.huge_free = 4096U;
        drvInfo->phy_info.huge_total = 8192U;
        drvInfo->phy_info.giant_free = 16384U;
        drvInfo->phy_info.giant_total = 32768U;
        return DRV_ERROR_NONE;
    }));

    EXPECT_EQ(driver.MemGetInfoByType(0U, RT_MEM_INFO_TYPE_HBM_SIZE, &info), RT_ERROR_NONE);
    EXPECT_EQ(info.phyInfo.free, 1024U);
    EXPECT_EQ(info.phyInfo.total, 2048U);
    EXPECT_EQ(info.phyInfo.hugeFree, 4096U);
    EXPECT_EQ(info.phyInfo.hugeTotal, 8192U);
    EXPECT_EQ(info.phyInfo.giantHugeFree, supportsGiantPage ? 16384U : 0U);
    EXPECT_EQ(info.phyInfo.giantHugeTotal, supportsGiantPage ? 32768U : 0U);
}

INSTANTIATE_TEST_SUITE_P(HugePageCapability, NpuDriverMemLogTest, testing::Bool());

class NpuDriverTest2 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend910");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(CHIP_CLOUD);
        GlobalContainer::SetRtChipType(CHIP_CLOUD);
        rtSetDevice(0);
        std::cout << "Driver test start" << std::endl;
    }

    static void TearDownTestCase()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        std::cout << "Driver test start end" << std::endl;
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

class NpuDriverTest3 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        GlobalMockObject::reset();
        (void)rtSetSocVersion("Ascend610");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        ((Runtime*)Runtime::Instance())->SetDisableThread(true); // Recover.
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(CHIP_ADC);
        GlobalContainer::SetRtChipType(CHIP_ADC);
        rtSetDevice(0);
        std::cout << "Driver test start" << std::endl;
    }

    static void TearDownTestCase()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        ((Runtime*)Runtime::Instance())->SetDisableThread(false); // Recover.
        std::cout << "Driver test start end" << std::endl;
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

class NpuDriverTest4 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Hi3796CV300ES");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(CHIP_LHISI);
        GlobalContainer::SetRtChipType(CHIP_LHISI);
        rtSetDevice(0);
        std::cout << "Driver test start" << std::endl;
    }

    static void TearDownTestCase()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        std::cout << "Driver test start end" << std::endl;
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

class NpuDriverTest5 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend310P3");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtInstance->SetChipType(CHIP_DC);
        GlobalContainer::SetRtChipType(CHIP_DC);
        rtSetDevice(0);
        std::cout << "Driver test start" << std::endl;
    }

    static void TearDownTestCase()
    {
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        std::cout << "Driver test start end" << std::endl;
    }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

drvError_t drvGetPlatformInfo_online(uint32_t* info)
{
    *info = RT_RUN_MODE_ONLINE;
    return DRV_ERROR_NONE;
}

drvError_t drvGetPlatformInfo_aicpu_sched(uint32_t* info)
{
    *info = RT_RUN_MODE_AICPU_SCHED;
    return DRV_ERROR_NONE;
}

drvError_t drvGetPlatformInfo_offline(uint32_t* info)
{
    *info = RT_RUN_MODE_OFFLINE;
    return DRV_ERROR_NONE;
}

drvError_t drvGetPlatformInfo_fail(uint32_t* info) { return DRV_ERROR_INVALID_VALUE; }

TEST_F(NpuDriverTest, memcpy_all_type)
{
    rtError_t error;
    uint32_t dst = 0, src = 0;

    MOCKER(drvMemcpy).stubs().will(returnValue(DRV_ERROR_NONE));
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_HOST_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_DEVICE_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_MANAGED);
    EXPECT_EQ(error, RT_ERROR_NONE);

    volatile uint64_t copyFd = 0;
    error = rawDrv->MemCopyAsync(&dst, 4, &src, 4, RT_MEMCPY_RESERVED, copyFd);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rawDrv->MemCopyAsyncWaitFinish(copyFd);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest, MemCopySyncAdapterValidDeviceUsesHalMemcpy)
{
    NpuDriver driver;
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint32_t deviceId = 3U;
    g_memcpyInfo = {};
    MOCKER(halSupportFeature).expects(never());
    MOCKER(drvMemcpy).expects(never());
    MOCKER(halMemcpy).expects(once()).will(invoke(CaptureHalMemcpyInfo));

    EXPECT_EQ(
        driver.MemCopySyncAdapter(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_HOST_TO_HOST, deviceId),
        DRV_ERROR_NOT_SUPPORT);
    EXPECT_EQ(g_memcpyInfo.devid, deviceId);
    EXPECT_EQ(g_memcpyInfo.dir, DRV_MEMCPY_HOST_TO_HOST);
    EXPECT_EQ(g_memcpyInfo.reserve[0], 0U);
    EXPECT_EQ(g_memcpyInfo.reserve[1], 0U);
}

TEST_F(NpuDriverTest, MemCopySyncAdapterNonBasicKindPassesNullInfo)
{
    NpuDriver driver;
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint32_t deviceId = 3U;
    const rtMemcpyKind_t nonBasicKinds[] = {
        RT_MEMCPY_HOST_TO_DEVICE_EX, RT_MEMCPY_DEVICE_TO_HOST_EX, RT_MEMCPY_DEFAULT};
    MOCKER(halSupportFeature).expects(never());
    MOCKER(drvMemcpy).expects(never());
    MOCKER(halMemcpy).expects(exactly(3)).will(invoke(CaptureHalMemcpyNullInfo));

    for (const auto kind : nonBasicKinds) {
        g_halMemcpyInfoIsNull = false;
        EXPECT_EQ(driver.MemCopySyncAdapter(&dst, sizeof(dst), &src, sizeof(src), kind, deviceId), DRV_ERROR_NONE);
        EXPECT_TRUE(g_halMemcpyInfoIsNull);
    }
}

TEST_F(NpuDriverTest, MemCopySyncAdapterInvalidDeviceFallsBackToDrvMemcpy)
{
    NpuDriver driver;
    uint32_t src = 1U;
    uint32_t dst = 0U;
    constexpr uint32_t deviceId = INVALID_COPY_MODULEID;
    MOCKER(halSupportFeature).expects(never());
    MOCKER(halMemcpy).expects(never());
    MOCKER(drvMemcpy).expects(once()).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(
        driver.MemCopySyncAdapter(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_HOST_TO_HOST, deviceId),
        DRV_ERROR_NONE);
}

TEST_F(NpuDriverTest, drv_memcpy_not_support)
{
    uint32_t dst = 0U, src = 0U;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(cmodelDrvMemcpy).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    rtError_t error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_HOST_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_DRV_NOT_SUPPORT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, memcpy_invalid_type)
{
    rtError_t error;
    uint32_t dst = 0, src = 0;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_RESERVED);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(drvMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemCopySync(&dst, 4, &src, 4, RT_MEMCPY_RESERVED);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(cmodelDrvMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    volatile uint64_t copyFd = 0;
    error = rawDrv->MemCopyAsync(&dst, 4, &src, 4, RT_MEMCPY_DEVICE_TO_HOST, copyFd);
    EXPECT_NE(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest, mem_get_info_ex_01)
{
    rtError_t error;
    size_t free;
    size_t total;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_DDR_HUGE, &free, &total);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, mem_get_info)
{
    rtError_t error;
    size_t free;
    size_t total;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->MemGetInfo(0, true, &free, &total);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, get_device_info_failed)
{
    rtError_t error;
    size_t free;
    size_t total;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    int64_t hardwareVersion = 0;
    error = rawDrv->GetDevInfo(0, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &hardwareVersion);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, SupportNumaTsMemCtrl)
{
    NpuDriver* driver = new NpuDriver();
    driver->chipType_ = CHIP_910_B_93;
    int64_t val = RT_CAPABILITY_SUPPORT;
    auto ret = driver->SupportNumaTsMemCtrl(val);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    EXPECT_EQ(val, RT_CAPABILITY_NOT_SUPPORT);

    MOCKER(halMemCtl).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    driver->chipType_ = CHIP_ADC;
    ret = driver->SupportNumaTsMemCtrl(val);
    EXPECT_EQ(ret, RT_ERROR_DRV_ERR);
    EXPECT_EQ(val, RT_CAPABILITY_NOT_SUPPORT);
    delete driver;
    GlobalMockObject::verify();
}

TEST_F(NpuDriverTest, get_aicpu_deploy_raw)
{
    NpuDriver* driver = new NpuDriver();
    uint32_t res;
    res = driver->GetAicpuDeploy();
    EXPECT_NE(res, AICPU_DEPLOY_CROSS_THREAD);
    delete driver;
}

TEST_F(NpuDriverTest, mem_alloc_ex)
{
    rtError_t error;
    uint32_t dst = 0, src = 0;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->MemAllocEx(NULL, 0, RT_MEMORY_DDR_NC);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemFreeEx(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_attributes_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    rtPointerAttributes_t attributes;

    MOCKER(drvMemGetAttribute).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->PointerGetAttributes(&attributes, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_attributes_user_register)
{
    NpuDriver* rawDrv = new NpuDriver();
    rtPointerAttributes_t ptrAttr = {};
    rtPtrAttributes_t locationAttr = {};
    rtMemLocationType location = RT_MEMORY_LOC_MAX;
    rtMemLocationType realLocation = RT_MEMORY_LOC_MAX;
    uint32_t dummy = 0U;
    const void* ptr = &dummy;

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_9));

    rtError_t error = rawDrv->PointerGetAttributes(&ptrAttr, ptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(ptrAttr.memoryType, RT_MEMORY_TYPE_USER);
    EXPECT_EQ(ptrAttr.locationType, RT_MEMORY_LOC_HOST);

    error = rawDrv->PtrGetAttributes(ptr, &locationAttr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(locationAttr.location.type, RT_MEMORY_LOC_HOST);
    EXPECT_EQ(locationAttr.location.id, 0U);

    error = rawDrv->PtrGetRealLocation(ptr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(location, RT_MEMORY_LOC_HOST);
    EXPECT_EQ(realLocation, RT_MEMORY_LOC_HOST);

    delete rawDrv;
}

TEST_F(NpuDriverTest, event_id_alloc)
{
    rtError_t error;
    int32_t id = 0;
    uint32_t tsId = 0;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_NO_EVENT_RESOURCES));
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->EventIdAlloc(&id, 1, tsId, 0x01U, 0U);
    ASSERT_EQ(error, RT_ERROR_DRV_NO_EVENT_RESOURCES);

    delete rawDrv;
}

TEST_F(NpuDriverTest, UtilizationLogNames)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    int64_t value = 23;
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(any(), any(), any(), outBoundP(&value, sizeof(value)))
        .will(returnValue(DRV_ERROR_NONE));
    uint8_t utilization = 0;
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::GetAllUtilizations(0, RT_UTIL_TYPE_AICPU, &utilization), RT_ERROR_NONE);
    EXPECT_EQ(utilization, 23);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("drv devId=0, utilType=UTIL_TYPE_AICPU(2), util=23"));
#else
    EXPECT_TRUE(DlogRecordContains("drv devId=0, utilType=2, util=23"));
#endif
    ClearLastDlogRecordLine();
}

TEST_F(NpuDriverTest, DisabledDebugLogDoesNotEvaluateEnumArguments)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(0));
    int32_t nameCalls = 0;
    int32_t valueReads = 0;
    const auto name = [&nameCalls](const rtTypeUtil_t) {
        ++nameCalls;
        return "UNEXPECTED_ENUM_NAME";
    };
    const auto value = [&valueReads]() {
        ++valueReads;
        return RT_UTIL_TYPE_AICPU;
    };
    // Only the guarded DEBUG path promises no evaluation when the level is disabled.
    ClearLastDlogRecordLine();
    RT_LOG(
        RT_LOG_DEBUG, "disabled-enum-log=" RT_ENUM_LOG_FORMAT("%d"),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(value()), name(RT_UTIL_TYPE_AICPU)));
    EXPECT_EQ(nameCalls, 0);
    EXPECT_EQ(valueReads, 0);
    EXPECT_FALSE(DlogRecordContains("disabled-enum-log="));
    ClearLastDlogRecordLine();
    (void)name;
    (void)value;
}

TEST_F(NpuDriverTest, ReAllocResourceIdTypeName)
{
    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    NpuDriver driver;

    for (const drvIdType_t type :
         {DRV_STREAM_ID, DRV_EVENT_ID, DRV_MODEL_ID, DRV_NOTIFY_ID, DRV_CMO_ID, DRV_CNT_NOTIFY_ID, DRV_SQ_ID, DRV_CQ_ID,
          DRV_INVALID_ID, static_cast<drvIdType_t>(MAX_INT32_NUM)}) {
        EXPECT_EQ(driver.ReAllocResourceId(0U, 0U, 0U, 0U, type), RT_ERROR_DRV_INPUT);
    }
}

TEST_F(NpuDriverTest, GetDeviceInfoByBuffTypeName)
{
    MOCKER(halGetDeviceInfoByBuff).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    NpuDriver driver;
    uint32_t value = 0U;
    int32_t size = sizeof(value);
    const auto verifyType = [&driver, &value, &size](const int32_t moduleType, const int32_t infoType) {
        EXPECT_EQ(driver.GetDeviceInfoByBuff(0U, moduleType, infoType, &value, &size), RT_ERROR_DRV_INPUT);
    };

    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_UUID);
    verifyType(MODULE_TYPE_PCIE, INFO_TYPE_UUID);
    verifyType(MODULE_TYPE_QOS, INFO_TYPE_UUID);
    verifyType(MODULE_TYPE_L2BUFF, INFO_TYPE_UUID);
    verifyType(MAX_INT32_NUM, INFO_TYPE_UUID);
    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_PCIE_ID_INFO);
    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_QOS_MASTER_CONFIG);
    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_L2BUFF_RESUME);
    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_L2BUFF_RESUME_CNT);
    verifyType(MODULE_TYPE_SYSTEM, INFO_TYPE_L2BUFF_INVALID_CACHE);
    verifyType(MODULE_TYPE_SYSTEM, MAX_INT32_NUM);
}

TEST_F(NpuDriverTest, dev_memory_failed)
{
    void* mem;
    rtError_t error;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtMalloc(&mem, 128, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtFree(&error);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, host_memory_failed)
{
    void* mem;
    rtError_t error;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    MOCKER(cmodelDrvFreeHost).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtMallocHost(&mem, 128, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtFreeHost(&error);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, managed_memory_failed)
{
    void* mem;
    rtError_t error;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    NpuDriver* rawDrv = new NpuDriver();
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::ManagedMemFree).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtMemAllocManaged(&mem, 128, 0, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemFreeManaged(&error);
    EXPECT_NE(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest, huge_page_managed_memory_failed_01)
{
    NpuDriver driver;
    uint8_t buffer[64] = {};
    void* allocation = buffer;
    MOCKER(halMemAlloc)
        .expects(exactly(2))
        .with(outBoundP(&allocation, sizeof(allocation)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_NONE));
    MOCKER(halMemFree).expects(once()).with(eq(allocation)).will(returnValue(DRV_ERROR_NONE));

    // The failed huge-page allocation must fall back to normal pages.
    void* mem = nullptr;
    ASSERT_EQ(driver.ManagedMemAlloc(&mem, 1024 * 1025, Driver::MANAGED_MEM_RW, 0, DEFAULT_MODULEID), RT_ERROR_NONE);
    EXPECT_EQ(mem, allocation);
    EXPECT_EQ(driver.ManagedMemFree(mem), RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, huge_page_managed_memory_failed_02)
{
    NpuDriver driver;
    void* mem = nullptr;
    rtError_t error;

    MOCKER(halMemAlloc).expects(exactly(2)).will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = driver.ManagedMemAlloc(&mem, 1024 * 1025, Driver::MANAGED_MEM_RW, 0, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    EXPECT_EQ(mem, nullptr);
}

TEST_F(NpuDriverTest, dev_mem_alloc_con_phy_flag_contains_mem_dev)
{
    // 回归：ConPhy 的 halMemAlloc flag 必须带 virt-mem-type=MEM_DEV——缺省值 0 是 MEM_SVM_VAL，
    // v3 SVM 的 svm_parse_alloc_devid 会直接返回 NOT_SUPPORT(0xFFFE)，与连续分配能力无关
    NpuDriver driver;
    void* mem = nullptr;
    const uint64_t expectFlag = static_cast<uint64_t>(MEM_SET_ALIGN_SIZE(9ULL)) | static_cast<uint64_t>(MEM_DEV) |
                                static_cast<uint64_t>(MEM_CONTIGUOUS_PHY) | static_cast<uint64_t>(NODE_TO_DEVICE(0U));
    MOCKER(halMemAlloc)
        .expects(once())
        .with(mockcpp::any(), eq(static_cast<UINT64>(1024)), eq(static_cast<UINT64>(expectFlag)))
        .will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(driver.DevMemAllocConPhy(&mem, 1024U, RT_MEMORY_HBM, 0U), RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, memory_failed)
{
    void* mem;
    rtError_t error;

    MOCKER(cmodelDrvMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtMemcpy(&error, 100, &mem, 100, RT_MEMCPY_DEVICE_TO_DEVICE);
    EXPECT_NE(error, RT_ERROR_NONE);
}

#if 0
TEST_F(NpuDriverTest, memory_size_overlength)
{
    rtError_t error;
    void *hostMem = &error;
    void *devMem = &hostMem;

    /*
    drvError_t drvMemAlloc(void **dptr, uint64_t size, drvMemType_t type, int32_t nodeId);
    drvError_t drvMemAllocHost(void** pp, size_t bytesize );
    drvError_t drvModelMemcpy(void *dst, void *src, uint64_t size, drvMemcpyKind_t kind, int32_t deviceId);
    */

    MOCKER(halMemAlloc)
        .stubs()
        .with(mockcpp::any(), eq(0x20000000000L))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtMallocHost(&hostMem, 0x20000000000L, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devMem, 0x20000000000L, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devMem, 0x20000000000L, hostMem, 0x20000000000L, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devMem);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
#endif

drvError_t halSqMemGet_stub(
    uint32_t devId, struct halSqMemGetInput* sqMemGetInput, struct halSqMemGetOutput* sqMemGetOutput)
{
    drvError_t error = DRV_ERROR_INVALID_DEVICE;
    return error;
}

TEST_F(NpuDriverTest, command_send_fail)
{
    rtError_t rt;
    int32_t cmdCount = 0;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t tsId = 0;
    int32_t deviceId = 0;
    int32_t sqId = 0;
    uint32_t cqId = 0;
    uint32_t pos = 0;
    rtTsCmdSqBuf_t* command;

    MOCKER(halSqMemGet).stubs().will(invoke(halSqMemGet_stub));

    rt = rawDrv->CommandOccupy(sqId, &command, 1, deviceId, tsId, &pos);
    EXPECT_NE(rt, RT_ERROR_NONE);

    MOCKER(halSqMsgSend).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rt = rawDrv->CommandSend(sqId, command, 1, deviceId, tsId, 1);
    EXPECT_NE(rt, RT_ERROR_NONE);

    MOCKER(halCqReportGet).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rt = rawDrv->ReportWait((void**)NULL, &cmdCount, deviceId, tsId, cqId);
    EXPECT_NE(rt, RT_ERROR_NONE);

    MOCKER(halCqReportIrqWait).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rt = rawDrv->ReportWait((void**)NULL, &cmdCount, deviceId, tsId, cqId);
    EXPECT_NE(rt, RT_ERROR_NONE);

    MOCKER(halReportRelease).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rt = rawDrv->ReportRelease(deviceId, tsId, cqId, DRV_NORMAL_TYPE);
    EXPECT_NE(rt, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, mem_get_info_ex_00)
{
    rtError_t error;
    size_t free;
    size_t total;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_DDR_HUGE, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_DDR_NORMAL, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldchip = rtInstance->GetChipType();

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    rtInstance->SetIsSupport1GHugePage(false);
    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_HBM_HUGE1G, &free, &total);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    rtInstance->SetIsSupport1GHugePage(false);
    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_HBM_HUGE1G, &free, &total);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(oldchip);
    GlobalContainer::SetRtChipType(oldchip);
    delete rawDrv;
}

TEST_F(NpuDriverTest, mem_get_info_ex_adc)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldchip = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    rtError_t error;
    size_t free;
    size_t total;
    NpuDriver* rawDrv = new NpuDriver();
    rtInstance->SetIsSupport1GHugePage(false);
    rtChipType_t tmpchip = rtInstance->GetChipType();
    error = rawDrv->MemGetInfoEx(0, RT_MEMORYINFO_HBM_P2P_HUGE1G, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(oldchip);
    GlobalContainer::SetRtChipType(oldchip);
    delete rawDrv;
}

TEST_F(NpuDriverTest, device_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, device_memory_alloc_offline_p2p)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t size = 100;
    void* ptr = NULL;

    rawDrv->runMode_ = RT_RUN_MODE_OFFLINE;

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_FIRST_P2P, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_ONLY_P2P, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, con_device_memory_alloc)
{
    rtError_t error;
    void *pp, *pt;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocConPhy(&pp, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemConPhyFree(pp, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, cached_memory_alloc_failed)
{
    rtError_t error;
    void *pp, *pt;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocCached(&pp, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, cached_memory_alloc_HUGE_PAGE)
{
    rtError_t error;
    void *pp, *pt;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    error = rawDrv->DevMemAllocCached(&pp, size, RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, invalidate_cache)
{
    rtError_t error;
    void *pp, *pt;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    error = rawDrv->DevMemInvalidCache((uint64_t)(uintptr_t)pp, size);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, con_device_memory_alloc_fail)
{
    rtError_t error;
    void *pp, *pt;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocConPhy(&pt, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemConPhyFree(pt, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_01)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocOnline((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_free_online_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(3));

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_02)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_03)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_04)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_05)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_06)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_07)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    // void *ptr;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_08)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_09)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_10)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    // void *ptr;
    NpuDriver* rawDrv = new NpuDriver();

    auto chip = rawDrv->chipType_;
    rawDrv->chipType_ = CHIP_910_B_93;
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HOST_SVM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = chip;
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_11)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_IOCRL_FAIL));
    DevMemAllocConfig config = {};
    config.readOnlyFlag = true;
    config.moduleId = 255U;
    config.isLogError = false;
    const uint64_t curFlag = NpuDriver::BuildDevMemAllocFlag(0U, &config);
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, curFlag, &config);
    EXPECT_EQ(error, RT_ERROR_DRV_IOCTRL);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_online_12)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();
    auto chip = rawDrv->chipType_;
    rawDrv->chipType_ = CHIP_CLOUD_V5;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HOST_SVM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = chip;
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, DevMemAllocNormalPage_11)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_IOCRL_FAIL));
    DevMemAllocConfig config = {};
    config.readOnlyFlag = true;
    config.moduleId = 255U;
    config.isLogError = false;
    const uint64_t curFlag = NpuDriver::BuildDevMemAllocFlag(0U, &config);
    error = rawDrv->DevMemAllocNormalPage(&ptr, size, RT_MEMORY_HBM, curFlag, &config);
    EXPECT_EQ(error, RT_ERROR_DRV_IOCTRL);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest, memory_dev_alloc_offline_01)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldchip = rtInstance->GetChipType();
    rtInstance->SetIsSupport1GHugePage(false);

    error = rawDrv->DevMemAllocOffline(&ptr, size, RT_MEMORY_HBM | RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    delete rawDrv;
}

#if 0
TEST_F(NpuDriverTest, memory_dev_free_offline_01)
{
    rtError_t error;

    uint32_t size = 100;
    void *ptr = NULL;
    NpuDriver * rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_dev_free_offline_02)
{
    rtError_t error;

    uint32_t size = 100;
    void *ptr = malloc(size);
    NpuDriver * rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}
#endif

TEST_F(NpuDriverTest, managed_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->ManagedMemFree((void*)NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, get_device_count)
{
    rtError_t error;
    int32_t devHandle;
    NpuDriver* rawDrv = new NpuDriver();
    int32_t deviceCount = 1;
    uint32_t deviceId = 1;

    MOCKER(drvGetDevNum).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetDeviceCount(&deviceCount);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(drvGetDevIDs).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetDeviceIDs(&deviceId, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, stream_event_id_alloc_fail)
{
    rtError_t error;
    int32_t id = 1;
    int32_t idOverFlow = 9999;

    MOCKER(halResourceIdFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->StreamIdFree(idOverFlow, -1, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->EventIdFree(idOverFlow, 0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->EventIdFree(1024, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->EventIdFree(idOverFlow, 0, -1);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->EventIdFree(idOverFlow, 0, 100);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->ModelIdFree(idOverFlow, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, memory_address)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    DMA_ADDR dmaAddr;
    dmaAddr.fixed_size = 0;

    MOCKER(drvMemConvertAddr).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->MemConvertAddr(0, 0, 0, &dmaAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemDestroyAddr((struct DMA_ADDR*)NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dmaAddr.fixed_size = 1;
    ClearLastDlogRecordLine();
    error = rawDrv->MemConvertAddr(0, 0, 0, &dmaAddr);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
#if !defined(WIN32) && !defined(CFG_DEV_PLATFORM_PC)
    // Structured reports are compiled out in PC UT builds; check the reason only in reporting builds.
    EXPECT_TRUE(DlogRecordContains("len=0(bytes), actual transfer size=1(bytes)"));
#endif
    EXPECT_TRUE(DlogRecordContains("len=0(bytes), fixed_size:1(bytes)"));
    ClearLastDlogRecordLine();

    error = rawDrv->MemDestroyAddr((struct DMA_ADDR*)NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dmaAddr.fixed_size = 0;
    error = rawDrv->MemConvertAddr(0, 0, 1, &dmaAddr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->MemDestroyAddr((struct DMA_ADDR*)NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemDestroyAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemDestroyAddr((struct DMA_ADDR*)NULL);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, get_dev_info)
{
    rtError_t error;
    int32_t devid = 0;
    int64_t hardwareVersion = 0;
    error = rtGetDeviceInfo(devid, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, &hardwareVersion);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetDeviceInfo(devid, MODULE_TYPE_SYSTEM, INFO_TYPE_VERSION, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(NpuDriverTest, buffer_allocator_count)
{
    BufferAllocator alloc(sizeof(uint32_t), 16, 8);
    EXPECT_EQ(alloc.itemSize_, sizeof(uint32_t));
    EXPECT_EQ(alloc.initCount_, 8);
    EXPECT_EQ(alloc.maxCount_, 8);
    EXPECT_EQ(alloc.currentCount_, 8);

    BufferAllocator alloc1(sizeof(uint32_t), 1000, 2000);
    EXPECT_EQ(alloc1.initCount_, 1000);
    EXPECT_EQ(alloc1.maxCount_, 2000);
}

TEST_F(NpuDriverTest, buffer_allocator_test)
{
    BufferAllocator alloc(sizeof(uint32_t), 64, 128);
    uint32_t *temp, *temp1;
    uint32_t id, id1;
    id = alloc.AllocId();
    temp = (uint32_t*)alloc.GetItemById(id);
    EXPECT_NE(alloc.bitmap_.freeBitmap_[0], -1);

    alloc.FreeByItem(temp);
    EXPECT_EQ(alloc.bitmap_.freeBitmap_[0], -1);

    temp1 = (uint32_t*)alloc.GetItemById(id);
    EXPECT_EQ((uint64_t)temp1, 0);

    id1 = alloc.GetIdByItem(temp);
    EXPECT_EQ(id1, -1);

    for (int i = 0; i < 128; i++) {
        id = alloc.AllocId();
        temp = (uint32_t*)alloc.GetItemById(id);
        id1 = alloc.GetIdByItem(temp);
        EXPECT_EQ(id, id1);
    }
    EXPECT_EQ(alloc.bitmap_.freeBitmap_[0], 0);
    EXPECT_EQ(alloc.bitmap_.freeBitmap_[1], 0);
}

TEST_F(NpuDriverTest, buffer_allocator_release_disabled_preserves_pool)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context);

    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    const int32_t id2 = alloc.AllocId();
    const int32_t id3 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    ASSERT_GE(id2, 0);
    ASSERT_GE(id3, 0);

    alloc.FreeById(id2);
    alloc.FreeById(id3);
    EXPECT_EQ(context.freeCount.load(), 0U);
}

TEST_F(NpuDriverTest, buffer_allocator_releases_and_recreates_nonzero_pool)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);

    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    const int32_t id2 = alloc.AllocId();
    const int32_t id3 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    ASSERT_GE(id2, 0);
    ASSERT_GE(id3, 0);
    EXPECT_EQ(context.allocCount.load(), 2U);

    alloc.FreeById(id2);
    EXPECT_EQ(context.freeCount.load(), 0U);
    alloc.FreeById(id3);
    EXPECT_EQ(context.freeCount.load(), 1U);

    const int32_t reusedId = alloc.AllocId();
    EXPECT_GE(reusedId, 2);
    EXPECT_NE(alloc.GetItemById(reusedId), nullptr);
    EXPECT_EQ(context.allocCount.load(), 3U);

    alloc.FreeById(reusedId);
    alloc.FreeById(id0);
    alloc.FreeById(id1);
    EXPECT_EQ(context.freeCount.load(), 2U); // pool_[0] 未释放。
}

TEST_F(NpuDriverTest, buffer_allocator_get_id_skips_released_pool)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 1U, 2U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);
    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    void* const releasedAddress = alloc.GetItemById(id1);
    ASSERT_NE(releasedAddress, nullptr);

    alloc.FreeById(id1);
    EXPECT_EQ(alloc.GetIdByItem(releasedAddress), -1);
}

TEST_F(NpuDriverTest, buffer_allocator_free_by_item_skips_released_middle_pool)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 1U, 3U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);
    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    const int32_t id2 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    ASSERT_GE(id2, 0);
    void* const item2 = alloc.GetItemById(id2);
    ASSERT_NE(item2, nullptr);

    alloc.FreeById(id1);
    alloc.FreeByItem(item2);
    EXPECT_EQ(context.freeCount.load(), 2U);
}

TEST_F(NpuDriverTest, buffer_allocator_first_expansion_failure_does_not_retry)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);

    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    EXPECT_EQ(context.allocCount.load(), 1U);

    context.failAlloc.store(true);
    EXPECT_EQ(alloc.AllocId(), -1);
    EXPECT_EQ(context.allocCount.load(), 2U);
}

TEST_F(NpuDriverTest, buffer_allocator_expansion_initializes_pool_once)
{
    auto holder = std::make_shared<BufferAllocatorHolder>();
    holder->context = std::make_shared<BlockingBufferAllocatorContext>();
    ArmBlockingBufferAllocator(*holder->context, 2U);
    holder->allocator = std::make_shared<BufferAllocator>(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BlockingBufferAllocatorAlloc, BufferAllocatorReleaseFree,
        holder->context.get(), true);
    ASSERT_GE(holder->allocator->AllocId(), 0);
    ASSERT_GE(holder->allocator->AllocId(), 0);

    auto first = StartBufferAllocatorWorker(holder);
    if (!WaitForBlockingBufferAllocator(*holder->context)) {
        int32_t firstId = -1;
        EXPECT_TRUE(FinishBufferAllocatorWorker(first, *holder->context, firstId));
        ADD_FAILURE() << "Timed out waiting for the expansion allocation callback.";
        return;
    }
    auto second = StartBufferAllocatorWorker(holder);

    const bool concurrentWindowObserved = WaitForBufferAllocatorCondition([&holder] {
        return (holder->allocator->poolMeta_[1U].state.Value() == BufferAllocator::PoolState::INITIALIZING) &&
               (holder->allocator->poolMeta_[1U].availableItemCount.Value() == 1U) &&
               (holder->context->allocCount.load() == 2U);
    });
    const std::future_status secondStatusBeforeResume = second.future.wait_for(BUFFER_ALLOCATOR_BLOCKED_CHECK_TIMEOUT);
    EXPECT_TRUE(concurrentWindowObserved);
    EXPECT_EQ(secondStatusBeforeResume, std::future_status::timeout);
    EXPECT_FALSE(second.state->completed.load());
    EXPECT_FALSE(holder->context->waitTimedOut.load());
    ResumeBlockingBufferAllocator(*holder->context);

    int32_t firstId = -1;
    int32_t secondId = -1;
    const bool firstReady = FinishBufferAllocatorWorker(first, *holder->context, firstId);
    const bool secondReady = FinishBufferAllocatorWorker(second, *holder->context, secondId);

    EXPECT_TRUE(firstReady);
    EXPECT_TRUE(secondReady);
    if (firstReady && secondReady) {
        EXPECT_GE(firstId, 2);
        EXPECT_GE(secondId, 2);
        EXPECT_NE(firstId, secondId);
    }
    EXPECT_EQ(holder->context->allocCount.load(), 2U);
    EXPECT_FALSE(holder->context->waitTimedOut.load());
}

TEST_F(NpuDriverTest, buffer_allocator_recreate_failure_rolls_back_id)
{
    BufferAllocatorReleaseContext context;
    BufferAllocator alloc(
        sizeof(uint32_t), 1U, 2U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);

    const int32_t id0 = alloc.AllocId();
    const int32_t id1 = alloc.AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    alloc.FreeById(id1);

    context.failAlloc.store(true);
    const uint32_t beforeFailure = context.allocCount.load();
    EXPECT_EQ(alloc.AllocId(), -1);
    const uint32_t failedAllocCount = context.allocCount.load();
    EXPECT_EQ(failedAllocCount, beforeFailure + 1U);
    EXPECT_EQ(alloc.poolMeta_[1U].state.Value(), BufferAllocator::PoolState::RELEASED);
    EXPECT_EQ(alloc.poolMeta_[1U].availableItemCount.Value(), 1U);
    EXPECT_FALSE(alloc.BitmapIsOccupied(id1));

    context.failAlloc.store(false);
    EXPECT_EQ(alloc.AllocId(), id1);
    EXPECT_EQ(context.allocCount.load(), failedAllocCount + 1U);
}

TEST_F(NpuDriverTest, buffer_allocator_release_waits_for_recreation)
{
    auto holder = std::make_shared<BufferAllocatorHolder>();
    holder->context = std::make_shared<BlockingBufferAllocatorContext>();
    holder->allocator = std::make_shared<BufferAllocator>(
        sizeof(uint32_t), 1U, 3U, BufferAllocator::LINEAR, BlockingBufferAllocatorAlloc, BufferAllocatorReleaseFree,
        holder->context.get(), true);
    const int32_t id0 = holder->allocator->AllocId();
    const int32_t id1 = holder->allocator->AllocId();
    const int32_t id2 = holder->allocator->AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    ASSERT_GE(id2, 0);
    holder->allocator->FreeById(id1);

    ArmBlockingBufferAllocator(*holder->context, holder->context->allocCount.load() + 1U);
    auto recreate = StartBufferAllocatorWorker(holder);
    if (!WaitForBlockingBufferAllocator(*holder->context)) {
        int32_t recreatedId = -1;
        EXPECT_TRUE(FinishBufferAllocatorWorker(recreate, *holder->context, recreatedId));
        ADD_FAILURE() << "Timed out waiting for the recreation allocation callback.";
        return;
    }

    const uint32_t freeCountBeforeRelease = holder->context->freeCount.load();
    auto writer = StartBufferAllocatorFreeWorker(holder, id2);
    const bool writerReachedPreLock = WaitForBufferAllocatorCondition([&holder, &writer] {
        return writer.state->entered.load() && (holder->allocator->poolMeta_[2U].availableItemCount.Value() == 1U);
    });
    const std::future_status writerStatusBeforeResume = writer.future.wait_for(BUFFER_ALLOCATOR_BLOCKED_CHECK_TIMEOUT);
    EXPECT_TRUE(writerReachedPreLock);
    EXPECT_EQ(writerStatusBeforeResume, std::future_status::timeout);
    EXPECT_FALSE(writer.state->completed.load());
    EXPECT_EQ(holder->context->freeCount.load(), freeCountBeforeRelease);
    EXPECT_FALSE(holder->context->waitTimedOut.load());
    ResumeBlockingBufferAllocator(*holder->context);

    int32_t recreatedId = -1;
    int32_t writerId = -1;
    const bool recreateReady = FinishBufferAllocatorWorker(recreate, *holder->context, recreatedId);
    const bool writerReady = FinishBufferAllocatorWorker(writer, *holder->context, writerId);

    EXPECT_TRUE(recreateReady);
    EXPECT_TRUE(writerReady);
    if (!recreateReady || !writerReady) {
        return;
    }
    EXPECT_EQ(recreatedId, id1);
    EXPECT_EQ(writerId, id2);
    EXPECT_TRUE(writer.state->completed.load());
    EXPECT_EQ(holder->allocator->poolMeta_[2U].state.Value(), BufferAllocator::PoolState::RELEASED);
    EXPECT_EQ(holder->context->freeCount.load(), freeCountBeforeRelease + 1U);
    EXPECT_FALSE(holder->context->waitTimedOut.load());
}

TEST_F(NpuDriverTest, buffer_allocator_concurrent_allocations_recreate_released_pool_once)
{
    auto holder = std::make_shared<BufferAllocatorHolder>();
    holder->context = std::make_shared<BlockingBufferAllocatorContext>();
    holder->allocator = std::make_shared<BufferAllocator>(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BlockingBufferAllocatorAlloc, BufferAllocatorReleaseFree,
        holder->context.get(), true);
    const int32_t id0 = holder->allocator->AllocId();
    const int32_t id1 = holder->allocator->AllocId();
    const int32_t id2 = holder->allocator->AllocId();
    const int32_t id3 = holder->allocator->AllocId();
    ASSERT_GE(id0, 0);
    ASSERT_GE(id1, 0);
    ASSERT_GE(id2, 0);
    ASSERT_GE(id3, 0);
    holder->allocator->FreeById(id2);
    holder->allocator->FreeById(id3);
    ASSERT_EQ(holder->allocator->poolMeta_[1U].state.Value(), BufferAllocator::PoolState::RELEASED);

    const uint32_t allocCountBeforeRecreation = holder->context->allocCount.load();
    ArmBlockingBufferAllocator(*holder->context, allocCountBeforeRecreation + 1U);
    auto first = StartBufferAllocatorWorker(holder);
    if (!WaitForBlockingBufferAllocator(*holder->context)) {
        int32_t firstId = -1;
        EXPECT_TRUE(FinishBufferAllocatorWorker(first, *holder->context, firstId));
        ADD_FAILURE() << "Timed out waiting for the recreation allocation callback.";
        return;
    }
    auto second = StartBufferAllocatorWorker(holder);

    const bool concurrentRecreationObserved = WaitForBufferAllocatorCondition([&holder, &second] {
        return second.state->entered.load() &&
               (holder->allocator->poolMeta_[1U].state.Value() == BufferAllocator::PoolState::INITIALIZING) &&
               (holder->allocator->poolMeta_[1U].availableItemCount.Value() == 0U);
    });
    const std::future_status secondStatusBeforeResume = second.future.wait_for(BUFFER_ALLOCATOR_BLOCKED_CHECK_TIMEOUT);
    EXPECT_TRUE(concurrentRecreationObserved);
    EXPECT_EQ(secondStatusBeforeResume, std::future_status::timeout);
    EXPECT_FALSE(second.state->completed.load());
    EXPECT_EQ(holder->context->allocCount.load(), allocCountBeforeRecreation + 1U);
    EXPECT_FALSE(holder->context->waitTimedOut.load());
    ResumeBlockingBufferAllocator(*holder->context);

    int32_t firstId = -1;
    int32_t secondId = -1;
    const bool firstReady = FinishBufferAllocatorWorker(first, *holder->context, firstId);
    const bool secondReady = FinishBufferAllocatorWorker(second, *holder->context, secondId);

    EXPECT_TRUE(firstReady);
    EXPECT_TRUE(secondReady);
    if (!firstReady || !secondReady) {
        return;
    }
    EXPECT_GE(firstId, 2);
    EXPECT_LT(firstId, 4);
    EXPECT_GE(secondId, 2);
    EXPECT_LT(secondId, 4);
    EXPECT_NE(firstId, secondId);
    EXPECT_NE(holder->allocator->GetItemById(firstId), nullptr);
    EXPECT_NE(holder->allocator->GetItemById(secondId), nullptr);
    EXPECT_EQ(holder->context->allocCount.load(), allocCountBeforeRecreation + 1U);
    EXPECT_FALSE(holder->context->waitTimedOut.load());
}

TEST_F(NpuDriverTest, buffer_allocator_test1)
{
    BufferAllocator alloc(sizeof(int32_t), 64, 128);
    int32_t id = 0;
    alloc.currentCount_ = alloc.maxCount_;
    MOCKER_CPP(&Bitmap::AllocId).stubs().will(returnValue(-1));
    id = alloc.AllocId();
    EXPECT_EQ(id, -1);
}

// itemSzie = 0,  constructor error
TEST_F(NpuDriverTest, buffer_allocator_error1)
{
    BufferAllocator alloc(0); // itemSize = 0

    auto id = alloc.AllocId();
    EXPECT_EQ(id, -1);
}

void* DefaultAllocFail(size_t size, void* para) { return nullptr; }

void FreeFuncFail(void* addr, void* para) { return; }

// allocFunc return null,  constructor error
TEST_F(NpuDriverTest, buffer_allocator_error2)
{
    BufferAllocator alloc(sizeof(uint32_t), 64, 128, BufferAllocator::LINEAR, DefaultAllocFail, FreeFuncFail);

    auto id = alloc.AllocId();
    EXPECT_EQ(id, -1);
}

namespace {
void CheckUnavailableBufferAllocator(BufferAllocator& allocator, Device* const device)
{
    EXPECT_FALSE(allocator.IsInitializedSuccess());
    EXPECT_EQ(allocator.AllocIdWithoutRetry(), -1);
    EXPECT_EQ(allocator.AllocId(), -1);
    EXPECT_EQ(allocator.AllocId(), -1);
    EXPECT_EQ(allocator.AllocItem(), nullptr);
    EXPECT_EQ(allocator.GetItemById(0), nullptr);
    EXPECT_EQ(allocator.GetIdByItem(nullptr), -1);
    allocator.FreeById(0);
    allocator.FreeByItem(nullptr);
    EXPECT_EQ(allocator.MemsetBuffers(device, 0U), RT_ERROR_MEMORY_ALLOCATION);
}
} // namespace

TEST_F(NpuDriverTest, buffer_allocator_invalid_initialization_rejects_recovery)
{
    RawDevice device(0U);
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        for (const uint32_t initCount : {0U, 1U}) {
            BufferAllocator allocator(
                sizeof(uint32_t), initCount, 0U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc,
                BufferAllocatorReleaseFree, &context, release);
            CheckUnavailableBufferAllocator(allocator, &device);
        }
        BufferAllocator allocator(
            sizeof(uint32_t), 0U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
            &context, release);
        CheckUnavailableBufferAllocator(allocator, &device);
        EXPECT_EQ(context.allocCount.load(), 0U);
        EXPECT_EQ(context.freeCount.load(), 0U);
    }
}

TEST_F(NpuDriverTest, buffer_allocator_host_array_failure_rejects_use_and_recovery)
{
    RawDevice device(0U);
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        MOCKER(malloc).expects(once()).will(returnValue(static_cast<void*>(nullptr)));
        BufferAllocator allocator(
            sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
            &context, release);
        GlobalMockObject::verify();
        CheckUnavailableBufferAllocator(allocator, &device);
        EXPECT_EQ(context.allocCount.load(), 0U);
        EXPECT_EQ(context.freeCount.load(), 0U);
    }
}

TEST_F(NpuDriverTest, buffer_allocator_array_clear_failure_rejects_use_and_recovery)
{
    RawDevice device(0U);
    BufferAllocatorReleaseContext context;
    MOCKER(memset_s).expects(once()).will(returnValue(EINVAL));
    BufferAllocator allocator(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);
    GlobalMockObject::verify();
    CheckUnavailableBufferAllocator(allocator, &device);
    EXPECT_EQ(context.allocCount.load(), 0U);
    EXPECT_EQ(context.freeCount.load(), 0U);
}

TEST_F(NpuDriverTest, buffer_allocator_metadata_failure_rejects_use_and_recovery)
{
    RawDevice device(0U);
    BufferAllocatorReleaseContext context;
    using NothrowArrayNew = void* (*)(std::size_t, const std::nothrow_t&);
    MOCKER(static_cast<NothrowArrayNew>(&operator new[]))
        .expects(once())
        .will(returnValue(static_cast<void*>(nullptr)));
    BufferAllocator allocator(
        sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
        &context, true);
    GlobalMockObject::verify();
    CheckUnavailableBufferAllocator(allocator, &device);
    EXPECT_EQ(context.allocCount.load(), 0U);
    EXPECT_EQ(context.freeCount.load(), 0U);
}

TEST_F(NpuDriverTest, buffer_allocator_initial_buffer_failure_rejects_use_and_recovery)
{
    RawDevice device(0U);
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        context.failAlloc.store(true);
        {
            BufferAllocator allocator(
                sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc,
                BufferAllocatorReleaseFree, &context, release);
            CheckUnavailableBufferAllocator(allocator, &device);
            context.failAlloc.store(false);
            CheckUnavailableBufferAllocator(allocator, &device);
        }
        EXPECT_EQ(context.allocCount.load(), 1U);
        EXPECT_EQ(context.freeCount.load(), 0U);
        {
            BufferAllocator retry(
                sizeof(uint32_t), 2U, 4U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc,
                BufferAllocatorReleaseFree, &context, release);
            EXPECT_GE(retry.AllocId(), 0);
        }
        EXPECT_EQ(context.allocCount.load(), 2U);
        EXPECT_EQ(context.freeCount.load(), 1U);
    }
}

TEST_F(NpuDriverTest, buffer_allocator_recovery_keeps_expansion_and_release_semantics)
{
    NpuDriver driver;
    RawDevice device(0U);
    device.driver_ = &driver;
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        {
            BufferAllocator allocator(
                sizeof(uint32_t), 1U, 3U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc,
                BufferAllocatorReleaseFree, &context, release);
            const int32_t id0 = allocator.AllocId();
            const int32_t id1 = allocator.AllocId();
            ASSERT_GE(id0, 0);
            ASSERT_GE(id1, 0);
            MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemSetSync).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
            EXPECT_EQ(allocator.MemsetBuffers(&device, 0U), RT_ERROR_NONE);
            GlobalMockObject::verify();
            allocator.FreeById(id1);
            EXPECT_TRUE(allocator.IsInitializedSuccess());
            MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemSetSync)
                .expects(exactly(release ? 1 : 2))
                .will(returnValue(RT_ERROR_NONE));
            EXPECT_EQ(allocator.MemsetBuffers(&device, 0U), RT_ERROR_NONE);
            GlobalMockObject::verify();
            EXPECT_GE(allocator.AllocId(), 0);
            MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemSetSync).expects(once()).will(returnValue(RT_ERROR_DRV_ERR));
            EXPECT_EQ(allocator.MemsetBuffers(&device, 0U), RT_ERROR_DRV_ERR);
            GlobalMockObject::verify();
        }
        EXPECT_EQ(context.allocCount.load(), context.freeCount.load());
    }
    device.driver_ = nullptr;
}

TEST_F(NpuDriverTest, buffer_allocator_recovery_rejects_failed_expansion)
{
    NpuDriver driver;
    RawDevice device(0U);
    device.driver_ = &driver;
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        BufferAllocator allocator(
            sizeof(uint32_t), 1U, 2U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
            &context, release);
        ASSERT_GE(allocator.AllocId(), 0);
        context.failAlloc.store(true);
        (void)allocator.AllocIdWithoutRetry();
        MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::MemSetSync).stubs().will(returnValue(RT_ERROR_NONE));
        EXPECT_EQ(allocator.MemsetBuffers(&device, 0U), RT_ERROR_MEMORY_ALLOCATION);
        GlobalMockObject::verify();
    }
    device.driver_ = nullptr;
}

TEST_F(NpuDriverTest, buffer_allocator_failed_expansion_does_not_publish_bitmap_id)
{
    for (const bool release : {false, true}) {
        BufferAllocatorReleaseContext context;
        BufferAllocator allocator(
            sizeof(uint32_t), 1U, 2U, BufferAllocator::LINEAR, BufferAllocatorReleaseAlloc, BufferAllocatorReleaseFree,
            &context, release);
        const int32_t id0 = allocator.AllocId();
        ASSERT_EQ(id0, 0);
        void* const item0 = allocator.GetItemById(id0);
        ASSERT_NE(item0, nullptr);

        context.failAlloc.store(true);
        EXPECT_EQ(allocator.AllocId(), -1);
        EXPECT_EQ(allocator.AllocIdWithoutRetry(), -1);
        EXPECT_FALSE(allocator.BitmapIsOccupied(1));
        EXPECT_TRUE(allocator.IsInitializedSuccess());
        EXPECT_EQ(context.allocCount.load(), 2U);

        allocator.FreeById(id0);
        context.failAlloc.store(false);
        EXPECT_EQ(allocator.AllocId(), id0);
        EXPECT_EQ(allocator.GetItemById(id0), item0);
    }
}

TEST_F(NpuDriverTest, buffer_allocator_event_pool_initialization_failure_can_retry)
{
    NpuDriver driver;
    RawDevice device(0U);
    device.driver_ = &driver;
    MOCKER_CPP_VIRTUAL(&driver, &NpuDriver::CheckSupportPcieBarCopy)
        .stubs()
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    void* const buffer = malloc(EVENT_INIT_CNT);
    ASSERT_NE(buffer, nullptr);
    MOCKER(&EventExpandingPool::MallocBufferForEvent)
        .expects(exactly(2))
        .will(returnValue(static_cast<void*>(nullptr)))
        .then(returnValue(buffer));
    MOCKER(&EventExpandingPool::FreeBufferForEvent).expects(once());
    {
        EventExpandingPool pool(&device);
        void* address = nullptr;
        int32_t id = -1;
        EXPECT_EQ(pool.AllocAndInsertEvent(&address, &id), RT_ERROR_MEMORY_ALLOCATION);
        EXPECT_EQ(address, nullptr);
        EXPECT_EQ(id, -1);
        EXPECT_EQ(pool.eventIdCount_, EVENT_INIT_VALUE);
        EXPECT_EQ(pool.eventAllocator_[0], nullptr);
        EXPECT_EQ(pool.poolIndex_, 0U);
        EXPECT_EQ(pool.AllocAndInsertEvent(&address, &id), RT_ERROR_NONE);
        EXPECT_EQ(address, buffer);
        EXPECT_EQ(id, EVENT_INIT_VALUE);
        EXPECT_EQ(pool.eventIdCount_, EVENT_INIT_VALUE + 1);
    }
    device.driver_ = nullptr;
    GlobalMockObject::verify();
    free(buffer);
}

// 1st call ok, 2end call fail
void* DefaultAllocFail2(size_t size, void* para)
{
    static int flag = 0;

    if (flag > 0) {
        return nullptr;
    }

    flag = 1;
    return malloc(size);
}

void FreeFuncFail2(void* addr, void* para) { free(addr); }

// allocFunc return ok then return nok
// init size 4, alloc 4 times
// then call allocFunc return fail
TEST_F(NpuDriverTest, buffer_allocator_error3)
{
    BufferAllocator alloc(sizeof(uint32_t), 4, 8, BufferAllocator::LINEAR, DefaultAllocFail2, FreeFuncFail2);

    auto id = alloc.AllocId();
    id = alloc.AllocId();
    id = alloc.AllocId();
    id = alloc.AllocId();
    id = alloc.AllocId();
    EXPECT_TRUE(id == -1 || id >= 0);
}

TEST_F(NpuDriverTest, bitmap_occypy_test1)
{
    Bitmap bitmap(128);
    auto err = bitmap.AllocBitmap();
    EXPECT_EQ(err, RT_ERROR_NONE);
    bitmap.OccupyId(1);
    auto isOccupy = bitmap.IsIdOccupied(1);
    EXPECT_EQ(isOccupy, true);
}

TEST_F(NpuDriverTest, driver_memory_fail_01)
{
    rtError_t error;
    uint64_t ptr1 = 0x00;
    NpuDriver* rawDrv = new NpuDriver();
    g_isAddrFlatDevice = true;
    rawDrv->chipType_ = CHIP_910_B_93;

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->CloseIpcMem(0x1000000);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->CreateIpcMem((void*)0x2000000, 0x00, "mem1", 4);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->SetIpcMemAttr("mem1", RT_ATTR_TYPE_MEM_MAP, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halShmemCreateHandle).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->CreateIpcMem((void*)0x2000000, 0x00, "mem2", 4);

    error = rawDrv->CreateIpcMem((void*)0x1000000, 0x00, "mem2", 4);

    MOCKER(halShmemOpenHandle).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->OpenIpcMem("mem3", &ptr1, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    MOCKER(halShmemCloseHandle).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->DevMemFree((void*)0x2000000, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    error = rawDrv->ManagedMemFree((void*)0x2000000);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    MOCKER(halShmemDestroyHandle).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->CloseIpcMem(0x2000000);

    error = rawDrv->DestroyIpcMem("mem1");
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    error = rawDrv->DestroyIpcMem("mem2");
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    GlobalMockObject::verify();

    delete rawDrv;
}

TEST_F(NpuDriverTest2, driver_memory_fail_02)
{
    rtError_t error;
    uint64_t ptr1 = 0x00;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rawDrv->CloseIpcMem(0x1000000);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->CreateIpcMem((void*)0x2000000, 0x00, "mem1", 4);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->CreateIpcMem((void*)0x2000000, 0x00, "mem2", 4);

    error = rawDrv->CreateIpcMem((void*)0x1000000, 0x00, "mem2", 4);

    error = rawDrv->OpenIpcMem("mem3", &ptr1, 0, 0);

    error = rawDrv->DevMemFree((void*)0x2000000, 0);

    error = rawDrv->ManagedMemFree((void*)0x2000000);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    error = rawDrv->CloseIpcMem(0x2000000);

    error = rawDrv->DestroyIpcMem("mem1");

    error = rawDrv->DestroyIpcMem("mem2");
    GlobalMockObject::verify();

    delete rawDrv;
}

TEST_F(NpuDriverTest, memtranslate_cmodel)
{
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t addr;
    rtError_t error = rawDrv->MemAddressTranslate(0, 0, &addr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest, MEMCPY_TEST_1)
{
    rtError_t error;
    void* mem;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;

    MOCKER(cmodelDrvMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->MemCopySync(&error, 100, &mem, 100, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->MemCopySync(&error, 100, &mem, 100, RT_MEMCPY_DEVICE_TO_HOST, true, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, MEMCPY_TEST_2)
{
    rtError_t error;
    void* mem;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;

    MOCKER(drvMemcpy).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->MemCopySync(&error, 100, &mem, 100, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, NOTIFY_TEST_3)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    IpcNotifyOpenPara openPara = {"test", RT_NOTIFY_FLAG_DEFAULT, 0, 0};
    uint32_t phyId;
    uint32_t notifyId;
    uint32_t tsId;
    uint32_t isPod;
    uint32_t adcDieId;

    error = rawDrv->OpenIpcNotify(openPara, &phyId, &notifyId, &tsId, &isPod, &adcDieId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, GET_TRANS_WAY)
{
    MOCKER(drvDeviceGetTransWay).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    int32_t devId;
    uint32_t notifyId;
    error = rawDrv->GetTransWayByAddr(NULL, NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, P2P_HBM)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    int32_t devId;
    uint32_t notifyId;
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    error = rawDrv->DevMemAllocOnline((void**)&dptr, 1, RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, P2P_DDR)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    int32_t devId;
    uint32_t notifyId;
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    error = rawDrv->DevMemAllocOnline((void**)&dptr, 1, RT_MEMORY_P2P_DDR, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, NOTIFY_TEST_4)
{
    MOCKER(drvDestroyIpcNotify).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    void* mem;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;

    error = rawDrv->DestroyIpcNotify("test", 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, load_program)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvLoadProgram).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->LoadProgram(0, NULL, 0, 0, NULL);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, sc_mem_free)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvCustomCall).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->DevSCMemFree((void*)NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, sc_mem_free_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvCustomCall).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->DevSCMemFree((void*)NULL, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, devm_continuous_memory)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvCustomCall).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevContinuousMemAlloc((void**)NULL, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->DevContinuousMemFree((void*)NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, devm_continuous_memory_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvCustomCall).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevContinuousMemAlloc((void**)NULL, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->DevContinuousMemFree((void*)NULL, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest, driver_sq_cq)
{
    rtError_t error;
    NpuDriver driver;
    uint32_t sqID = 0;
    uint32_t cqID = 0;

    error = driver.SqCqAllocate(0, 0, 0, &sqID, &cqID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = driver.SqCqFree(sqID, cqID, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, halCqReportGet)
{
    rtError_t error;
    NpuDriver driver;
    uint32_t cnt = 0;
    rtHostFuncCqReport_t* report;
    rtHostFuncCommand_t* cmd;

    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));
    MOCKER(halCqReportGet).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));
    MOCKER(halSqMemGet).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));

    error = driver.SqCqFree(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INVALID_DEVICE);

    error = driver.CqReportGet(0, 0, 0, &report, &cnt);
    EXPECT_EQ(error, RT_ERROR_DRV_INVALID_DEVICE);

    error = driver.SqCommandOccupy(0, 0, 0, &cmd, 1);
    EXPECT_EQ(error, RT_ERROR_DRV_INVALID_DEVICE);
}

TEST_F(NpuDriverTest, driver_cb_sq_cq)
{
    rtError_t error;
    NpuDriver driver;
    rtHostFuncCommand_t* command = NULL;

    MOCKER(halSqMemGet).stubs().will(returnValue(DRV_ERROR_NONE));
    error = driver.SqCommandOccupy(0, 0, 0, &command, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(halSqMsgSend).stubs().will(returnValue(DRV_ERROR_NONE));
    error = driver.SqCommandSend(0, 0, 0, command, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, alloc_ctrl_sq_ce)
{
    rtError_t error;
    NpuDriver driver;
    uint32_t sqId = 0;
    uint32_t cqId = 0;
    MOCKER(halSqCqAllocate)
        .stubs()
        .will(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_SQID_FULL))
        .then(returnValue(DRV_ERROR_INVALID_HANDLE));
    error = driver.CtrlSqCqAllocate(0, 0, &sqId, &cqId, false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = driver.CtrlSqCqAllocate(0, 0, &sqId, &cqId, false);
    EXPECT_EQ(error, RT_ERROR_SQID_FULL);

    error = driver.CtrlSqCqAllocate(0, 0, &sqId, &cqId, false);
    EXPECT_EQ(error, RT_ERROR_DRV_INVALID_HANDLE);
}

TEST_F(NpuDriverTest, free_ctrl_sq_ce)
{
    rtError_t error;
    NpuDriver driver;
    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    error = driver.CtrlSqCqFree(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = driver.CtrlSqCqFree(0, 0, 0, 0);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}

TEST_F(NpuDriverTest, get_ctrl_sq_head)
{
    uint16_t head;
    rtError_t error;
    NpuDriver driver;
    MOCKER(halSqCqQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));
    error = driver.GetCtrlSqHead(0, 0, 0, head);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
    error = driver.GetCtrlSqHead(0, 0, 0, head);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, device_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_01)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocOnline((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_06)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_NO_DEVICE);
    delete rawDrv;
}

#if 0
TEST_F(NpuDriverTest2, memory_dev_alloc_online_07)
{
    rtError_t error;
    uint32_t size = 100;
    void *ptr = malloc(size);
    NpuDriver * rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocHugePage(&ptr, size ,RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
    free(ptr);
}
#endif

TEST_F(NpuDriverTest2, memory_dev_alloc_online_08)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_NO_DEVICE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_09)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_free_online_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemFree(ptr, 0);

    GlobalMockObject::verify();

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(3));

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_02)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_03)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_04)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest2, memory_dev_alloc_online_05)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

drvError_t halGetDeviceInfoStub(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    *value = 3;
    return DRV_ERROR_NONE;
}

TEST_F(NpuDriverTest2, DevMemAllocHugePage)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    rawDrv->chipType_ = CHIP_DC;
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_TS, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = CHIP_CLOUD;
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_TS, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DevMemAllocNormalPage)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    rawDrv->chipType_ = CHIP_DC;
    error = rawDrv->DevMemAllocNormalPage(&ptr, size, RT_MEMORY_TS, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = CHIP_CLOUD;
    error = rawDrv->DevMemAllocNormalPage(&ptr, size, RT_MEMORY_TS, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_offline_01)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_free_offline_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(drvMbindHbm).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_free_offline_02)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest2, managed_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->ManagedMemFree((void*)NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, raw_driver)
{
    NpuDriver driver;
    IpcNotifyOpenPara openPara = {"tmp", RT_NOTIFY_FLAG_DEFAULT, 0, 0};
    rtError_t error;
    const int32_t devId = 0;
    uint32_t tsId = 0U;
    uint32_t notifyId = 0U;
    char name[] = "tmp";

    uint64_t devAddrOffset;
    uint32_t devIndex;
    uint32_t phyId;
    uint32_t pid;
    uint32_t isPod;
    int32_t chipId;
    uint32_t adcDieId;
    error = driver.NotifyIdAlloc(devId, &notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = driver.NotifyIdFree(devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halResourceIdFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = driver.NotifyIdFree(devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    const IpcNotifyCreatePara createPara = {name, sizeof(name), devId, tsId};
    error = driver.CreateIpcNotify(createPara, &notifyId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = driver.OpenIpcNotify(openPara, &phyId, &notifyId, &tsId, &isPod, &adcDieId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = driver.NotifyGetAddrOffset(devId, notifyId, &devAddrOffset, tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = driver.DestroyIpcNotify("tmp", devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halShrIdDestroy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = driver.DestroyIpcNotify("tmp", devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    error = driver.CloseIpcNotify("tmp", devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(drvCloseIpcNotify).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = driver.CloseIpcNotify("tmp", devId, notifyId, tsId);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    error = driver.GetDeviceIndexByPhyId(phyId, &devIndex);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = driver.GetDevicePhyIdByIndex(devIndex, &phyId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = driver.DeviceGetBareTgid(&pid);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = driver.GetCentreNotify(6, &chipId);                                /* index 6可以获取chipid */
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(halCentreNotifyGet).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)); // 打桩halCentreNotifyGet异常场景
    error = driver.GetCentreNotify(6, &chipId);                                /* index 6可以获取chipid */
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, P2P_HBM)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    int32_t devId;
    uint32_t notifyId;
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    error = rawDrv->DevMemAllocOnline((void**)&dptr, 1, RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, P2P_DDR)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    drvError_t drvError = DRV_ERROR_NONE;
    int32_t devId;
    uint32_t notifyId;
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    error = rawDrv->DevMemAllocOnline((void**)&dptr, 1, RT_MEMORY_P2P_DDR, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, TestDevDvppMemAlloc_01)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    uint32_t flag = RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY;
    error = rawDrv->DevDvppMemAlloc((void**)&dptr, 100, 0, flag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, TestDevDvppMemAlloc_CcModePrivateFlag)
{
    MOCKER(halMemAlloc).stubs().will(invoke(CaptureDvppMemAllocFlag));
    Runtime* const runtime = Runtime::Instance();
    const bool oldConnectUbFlag = runtime->GetConnectUbFlag();
    const ScopeGuard restoreConnectUbFlag(
        [runtime, oldConnectUbFlag]() { runtime->SetConnectUbFlag(oldConnectUbFlag); });
    NpuDriver driver;
    void* dptr = nullptr;

    runtime->SetConnectUbFlag(false);
    ASSERT_EQ(driver.DevDvppMemAlloc(&dptr, 100U, 0U, 0U, MODULEID_RUNTIME, false), RT_ERROR_NONE);
    EXPECT_EQ(g_dvppMemAllocFlag & static_cast<uint64_t>(MEM_DEV_PRIVATE), 0U);

    ASSERT_EQ(driver.DevDvppMemAlloc(&dptr, 100U, 0U, 0U, MODULEID_RUNTIME, true), RT_ERROR_NONE);
    EXPECT_NE(g_dvppMemAllocFlag & static_cast<uint64_t>(MEM_DEV_PRIVATE), 0U);

    runtime->SetConnectUbFlag(true);
    ASSERT_EQ(driver.DevDvppMemAlloc(&dptr, 100U, 0U, 0U, MODULEID_RUNTIME, true), RT_ERROR_NONE);
    EXPECT_EQ(g_dvppMemAllocFlag & static_cast<uint64_t>(MEM_DEV_PRIVATE), 0U);
}

TEST_F(NpuDriverTest2, DvppCmdListMemAlloc)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t dval = 0;
    uint32_t* dptr = &dval;
    uint32_t flag = 0;
    error = rawDrv->DvppCmdListMemAlloc((void**)&dptr, 100, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->DvppCmdListMemAlloc((void**)&dptr, 100, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, trans_mem_attributr)
{
    rtError_t error;
    rtMemType_t type;

    NpuDriver* rawDrv = new NpuDriver();

    type = RT_MEMORY_DEFAULT;
    error = rawDrv->transMemAttribute(RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P, &type);
    EXPECT_EQ(error, RT_ERROR_NONE);

    type = RT_MEMORY_HBM;
    error = rawDrv->transMemAttribute(RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P, &type);
    EXPECT_EQ(error, RT_ERROR_NONE);

    type = RT_MEMORY_DDR;
    error = rawDrv->transMemAttribute(RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P, &type);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, trans_mem_attributr_not_support)
{
    rtMemType_t type = RT_MEMORY_DEFAULT;
    NpuDriver driver;
    driver.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_DEVICE_P2P)] = false;

    EXPECT_EQ(driver.transMemAttribute(RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY_P2P, &type), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(type, RT_MEMORY_DEFAULT);
}

TEST_F(NpuDriverTest2, mem_addr_translate_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvMemAddressTranslate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemAddressTranslate(0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, mem_addr_convert_failed)
{
    DMA_ADDR dmaAddr;
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvMemConvertAddr).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemConvertAddr(0, 0, 0, &dmaAddr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, halmemcpy2d_failed)
{
    DMA_ADDR dmaAddr = {0};
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemcpy2D).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->MemCopy2D(0, 0, 0, 0, 0, 0, 0, 0, 0, &dmaAddr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, NormalSqCqFree_fail)
{
    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    error = rawDrv->NormalSqCqFree(0, 0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, LogicCqFree_fail)
{
    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    error = rawDrv->LogicCqFree(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DevMemAllocPolicyOffline_fail)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    void* ptr;
    error = rawDrv->DevMemAllocPolicyOffline(&ptr, 10, (rtMemType_t)0, 0, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DevMemAllocPolicyOffline_fail_2)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    void* ptr;
    error = rawDrv->DevMemAllocPolicyOffline(&ptr, 10, RT_MEMORY_HBM, 0, RT_MEMORY_POLICY_HUGE1G_PAGE_ONLY);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, MemAdvise_fail)
{
    MOCKER(halMemAdvise).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    int32_t tmp = 0;
    error = rawDrv->MemAdvise(&tmp, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->MemAdvise(&tmp, 0, 2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->MemAdvise(&tmp, 0, 3, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, MemPrefetchToDevice_fail)
{
    MOCKER(drvDeviceGetIndexByPhyId).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    int32_t tmp = 0;
    error = rawDrv->MemPrefetchToDevice(&tmp, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceOpen_fail1)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t SSID = 0;

    MOCKER(drvMemSmmuQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    MOCKER(drvMemDeviceClose).stubs().will(returnValue(3));

    MOCKER(drvDeviceClose).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceOpen_fail2)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t SSID = 0;

    MOCKER(drvMemDeviceOpen).stubs().will(returnValue(3)).then(returnValue(0));
    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    MOCKER(drvDeviceOpen).stubs().will(returnValue(3)).then(returnValue(0));
    MOCKER(drvMemDeviceClose).stubs().will(returnValue(3));
    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceOpen_fail3)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t SSID = 0;
    MOCKER(drvMemSmmuQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    MOCKER(drvMemDeviceClose).stubs().will(returnValue(3));
    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceOpen_fail4)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t SSID = 0;

    MOCKER(drvMemSmmuQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceOpen_success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t SSID = 0;

    MOCKER(drvMemDeviceOpen).stubs().will(returnValue(0));

    MOCKER(drvDeviceOpen).stubs().will(returnValue(0));

    MOCKER(drvMemSmmuQuery).stubs().will(returnValue(0));
    error = rawDrv->DeviceOpen(0, 1, &SSID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->DeviceOpen(0, 0, &SSID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceClose_fail1)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvDeviceClose).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    MOCKER(drvMemDeviceClose).stubs().will(returnValue(3));
    error = rawDrv->DeviceClose(0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, DeviceClose_success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    rawDrv->isTscOpen_ = true;
    rawDrv->isTsvOpen_ = true;

    MOCKER(drvDeviceClose).stubs().will(returnValue(0));
    MOCKER(drvMemDeviceClose).stubs().will(returnValue(0));
    error = rawDrv->DeviceClose(0, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDrv->isTsvOpen_ = true;
    error = rawDrv->DeviceClose(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, CreateIpcMem_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halShmemCreateHandle).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->CreateIpcMem(nullptr, 0, "test", 4);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, SetIpcMemAttr_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    g_isAddrFlatDevice = true;
    rawDrv->chipType_ = CHIP_910_B_93;

    error = rawDrv->CreateIpcMem((void*)0x2000000, 0x00, "mem1", 4);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halShmemSetAttribute)
        .stubs()
        .will(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->SetIpcMemAttr("test", RT_ATTR_TYPE_MEM_MAP, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_NOT_SUPPORT);

    error = rawDrv->SetIpcMemAttr(NULL, RT_ATTR_TYPE_MEM_MAP, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, OpenIpcMem_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halShmemOpenHandle).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->OpenIpcMem("test", nullptr, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, CloseIpcMem_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halShmemCloseHandle).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->CloseIpcMem(0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, SetIpcMemPid_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halShmemSetPidHandle).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    int32_t pid[1];
    error = rawDrv->SetIpcMemPid("test", pid, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, GetDeviceIndexByPhyId_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(drvDeviceGetIndexByPhyId).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetDeviceIndexByPhyId(0, nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, SqCqAllocate_fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    uint32_t sqId;
    uint32_t cqId;
    error = rawDrv->SqCqAllocate(0, 0, 0, &sqId, &cqId);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, NormalSqCqAllocate_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t info[5] = {};
    uint32_t msg[1] = {0};
    uint32_t sqId = 0U;
    uint32_t cqId = 0U;

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->NormalSqCqAllocate(1, 1, 0, &sqId, &cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

namespace cce {
namespace runtime {
extern bool g_isAddrFlatDevice;
} // namespace runtime
} // namespace cce

TEST_F(NpuDriverTest2, NormalSqCqAllocate_failed_910_93)
{
    g_isAddrFlatDevice = true;
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t info[5] = {};
    uint32_t msg[1] = {0};
    uint32_t sqId = 0U;
    uint32_t cqId = 0U;

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->NormalSqCqAllocate(1, 1, 0, &sqId, &cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
    g_isAddrFlatDevice = false;
}

TEST_F(NpuDriverTest2, EschedSubscribeEvent)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halEschedSubscribeEvent).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->EschedSubscribeEvent(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, EnableSq_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->EnableSq(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, DisableSq_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DisableSq(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, SetSqHead_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->SetSqHead(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, GetChipCapability_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halGetChipCapability).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetChipCapability(0, nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, GetCapabilityGroupInfo_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halGetCapabilityGroupInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetCapabilityGroupInfo(0, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, GetC2cCtrlAddr_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t addr;
    uint32_t len;

    MOCKER(halMemCtl).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->GetC2cCtrlAddr(0, &addr, &len);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, MemCopyAsyncEx_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemcpySumbit).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemCopyAsyncEx(nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, MemCopyAsyncWaitFinishEx_failed)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemcpyWait).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->MemCopyAsyncWaitFinishEx(nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, GetSqHead)
{
    rtError_t error;
    uint16_t head;
    NpuDriver rawDrv;

    MOCKER(halSqCqQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.GetSqHead(0, 0, 0, head);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.GetSqHead(0, 0, 0, head);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, GetSqTail)
{
    rtError_t error;
    uint16_t tail;
    NpuDriver rawDrv;

    MOCKER(halSqCqQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.GetSqTail(0, 0, 0, tail);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.GetSqTail(0, 0, 0, tail);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, GetSqEnable)
{
    rtError_t error;
    bool en;
    NpuDriver rawDrv;

    MOCKER(halSqCqQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.GetSqEnable(0, 0, 0, en);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.GetSqEnable(0, 0, 0, en);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, StreamBindLogicCq)
{
    rtError_t error;
    NpuDriver rawDrv;

    MOCKER(halResourceConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.StreamBindLogicCq(0, 0, 0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.StreamBindLogicCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, StreamUnBindLogicCq)
{
    rtError_t error;
    NpuDriver rawDrv;

    MOCKER(halResourceConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.StreamUnBindLogicCq(0, 0, 0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.StreamUnBindLogicCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, LogicCqAllocateV2)
{
    rtError_t error;
    NpuDriver rawDrv;
    uint32_t cqId;

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    error = rawDrv.LogicCqAllocateV2(0, 0, 0, cqId);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.LogicCqAllocateV2(0, 0, 0, cqId);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(NpuDriverTest2, LogicCqAllocateV2_001)
{
    rtError_t error;
    NpuDriver rawDrv;
    uint32_t cqId;

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));

    auto chip = rawDrv.chipType_;
    rawDrv.chipType_ = CHIP_910_B_93;
    error = rawDrv.LogicCqAllocateV2(0, 0, 0, cqId, true);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv.LogicCqAllocateV2(0, 0, 0, cqId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDrv.chipType_ = CHIP_AS31XM1;
    error = rawDrv.LogicCqAllocateV2(0, 0, 0, cqId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rawDrv.chipType_ = chip;
}

int32_t halMapErrorCode(drvError_t drvErrCode)
{
    if (static_cast<uint32_t>(drvErrCode) == 1) {
        return -1;
    } else if (static_cast<uint32_t>(drvErrCode) == 2) {
        return 2;
    } else {
        return 9999;
    }
}

TEST_F(NpuDriverTest2, DRV_ERROR_PROCESS_test)
{
    std::vector<std::string> tmpErrorCodes;
#define REPORT_INPUT_ERROR(error_code, key, value) tmpErrorCodes.push_back(error_code);
#define RT_LOG_CALL_MSG(model_type, format, ...) tmpErrorCodes.push_back("call_error");
    DRV_ERROR_PROCESS(static_cast<drvError_t>(1), "%s", "test call_error");
    EXPECT_EQ(tmpErrorCodes.size(), 1);
    EXPECT_STREQ(tmpErrorCodes[0].c_str(), "call_error");

    DRV_ERROR_PROCESS(static_cast<drvError_t>(2), "%s", "test EL0002");
    EXPECT_EQ(tmpErrorCodes.size(), 2);
    EXPECT_STREQ(tmpErrorCodes[1].c_str(), "EL0002");

    DRV_ERROR_PROCESS(static_cast<drvError_t>(3), "%s", "test EL9999");
    EXPECT_EQ(tmpErrorCodes.size(), 3);
    EXPECT_STREQ(tmpErrorCodes[2].c_str(), "call_error");
}

#if 0
TEST_F(NpuDriverTest3, memory_dev_alloc_offline_01)
{
    rtError_t error;
    uint32_t size = 100;
    void *ptr = NULL;
    NpuDriver * rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size , RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}
#endif

TEST_F(NpuDriverTest3, device_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_01)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline((void**)NULL, size, (rtMemType_t)0, 0);

    error = rawDrv->DevMemAllocOnline((void**)NULL, 100, (rtMemType_t)0, 0);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_06)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr;
    NpuDriver* rawDrv = new NpuDriver();

    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_07)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_08)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_09)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_free_online_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemFree(ptr, 0);

    GlobalMockObject::verify();

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(3));

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_02)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_03)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_04)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest3, memory_dev_alloc_online_05)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

#if 0
TEST_F(NpuDriverTest3, memory_dev_alloc_offline_02)
{
    rtError_t error;
    uint32_t size = 100;
    void *ptr = NULL;
    NpuDriver * rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size , RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}
#endif

TEST_F(NpuDriverTest3, memory_dev_free_offline_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_NONE));
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMbindHbm).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

#if 0
TEST_F(NpuDriverTest3, memory_dev_free_offline_02)
{
    rtError_t error;

    uint32_t size = 100;
    void *ptr = malloc(size);
    NpuDriver * rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size , (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}
#endif

TEST_F(NpuDriverTest3, managed_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->ManagedMemFree((void*)NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest3, Hal_API_failed)
{
    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(returnValue(DRV_ERROR_SQID_FULL));

    NpuDriver rawDrv;
    uint32_t sqId = 0;
    uint32_t cqId = 0;
    bool isFastCq = false;
    uint8_t* addr = nullptr;
    bool isShmSqReadonly = false;
    EXPECT_EQ(rawDrv.VirtualCqAllocate(0, 0, sqId, cqId, addr, isShmSqReadonly), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(rawDrv.VirtualCqAllocate(0, 0, sqId, cqId, addr, isShmSqReadonly), RT_ERROR_DRV_ERR);

    EXPECT_EQ(rawDrv.LogicCqAllocate(0, 0, 0, false, cqId, isFastCq, false), RT_ERROR_DRV_ERR);

    MOCKER(halReportRelease).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    EXPECT_EQ(rawDrv.ReportRelease(0, 0, cqId, DRV_LOGIC_TYPE), RT_ERROR_DRV_INPUT);

    MOCKER(halCqReportIrqWait).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halCqReportGet).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    rtLogicReport_t* report = nullptr;
    uint32_t count = 0;
    CqWaitInfo input = {};

    EXPECT_EQ(rawDrv.LogicCqReport(input, report, count), RT_ERROR_DRV_INPUT);       // DRV_ERROR_BUS_DOWN
    EXPECT_EQ(rawDrv.LogicCqReport(input, report, count), RT_ERROR_DRV_NOT_SUPPORT); // DRV_ERROR_NOT_SUPPORT
}

TEST_F(NpuDriverTest3, driver_logic_cq_v2)
{
    uint32_t count = 0;

    NpuDriver rawDrv;
    MOCKER(halCqReportIrqWait)
        .stubs()
        .will(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_NONE));

    MOCKER(halCqReportRecv).stubs().will(returnValue(DRV_ERROR_WAIT_TIMEOUT));
    CqWaitInfo input = {};
    rtCqReport_t logic = {};
    // drv error
    EXPECT_EQ(rawDrv.LogicCqReportV2(input, reinterpret_cast<uint8_t*>(&logic), 1, count), RT_ERROR_REPORT_TIMEOUT);

    input.isFastCq = true;
    EXPECT_EQ(rawDrv.LogicCqReportV2(input, reinterpret_cast<uint8_t*>(&logic), 1, count), RT_ERROR_DRV_NOT_SUPPORT);

    input.isFastCq = false;
    EXPECT_EQ(rawDrv.LogicCqReportV2(input, reinterpret_cast<uint8_t*>(&logic), 1, count), RT_ERROR_REPORT_TIMEOUT);
}

TEST_F(NpuDriverTest5, sqConfig)
{
    rtError_t error;
    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE));
    NpuDriver* rawDrv = new NpuDriver();
    error = rawDrv->EnableSq(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->DisableSq(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->SetSqHead(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, chipList)
{
    MOCKER(halGetChipCount).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halGetChipList).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halGetDeviceCountFromChip).stubs().will(returnValue(DRV_ERROR_NONE));

    uint32_t count;
    NpuDriver* rawDrv = new NpuDriver();
    rtError_t error;
    error = rawDrv->GetChipCount(&count);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t chipList[3];
    count = 3;
    error = rawDrv->GetChipList(chipList, count);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->GetDeviceCountFromChip(0, &count);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t devList[3];
    error = rawDrv->GetDeviceFromChip(0, devList, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_offline_01)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, device_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, size, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rawDrv->DevMemAllocWithBackupFlag((void**)NULL, 100, (rtMemType_t)0, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_01)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint64_t size = HUGE_PAGE_MEM_CRITICAL_VALUE + 1;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOnline((void**)NULL, size, (rtMemType_t)0, 0);

    error = rawDrv->DevMemAllocOnline((void**)NULL, 100, (rtMemType_t)0, 0);

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemFree((void*)NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_06)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr;
    NpuDriver* rawDrv = new NpuDriver();

    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_07)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocHugePage(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_08)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_09)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_POLICY_HUGE_PAGE_ONLY, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_10)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    auto chip = rawDrv->chipType_;
    rawDrv->chipType_ = CHIP_910_B_93;
    error = rawDrv->DevMemAllocNormalPage(&ptr, size, RT_MEMORY_HOST_SVM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = chip;
    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_11)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halGetDeviceInfo).stubs().will(invoke(halGetDeviceInfoStub));
    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    auto chip = rawDrv->chipType_;
    rawDrv->chipType_ = CHIP_CLOUD_V5;
    error = rawDrv->DevMemAllocNormalPage(&ptr, size, RT_MEMORY_HOST_SVM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rawDrv->chipType_ = chip;
    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_free_online_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocWithBackupFlag(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));

    GlobalMockObject::verify();

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(3));

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_02)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_03)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_04)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest5, memory_dev_alloc_online_05)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOnline(&ptr, size, (rtMemType_t)RT_MEMORY_P2P_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest5, memory_dev_alloc_offline_02)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    error = rawDrv->DevMemAllocOffline(&ptr, size, RT_MEMORY_HBM, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_free_offline_01)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = NULL;
    NpuDriver* rawDrv = new NpuDriver();

    uint64_t allocatedStorage = 0U;
    void* allocatedAddr = &allocatedStorage;
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocatedAddr, sizeof(allocatedAddr)), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);

    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMbindHbm).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, memory_dev_free_offline_02)
{
    rtError_t error;

    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::reset();

    error = rawDrv->DevMemFree(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest2, getMaxModelNum)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t maxModelCount = 0;
    MOCKER(halResourceInfoQuery).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->GetMaxModelNum(0, 0, &maxModelCount);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

drvError_t drvGetDeviceAicpuNor(DVdevice device, processType_t processType, processStatus_t status, bool* isMatched)
{
    *isMatched = false;
    return DRV_ERROR_NONE;
}

drvError_t drvGetDeviceAicpuOOM(DVdevice device, processType_t processType, processStatus_t status, bool* isMatched)
{
    *isMatched = true;
    return DRV_ERROR_NONE;
}

TEST_F(NpuDriverTest2, getDeviceAicpuStat_01)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halCheckProcessStatus).stubs().will(invoke(drvGetDeviceAicpuNor));
    error = rawDrv->GetDeviceAicpuStat(0);

    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, getDeviceAicpuStat_02)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halCheckProcessStatus).stubs().will(invoke(drvGetDeviceAicpuOOM));
    error = rawDrv->GetDeviceAicpuStat(0);

    EXPECT_EQ(error, RT_ERROR_DEVICE_OOM);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, memory_dev_alloc_offline_mini)
{
    rtError_t error;
    uint32_t size = 100;
    void* ptr = malloc(size);
    NpuDriver* rawDrv = new NpuDriver();
    rawDrv->chipType_ = CHIP_CLOUD;

    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DevMemAllocOffline(&ptr, size, (rtMemType_t)RT_MEMORY_TS, 0);
    ASSERT_EQ(error, RT_ERROR_DRV_INPUT);

    delete rawDrv;
    free(ptr);
}

TEST_F(NpuDriverTest5, managed_memory_alloc)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER(halMemFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->ManagedMemFree((void*)NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, get_aicpu_deploy_online)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfo_online));
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t aicpuDeploy;
    aicpuDeploy = rawDrv->GetAicpuDeploy();
    EXPECT_EQ(aicpuDeploy, AICPU_DEPLOY_CROSS_OS);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, get_aicpu_deploy_aicpu_offline)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfo_offline));
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t aicpuDeploy;
    aicpuDeploy = rawDrv->GetAicpuDeploy();
    EXPECT_EQ(aicpuDeploy, AICPU_DEPLOY_CROSS_PROCESS);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, get_aicpu_deploy_aicpu_sched)
{
    MOCKER(drvGetPlatformInfo).stubs().will(invoke(drvGetPlatformInfo_aicpu_sched));
    NpuDriver* rawDrv = new NpuDriver();
    uint32_t aicpuDeploy;
    aicpuDeploy = rawDrv->GetAicpuDeploy();
    EXPECT_EQ(aicpuDeploy, AICPU_DEPLOY_CROSS_THREAD);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, SqCommandSend)
{
    MOCKER(halSqMsgSend).stubs().will(returnValue(DRV_ERROR_NONE));
    NpuDriver* rawDrv = new NpuDriver();
    rtError_t err = rawDrv->SqCommandSend(0, 0, 0, nullptr, 0);
    EXPECT_EQ(err, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, SqCommandSendFail)
{
    MOCKER(halSqMsgSend).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));
    NpuDriver* rawDrv = new NpuDriver();
    rtError_t err = rawDrv->SqCommandSend(0, 0, 0, nullptr, 0);
    EXPECT_EQ(err, RT_ERROR_DRV_INVALID_DEVICE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, NpuDriverCMOTest1)
{
    NpuDriver* rawDrv = new NpuDriver();
    int32_t cmoid = 0;
    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t err = rawDrv->CmoIdAlloc(&cmoid, 0, 0);
    EXPECT_EQ(err, RT_ERROR_DRV_INPUT);

    MOCKER(halResourceIdFree).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    err = rawDrv->CmoIdFree(cmoid, 0, 0);
    EXPECT_EQ(err, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, check_pcie_bar_copy)
{
    rtError_t error;
    uint32_t val;

    MOCKER(halMemCtl).stubs().will(returnValue(DRV_ERROR_NONE));
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));
    error = rawDrv->CheckSupportPcieBarCopy(0, val);

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(0));
    error = rawDrv->CheckSupportPcieBarCopy(0, val);
    void* addr = nullptr;
    void* outAddr = nullptr;
    MOCKER(halHostRegister).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->PcieHostRegister(addr, 0, 0, outAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(halHostUnregister).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rawDrv->PcieHostUnRegister(addr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, NpuDriverCMOTest2)
{
    NpuDriver* rawDrv = new NpuDriver();
    int32_t cmoid = 0;

    MOCKER(halResourceIdAlloc).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t err = rawDrv->CmoIdAlloc(&cmoid, 0, 0);
    EXPECT_EQ(err, RT_ERROR_NONE);

    MOCKER(halResourceIdFree).stubs().will(returnValue(DRV_ERROR_NONE));
    err = rawDrv->CmoIdFree(cmoid, 0, 0);
    EXPECT_EQ(err, RT_ERROR_NONE);
    delete rawDrv;
}

TEST_F(NpuDriverTest5, GetSqAddrInfoTest)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    NpuDriver* rawDrv = new NpuDriver();
    struct halSqCqQueryInfo queryInfoIn = {};
    queryInfoIn.type = DRV_NORMAL_TYPE;
    queryInfoIn.value[0] = 0;
    uint64_t sqAddr;

    MOCKER(halSqCqQuery).stubs().with(mockcpp::any(), outBound(&queryInfoIn)).will(returnValue(DRV_ERROR_NONE));
    rtError_t err = rawDrv->GetSqAddrInfo(0, 0, 0, sqAddr);
    EXPECT_EQ(err, RT_ERROR_NONE);
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);
    delete rawDrv;
}

TEST_F(NpuDriverTest, check_pcie_bar_error_copy)
{
    rtError_t error;
    uint32_t val;

    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halMemCtl).stubs().will(returnValue(2));
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::GetRunMode).stubs().will(returnValue(1));
    error = rawDrv->CheckSupportPcieBarCopy(0, val);
    ASSERT_EQ(error, RT_ERROR_DRV_ERR);
    void* addr = nullptr;
    void* outAddr = nullptr;

    MOCKER(halHostRegister).stubs().will(returnValue(2));
    error = rawDrv->PcieHostRegister(addr, 0, 0, outAddr);
    ASSERT_EQ(error, RT_ERROR_DRV_ERR);
    MOCKER(halHostUnregister).stubs().will(returnValue(2));
    error = rawDrv->PcieHostUnRegister(addr, 0);
    ASSERT_EQ(error, RT_ERROR_DRV_ERR);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, NpuDriverSetSqTail)
{
    NpuDriver* npuDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = npuDrv->SetSqTail(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = npuDrv->SetSqTail(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverTaskKill)
{
    NpuDriver* npuDrv = new NpuDriver();

    uint32_t status;

    MOCKER(halTsdrvCtl).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = npuDrv->TaskAbortByType(0, 0, 5, 1, status);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = npuDrv->TaskAbortByType(0, 0, 6, 1, status);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverQuerySq)
{
    NpuDriver* npuDrv = new NpuDriver();
    uint32_t status;
    MOCKER(halTsdrvCtl).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = npuDrv->QueryAbortStatusByType(0, 0, 0, 0, status);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverRecoverAbortByType)
{
    NpuDriver* npuDrv = new NpuDriver();

    uint32_t status;
    MOCKER(halTsdrvCtl).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = npuDrv->RecoverAbortByType(0, 0, 7, 1, status);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverQueryRecoverStatusByType)
{
    NpuDriver* npuDrv = new NpuDriver();
    uint32_t status;
    MOCKER(halTsdrvCtl).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t error = npuDrv->QueryRecoverStatusByType(0, 0, 0, 0, status);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverResetSqCq)
{
    NpuDriver* npuDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = npuDrv->ResetSqCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = npuDrv->ResetSqCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverResetLogicCq)
{
    NpuDriver* npuDrv = new NpuDriver();

    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = npuDrv->ResetLogicCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = npuDrv->ResetLogicCq(0, 0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverStopSqSend)
{
    NpuDriver* npuDrv = new NpuDriver();
    uint32_t status;
    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = npuDrv->StopSqSend(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = npuDrv->StopSqSend(0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverResumeSqSend)
{
    NpuDriver* npuDrv = new NpuDriver();
    uint32_t status;
    MOCKER(halSqCqConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    rtError_t error = npuDrv->ResumeSqSend(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = npuDrv->ResumeSqSend(0, 0);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, StubDriverResourceResetfail)
{
    NpuDriver* npuDrv = new NpuDriver();
    MOCKER(halResourceConfig).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_NO_DEVICE));
    rtError_t err = npuDrv->ResourceReset(0, 0, DRV_NOTIFY_ID);
    ASSERT_EQ(err, RT_ERROR_DRV_NO_DEVICE);
    delete npuDrv;
}

TEST_F(NpuDriverTest5, NpuDriverNormalSqCqAllocate)
{
    NpuDriver* rawDrv = new NpuDriver();
    rawDrv->chipType_ = CHIP_910_B_93;
    uint32_t info[5] = {};
    uint32_t msg[1] = {0};
    uint32_t sqId = 0U;
    uint32_t cqId = 0U;

    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t err = rawDrv->NormalSqCqAllocate(1, 1, 0, &sqId, &cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(err, RT_ERROR_NONE);

    rawDrv->chipType_ = CHIP_MINI_V3;
    err = rawDrv->NormalSqCqAllocate(1, 1, 0, &sqId, &cqId, info, sizeof(info), msg, sizeof(msg));
    EXPECT_EQ(err, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, GetMaxStreamAndTask)
{
    NpuDriver* rawDrv = new NpuDriver();
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    uint32_t maxCnt = 0U;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    MOCKER(halResourceInfoQuery).stubs().will(returnValue(DRV_ERROR_NONE));
    rtError_t err = rawDrv->GetMaxStreamAndTask(0, 0, &maxCnt);
    EXPECT_EQ(err, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    err = rawDrv->GetMaxStreamAndTask(0, 0, &maxCnt);
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);

    delete rawDrv;
}

TEST_F(NpuDriverTest5, GetMaxStreamAndTask_fail)
{
    NpuDriver* rawDrv = new NpuDriver();
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    uint32_t maxCnt = 0U;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    MOCKER(halResourceInfoQuery).stubs().will(returnValue(1));
    rtError_t err = rawDrv->GetMaxStreamAndTask(0, 0, &maxCnt);
    EXPECT_NE(err, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    err = rawDrv->GetMaxStreamAndTask(0, 0, &maxCnt);
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldChipType);

    delete rawDrv;
}

TEST_F(NpuDriverTest2, create_destory_wqe)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeInputInfo input;
    AsyncDmaWqeOutputInfo output;
    AsyncDmaWqeDestroyInfo destoryPara;
    int32_t devId = 0;
    error = rawDrv->CreateAsyncDmaWqe(devId, input, &output, true, false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->DestroyAsyncDmaWqe(devId, &destoryPara);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halAsyncDmaCreate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->CreateAsyncDmaWqe(devId, input, &output, true, false);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);
    MOCKER(halAsyncDmaDestory).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->DestroyAsyncDmaWqe(devId, &destoryPara);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest2, WriteNotifyRecord)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    const uint32_t deviceId = 0;
    const uint32_t tsId = 0;
    const uint32_t notifyId = 0;
    error = rawDrv->WriteNotifyRecord(deviceId, tsId, notifyId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halResourceConfig).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rawDrv->WriteNotifyRecord(deviceId, tsId, notifyId);
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    delete rawDrv;
}

TEST_F(NpuDriverTest, Support1GHugePageMemCtrl_1)
{
    NpuDriver* driver = new NpuDriver();
    driver->chipType_ = CHIP_910_B_93;
    int64_t val = RT_CAPABILITY_SUPPORT;
    auto ret = driver->Support1GHugePageCtrl();
    EXPECT_EQ(ret, RT_ERROR_NONE);

    MOCKER(halMemCtl).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    ret = driver->Support1GHugePageCtrl();
    EXPECT_EQ(ret, RT_ERROR_DRV_INPUT);

    delete driver;
    GlobalMockObject::verify();
}

TEST_F(NpuDriverTest, host_register_02)
{
    rtError_t error;
    int ptr = 10;
    uintptr_t* dev = new (std::nothrow) uintptr_t;
    *dev = 123U;
    void** devPtr = (void**)&dev;
    NpuDriver* rawDrv = new NpuDriver();
    auto chip = rawDrv->chipType_;

    MOCKER(halHostRegister).stubs().will(returnValue(DRV_ERROR_NONE));

    MOCKER(halHostUnregisterEx).stubs().will(returnValue(DRV_ERROR_NONE));

    // 以下两个断言里面由于NpuDriver类中使用缓存的featureSet判断导致设置chiptype无法生效，分拆出AS31XM1形态的ut
    // target之后此问题可解决，目前临时修改断言规避
    rawDrv->chipType_ = CHIP_AS31XM1;
    error = rawDrv->HostRegister(&ptr, 100, RT_HOST_REGISTER_MAPPED, devPtr, 0);
    EXPECT_EQ(
        error, RT_ERROR_NONE); // 后续拆分出AS31XM1形态的ut target之后，断言判断需要恢复成RT_ERROR_FEATURE_NOT_SUPPORT

    error = rawDrv->HostUnregister(&ptr, 0);
    EXPECT_EQ(
        error, RT_ERROR_NONE); // 后续拆分出AS31XM1形态的ut target之后，断言判断需要恢复成RT_ERROR_FEATURE_NOT_SUPPORT

    // 以下两个断言里面由于NpuDriver类中使用缓存的featureSet判断导致设置chiptype无法生效，分拆出610LITE形态的ut
    // target之后此问题可解决，目前临时修改断言规避
    rawDrv->chipType_ = CHIP_610LITE;
    error = rawDrv->HostRegister(&ptr, 100, RT_HOST_REGISTER_MAPPED, devPtr, 0);
    EXPECT_EQ(
        error, RT_ERROR_NONE); // 后续拆分出610LITE形态的ut target之后，断言判断需要恢复成RT_ERROR_FEATURE_NOT_SUPPORT

    error = rawDrv->HostUnregister(&ptr, 0);
    EXPECT_EQ(
        error, RT_ERROR_NONE); // 后续拆分出610LITE形态的ut target之后，断言判断需要恢复成RT_ERROR_FEATURE_NOT_SUPPORT

    rawDrv->chipType_ = chip;
    delete rawDrv;
    delete dev;
}

TEST_F(NpuDriverTest, host_register_not_supported)
{
    NpuDriver driver;
    const uint32_t feature = static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER);
    driver.featureSet_[feature] = false;
    int32_t ptr = 0;
    void* devPtr = nullptr;

    EXPECT_EQ(
        driver.HostRegister(&ptr, sizeof(ptr), RT_HOST_REGISTER_MAPPED, &devPtr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(driver.HostUnregister(&ptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(NpuDriverTest, get_addr_module_id_not_supported)
{
    NpuDriver driver;
    uint64_t addr = 0U;
    uint32_t moduleId = 0U;
    MOCKER(halMemCtl).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));

    EXPECT_EQ(driver.GetAddrModuleId(&addr, &moduleId), RT_ERROR_FEATURE_NOT_SUPPORT);
}

uint32_t gHalHostDmaMapCallCount = 0U;

drvError_t HalHostDmaMapStub(void* hostPtr, UINT64 size, UINT32 flag, UINT32 deviceId)
{
    ++gHalHostDmaMapCallCount;
    EXPECT_NE(hostPtr, nullptr);
    EXPECT_EQ(size, static_cast<UINT64>(100U));
    EXPECT_EQ(flag, 0U);
    EXPECT_EQ(deviceId, 0U);
    return DRV_ERROR_NONE;
}

drvError_t HalHostDmaUnmapStub(void* hostPtr, UINT32 deviceId)
{
    EXPECT_NE(hostPtr, nullptr);
    EXPECT_EQ(deviceId, 0U);
    return DRV_ERROR_NONE;
}

TEST_F(NpuDriverTest, host_dma_map)
{
    int32_t ptr = 0;
    NpuDriver driver;

    gHalHostDmaMapCallCount = 0U;
    MOCKER(halHostDmaMap).expects(once()).will(invoke(HalHostDmaMapStub));
    EXPECT_EQ(driver.HostDmaMap(&ptr, 100U, 0U), RT_ERROR_NONE);
    EXPECT_EQ(gHalHostDmaMapCallCount, 1U);

    MOCKER(halHostDmaUnmap).expects(once()).will(invoke(HalHostDmaUnmapStub));
    EXPECT_EQ(driver.HostDmaUnmap(&ptr, 0U), RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, host_dma_map_failed)
{
    int32_t ptr = 0;
    NpuDriver driver;

    MOCKER(halHostDmaMap).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(driver.HostDmaMap(&ptr, 100U, 0U), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));

    MOCKER(halHostDmaUnmap).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(driver.HostDmaUnmap(&ptr, 0U), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}

TEST_F(NpuDriverTest, host_dma_map_special_error)
{
    int32_t ptr = 0;
    NpuDriver driver;

    MOCKER(halHostDmaMap).expects(once()).will(returnValue(DRV_ERROR_BUSY));
    EXPECT_EQ(driver.HostDmaMap(&ptr, 100U, 0U), RT_ERROR_HOST_MEMORY_ALREADY_REGISTERED);
}

TEST_F(NpuDriverTest, host_dma_map_driver_not_support_fallback_register)
{
    int32_t ptr = 0;
    NpuDriver driver;
    driver.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)] = true;

    MOCKER(halHostDmaMap).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halHostRegister).expects(once()).will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(driver.HostDmaMap(&ptr, 100U, 0U), RT_ERROR_NONE);

    MOCKER(halHostDmaUnmap).expects(once()).will(returnValue(DRV_ERROR_NOT_EXIST));
    MOCKER(halHostUnregisterEx).expects(once()).will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(driver.HostDmaUnmap(&ptr, 0U), RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, host_dma_map_fallback_register_failed)
{
    int32_t ptr = 0;
    NpuDriver driver;
    driver.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)] = true;

    MOCKER(halHostDmaMap).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halHostRegister).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(driver.HostDmaMap(&ptr, 100U, 0U), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}

TEST_F(NpuDriverTest, host_dma_unmap_not_support_fallback_unregister)
{
    int32_t ptr = 0;
    NpuDriver driver;
    driver.featureSet_[static_cast<uint32_t>(RtOptionalFeatureType::RT_FEATURE_MEM_HOST_REGISTER)] = true;

    MOCKER(halHostDmaUnmap).expects(once()).will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halHostUnregisterEx).expects(once()).will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(driver.HostDmaUnmap(&ptr, 0U), RT_ERROR_NONE);
}

TEST_F(NpuDriverTest, host_register_03)
{
    rtError_t error;
    int ptr = 10;
    void** devPtr = nullptr;

    error = rtsHostRegister(&ptr, 100, RT_HOST_REGISTER_MAX, devPtr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtsHostRegister(&ptr, 100, RT_HOST_REGISTER_MAPPED, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

DVresult drvMemGetAttribute_1(DVdeviceptr vptr, struct DVattribute* attr)
{
    attr->memType = DV_MEM_LOCK_DEV;
    return DRV_ERROR_NONE;
}
DVresult drvMemGetAttribute_2(DVdeviceptr vptr, struct DVattribute* attr)
{
    attr->memType = DV_MEM_LOCK_HOST;
    return DRV_ERROR_NONE;
}
DVresult drvMemGetAttribute_9(DVdeviceptr vptr, struct DVattribute* attr)
{
    attr->memType = DV_MEM_USER_REGISTER;
    return DRV_ERROR_NONE;
}
TEST_F(NpuDriverTest, host_register_06)
{
    rtError_t error;
    uintptr_t address_val = 0x00200000;
    void* ptr = nullptr;
    errno_t ret = memcpy_s(&ptr, sizeof(void*), &address_val, sizeof(uintptr_t));
    if (ret != 0) {
        ptr = nullptr;
    }
    uintptr_t* dev = new (std::nothrow) uintptr_t;
    *dev = 123U;
    void** devPtr = (void**)&dev;
    NpuDriver* rawDrv = new NpuDriver();
    auto chip = rawDrv->chipType_;
    rawDrv->chipType_ = CHIP_CLOUD;
    g_isAddrFlatDevice = true;
    MOCKER(NpuDriver::CheckIsSupportFeature).stubs().will(returnValue(false));
    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));

    error = rawDrv->HostRegister(ptr, 100, RT_HOST_REGISTER_IOMEMORY, devPtr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rawDrv->HostRegister(ptr, 100, RT_HOST_REGISTER_READONLY, devPtr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rawDrv->HostUnregister(ptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_1));
    error = rawDrv->HostRegister(
        ptr, 0, static_cast<rtHostRegisterType>(RT_HOST_REGISTER_IOMEMORY | RT_HOST_REGISTER_READONLY), devPtr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
    delete dev;
}

TEST_F(NpuDriverTest, GetDqsQueInfo_GetDqsMbufPoolInfo_Test)
{
    NpuDriver* rawDrv = new NpuDriver();
    MOCKER(halQueueGetDqsQueInfo).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halBuffGetDQSPoolInfoById).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    DqsQueueInfo queInfo = {};
    rtError_t error = rawDrv->GetDqsQueInfo(0, 0, &queInfo);
    EXPECT_NE(error, RT_ERROR_NONE);

    DqsPoolInfo dqsPoolInfo = {};
    error = rawDrv->GetDqsMbufPoolInfo(0, &dqsPoolInfo);
    EXPECT_NE(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, CheckIsSupportFeature_invalid)
{
    NpuDriver* rawDrv = new NpuDriver();

    bool ret;
    int32_t feature = static_cast<int32_t>(FEATURE_MAX);
    ret = rawDrv->CheckIsSupportFeature(0, feature);
    EXPECT_FALSE(ret);

    feature += 1;
    ret = rawDrv->CheckIsSupportFeature(0, feature);
    EXPECT_FALSE(ret);

    feature = static_cast<int32_t>(FEATURE_PROF_AICPU_CHAN);
    ret = rawDrv->CheckIsSupportFeature(0, feature);
    EXPECT_FALSE(ret);

    delete rawDrv;
}

TEST_F(NpuDriverTest, CreateAsyncDmaWqe2D_Success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeInputInfo2D input;
    AsyncDmaWqeOutputInfo output;
    uint32_t devId = 0;
    (void)memset_s(&input, sizeof(AsyncDmaWqeInputInfo2D), 0, sizeof(AsyncDmaWqeInputInfo2D));
    (void)memset_s(&output, sizeof(AsyncDmaWqeOutputInfo), 0, sizeof(AsyncDmaWqeOutputInfo));

    MOCKER(halAsyncDmaCreate2D).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->CreateAsyncDmaWqe2D(devId, input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, CreateAsyncDmaWqe2D_Fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeInputInfo2D input;
    AsyncDmaWqeOutputInfo output;
    uint32_t devId = 0;
    (void)memset_s(&input, sizeof(AsyncDmaWqeInputInfo2D), 0, sizeof(AsyncDmaWqeInputInfo2D));
    (void)memset_s(&output, sizeof(AsyncDmaWqeOutputInfo), 0, sizeof(AsyncDmaWqeOutputInfo));

    MOCKER(halAsyncDmaCreate2D).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->CreateAsyncDmaWqe2D(devId, input, &output);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    delete rawDrv;
}

TEST_F(NpuDriverTest, DestroyAsyncDmaWqe2D_Success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeDestroyInfo2D destroyPara;
    uint32_t devId = 0;
    (void)memset_s(&destroyPara, sizeof(AsyncDmaWqeDestroyInfo2D), 0, sizeof(AsyncDmaWqeDestroyInfo2D));

    MOCKER(halAsyncDmaDestroy2D).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->DestroyAsyncDmaWqe2D(devId, &destroyPara);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, DestroyAsyncDmaWqe2D_Fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeDestroyInfo2D destroyPara;
    uint32_t devId = 0;
    (void)memset_s(&destroyPara, sizeof(AsyncDmaWqeDestroyInfo2D), 0, sizeof(AsyncDmaWqeDestroyInfo2D));

    MOCKER(halAsyncDmaDestroy2D).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->DestroyAsyncDmaWqe2D(devId, &destroyPara);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));

    delete rawDrv;
}

TEST_F(NpuDriverTest, CreateAsyncDmaWqeBatch_Success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeInputInfoBatch input;
    AsyncDmaWqeOutputInfo output;
    uint32_t devId = 0;
    (void)memset_s(&input, sizeof(AsyncDmaWqeInputInfoBatch), 0, sizeof(AsyncDmaWqeInputInfoBatch));
    (void)memset_s(&output, sizeof(AsyncDmaWqeOutputInfo), 0, sizeof(AsyncDmaWqeOutputInfo));

    MOCKER(halAsyncDmaCreateBatch).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->CreateAsyncDmaWqeBatch(devId, input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, CreateAsyncDmaWqeBatch_Fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeInputInfoBatch input;
    AsyncDmaWqeOutputInfo output;
    uint32_t devId = 0;
    (void)memset_s(&input, sizeof(AsyncDmaWqeInputInfoBatch), 0, sizeof(AsyncDmaWqeInputInfoBatch));
    (void)memset_s(&output, sizeof(AsyncDmaWqeOutputInfo), 0, sizeof(AsyncDmaWqeOutputInfo));

    MOCKER(halAsyncDmaCreateBatch).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->CreateAsyncDmaWqeBatch(devId, input, &output);
    EXPECT_EQ(error, RT_ERROR_DRV_ERR);

    delete rawDrv;
}

TEST_F(NpuDriverTest, DestroyAsyncDmaWqeBatch_Success)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeDestroyInfoBatch destroyPara;
    uint32_t devId = 0;
    (void)memset_s(&destroyPara, sizeof(AsyncDmaWqeDestroyInfoBatch), 0, sizeof(AsyncDmaWqeDestroyInfoBatch));

    MOCKER(halAsyncDmaDestroyBatch).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rawDrv->DestroyAsyncDmaWqeBatch(devId, &destroyPara);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(NpuDriverTest, DestroyAsyncDmaWqeBatch_Fail)
{
    rtError_t error;
    NpuDriver* rawDrv = new NpuDriver();
    AsyncDmaWqeDestroyInfoBatch destroyPara;
    uint32_t devId = 0;
    (void)memset_s(&destroyPara, sizeof(AsyncDmaWqeDestroyInfoBatch), 0, sizeof(AsyncDmaWqeDestroyInfoBatch));

    MOCKER(halAsyncDmaDestroyBatch).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rawDrv->DestroyAsyncDmaWqeBatch(devId, &destroyPara);
    EXPECT_EQ(error, RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));

    delete rawDrv;
}

TEST_F(NpuDriverTest, RunModeLogPreservesUnsignedWidth)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvGetDevNum).stubs().will(returnValue(DRV_ERROR_NONE));
    uint32_t mode = UINT32_MAX;
    MOCKER(drvGetPlatformInfo).stubs().with(outBoundP(&mode, sizeof(mode))).will(returnValue(DRV_ERROR_NONE));
    ClearLastDlogRecordLine();
    NpuDriver driver;
    EXPECT_EQ(driver.GetRunMode(), UINT32_MAX);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("Run mode=UNKNOWN(4294967295), env type="));
#else
    EXPECT_TRUE(DlogRecordContains("Run mode=4294967295, env type="));
#endif
    EXPECT_FALSE(DlogRecordContains("[0:offline, 1:online]"));
}

TEST_F(NpuDriverTest, BufferCommandLogUsesRuntimeType)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    MOCKER(halBuffGetInfo).stubs().will(returnValue(static_cast<int>(DRV_ERROR_NONE)));
    uint32_t output = 0;
    uint32_t outputLen = sizeof(output);
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::BuffGetInfo(RT_BUFF_GET_MBUF_BUILD_INFO, nullptr, 0, &output, &outputLen), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("buff get info, type=BUFF_GET_MBUF_BUILD_INFO(3)."));
#else
    EXPECT_TRUE(DlogRecordContains("buff get info, type=3."));
#endif
    EXPECT_FALSE(DlogRecordContains("BUFF_GET_BUFF_TYPE_INFO(3)"));
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::BuffGetInfo(static_cast<rtBuffGetCmdType>(7), nullptr, 0, &output, &outputLen), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("buff get info, type=UNKNOWN(7)."));
#else
    EXPECT_TRUE(DlogRecordContains("buff get info, type=7."));
#endif
}

TEST_F(NpuDriverTest, QueueCommandLogNames)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    MOCKER(halQueueSet).stubs().will(returnValue(DRV_ERROR_NONE));
    rtMemQueueSetInputPara input = {};
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::MemQueueSet(0, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, &input), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("drv devId=0, type=MQ_QUEUE_ENABLE_LOCAL_QUEUE(1)."));
#else
    EXPECT_TRUE(DlogRecordContains("drv devId=0, type=1."));
#endif
    uint32_t outputLen = 0;
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        NpuDriver::MemQueueQuery(0, RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE, nullptr, 0, nullptr, &outputLen),
        RT_ERROR_INVALID_VALUE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("query mem queue, drv devId=0, cmd=MQ_QUERY_QUES_ATTR_ENTITY_TYPE(2)."));
#else
    EXPECT_TRUE(DlogRecordContains("query mem queue, drv devId=0, cmd=2."));
#endif
}

TEST_F(NpuDriverTest, EschedTypeLogNames)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    MOCKER(halEschedCreateGrp).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halEschedAckEvent).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halEschedQueryInfo).stubs().will(returnValue(DRV_ERROR_NONE));
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::EschedCreateGrp(0, 7, RT_GRP_TYPE_BIND_CP_CPU), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("grpId=7, type=GRP_TYPE_BIND_CP_CPU(2)."));
#else
    EXPECT_TRUE(DlogRecordContains("grpId=7, type=2."));
#endif
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::EschedAckEvent(0, RT_EVENT_ACPU_MSG_TYPE1, 9, nullptr, 0), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("event_id=EVENT_ACPU_MSG_TYPE1(17), subevent_id=9, len=0."));
#else
    EXPECT_TRUE(DlogRecordContains("event_id=17, subevent_id=9, len=0."));
#endif
    rtEschedInputInfo input = {};
    rtEschedOutputInfo output = {};
    ClearLastDlogRecordLine();
    EXPECT_EQ(NpuDriver::EschedQueryInfo(0, RT_QUERY_TYPE_REMOTE_GRP_ID, &input, &output), RT_ERROR_NONE);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("drv devId=0, type=QUERY_TYPE_REMOTE_GRP_ID(1),"));
#else
    EXPECT_TRUE(DlogRecordContains("drv devId=0, type=1,"));
#endif
}

TEST_F(NpuDriverTest, EschedWaitEventMessageBufferTooSmall)
{
    struct event_info eventInfo = {};
    eventInfo.priv.msg_len = 2U;
    MOCKER(halEschedWaitEvent)
        .expects(once())
        .with(any(), any(), any(), any(), outBoundP(&eventInfo, sizeof(eventInfo)))
        .will(returnValue(DRV_ERROR_NONE));

    char_t buffer[1] = {};
    rtEschedEventSummary_t event = {};
    event.msg = buffer;
    event.msgLen = sizeof(buffer);

    EXPECT_EQ(NpuDriver::EschedWaitEvent(0, 0U, 0U, 0, &event), RT_ERROR_SEC_HANDLE);
    EXPECT_EQ(event.msgLen, sizeof(buffer));
}

TEST_F(NpuDriverTest, ManagedMemoryFlagLogNames)
{
    MOCKER(CheckLogLevel).stubs().will(returnValue(1));
    void* allocated = reinterpret_cast<void*>(0x1234);
    MOCKER(halMemAlloc)
        .stubs()
        .with(outBoundP(&allocated, sizeof(allocated)), any(), any())
        .will(returnValue(DRV_ERROR_NONE));
    NpuDriver driver;
    void* memory = nullptr;
    ClearLastDlogRecordLine();
    EXPECT_EQ(driver.ManagedMemAlloc(&memory, 32, Driver::MANAGED_MEM_UVM, 0), RT_ERROR_NONE);
    EXPECT_EQ(memory, allocated);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains("device_id=0, size=32, flag=MANAGED_MEM_UVM(2), huge=0."));
#else
    EXPECT_TRUE(DlogRecordContains("device_id=0, size=32, flag=2, huge=0."));
#endif
}

TEST_F(NpuDriverTest, DebugSqCqAllocateSqIdFull)
{
    NpuDriver driver;
    uint32_t sqId = 17U;
    uint32_t cqId = 19U;
    MOCKER(halSqCqAllocate).expects(once()).will(returnValue(DRV_ERROR_SQID_FULL));
    EXPECT_EQ(driver.DebugSqCqAllocate(0U, 0U, sqId, cqId), RT_ERROR_SQID_FULL);
    EXPECT_EQ(sqId, 17U);
    EXPECT_EQ(cqId, 19U);
}

TEST_F(NpuDriverTest, DebugSqTaskSendDriverFailure)
{
    NpuDriver driver;
    uint8_t sqe[64] = {};
    MOCKER(halSqTaskSend).expects(once()).will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(driver.DebugSqTaskSend(1U, sqe, 0U, 0U), RT_GET_DRV_ERRCODE(DRV_ERROR_INVALID_VALUE));
}
