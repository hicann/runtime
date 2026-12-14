/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "driver/ascend_hal.h"
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "securec.h"
#define private public
#define protected public
#include "runtime.hpp"
#include "raw_device.hpp"
#include "module.hpp"
#include "event.hpp"
#include "task.hpp"
#include "task_info.hpp"
#include "device/device_error_proc.hpp"
#include "program.hpp"
#include "uma_arg_loader.hpp"
#include "npu_driver.hpp"
#include "ctrl_res_pool.hpp"
#include "stream_sqcq_manage.hpp"
#include "api_impl.hpp"
#include "aicpu_err_msg.hpp"
#include "cmodel_driver.h"
#include "thread_local_container.hpp"
#include "../../common/rt_utest_context_reset_helper.hpp"
#include "../../common/scoped_log_level.hpp"
#undef private
#undef protected
#include "rdma_task.h"
#include "utils/osal.hpp"

using namespace testing;
using namespace cce::runtime;

class ChipDeviceTest : public testing::Test {
protected:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    virtual void SetUp()
    {
        rtSetDevice(0);
        std::cout << "a test SetUP" << std::endl;
        GlobalMockObject::verify();
    }

    virtual void TearDown()
    {
        ut::ResetPrimaryDeviceIfActiveWithDeviceDown();
        std::cout << "a test TearDown" << std::endl;
    }

public:
    static uint32_t g_case_num;
    static uint32_t g_streamId;
    static uint16_t g_sId;
    static uint16_t g_tId;
    static uint32_t g_printType;
    static rtError_t MemCopySyncForRingBuffer(
        Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
    {
        if (g_case_num == 0) {
            return RT_ERROR_DRV_INPUT;
        }
        if (g_case_num == 100) {
            DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
            tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
            tmpCtrlInfo->tail = 0;
            tmpCtrlInfo->head = 0;
            return RT_ERROR_NONE;
        }
        if (size == sizeof(DevRingBufferCtlInfo)) {
            DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
            tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
            tmpCtrlInfo->tail = 1;
            tmpCtrlInfo->head = 0;
            return RT_ERROR_NONE;
        }
        if (size == (sizeof(RingBufferElementInfo) + sizeof(StarsDeviceErrorInfo))) {
            RingBufferElementInfo* info = reinterpret_cast<RingBufferElementInfo*>(dst);
            info->errorType = g_case_num;
            StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
            switch (g_case_num) {
                case FFTS_PLUS_AIVECTOR_ERROR:
                    errorInfo->u.coreErrorInfo.comm.streamId = g_streamId;
                    break;
                case FFTS_PLUS_SDMA_ERROR:
                    errorInfo->u.sdmaErrorInfo.comm.streamId = g_streamId;
                    break;
                case FFTS_PLUS_AICPU_ERROR:
                    errorInfo->u.aicpuErrorInfo.comm.streamId = g_streamId;
                    break;
                case DVPP_ERROR:
                    errorInfo->u.dvppErrorInfo.streamId = g_streamId;
                    break;
                case FFTS_PLUS_DSA_ERROR:
                    errorInfo->u.dsaErrorInfo.sqe.sqeHeader.rt_stream_id = g_streamId;
                    break;
                case SQE_ERROR:
                    errorInfo->u.sqeErrorInfo.streamId = g_streamId;
                    break;
                case WAIT_TIMEOUT_ERROR:
                    errorInfo->u.timeoutErrorInfo.streamId = g_streamId;
                    break;
                case HCCL_FFTSPLUS_TIMEOUT_ERROR:
                    errorInfo->u.hcclFftsplusTimeoutInfo.common.streamId = g_streamId;
                    break;
                case FUSION_KERNEL_ERROR:
                    errorInfo->u.fusionKernelErrorInfo.comm.streamId = g_streamId;
                    break;
                case CCU_ERROR:
                    errorInfo->u.ccuErrorInfo.comm.streamId = g_streamId;
                    break;
                default:
                    break;
            }
        }
        return RT_ERROR_NONE;
    }

    static rtError_t MemCopySyncForRingBuffer2(
        Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
    {
        uint32_t DEVICE_RINGBUFFER_SIZE = 2U * 1024U * 1024U;
        uint32_t RINGBUFFER_EXT_ONE_ELEMENT_LENGTH = 12288U; // 4K + 8K
        if (size == DEVICE_RINGBUFFER_SIZE) {
            // ringbuffer 头
            DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
            tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
            tmpCtrlInfo->tail = 1;
            tmpCtrlInfo->head = 0;

            size_t headSize = sizeof(DevRingBufferCtlInfo);
            size_t elementSize = RINGBUFFER_EXT_ONE_ELEMENT_LENGTH;
            uint8_t* infoAddr = reinterpret_cast<uint8_t*>(tmpCtrlInfo) + headSize + (tmpCtrlInfo->head * elementSize);
            RingBufferElementInfo* info = reinterpret_cast<RingBufferElementInfo*>(infoAddr);
            info->errorType = AICORE_ERROR;
            StarsDeviceErrorInfo* errorInfo = reinterpret_cast<StarsDeviceErrorInfo*>(info + 1);
            errorInfo->u.coreErrorInfo.comm.streamId = g_sId;
            errorInfo->u.coreErrorInfo.comm.taskId = g_tId;
            errorInfo->u.coreErrorInfo.comm.coreNum = 0U;
        }
        return RT_ERROR_NONE;
    }

    static rtError_t MemCopySyncStub0(
        Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
    {
        RtsTimeoutStreamSnapshot* Snapshot = reinterpret_cast<RtsTimeoutStreamSnapshot*>(dst);
        if (g_printType == 0) {
            Snapshot->stream_num = 0;
        } else if (g_printType == 1) {
            Snapshot->stream_num = 1;
        } else if (g_printType == 2) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 0;
        } else if (g_printType == 3) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 1;
        } else if (g_printType == 4) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 2;
        } else if (g_printType == 5) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 3;
        } else if (g_printType == 6) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 4;
        } else if (g_printType == 7) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 5;
        } else if (g_printType == 8) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 6;
        } else if (g_printType == 9) {
            Snapshot->stream_num = 1;
            Snapshot->detailInfo[0].stream_id = 1;
            Snapshot->detailInfo[0].task_id = 7;
        }

        return DRV_ERROR_NONE;
    }

    static rtError_t MemCopySyncStub1(
        Driver* drv, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind)
    {
        DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(dst);
        tmpCtrlInfo->magic = 0;
        tmpCtrlInfo->ringBufferLen = 0;
        return DRV_ERROR_NONE;
    }

private:
    rtChipType_t originType;
};

uint32_t ChipDeviceTest::g_case_num = 0;
uint32_t ChipDeviceTest::g_streamId = 0;
uint16_t ChipDeviceTest::g_sId = 0;
uint16_t ChipDeviceTest::g_tId = 0;
uint32_t ChipDeviceTest::g_printType = 0;

DevRingBufferCtlInfo ctrlInfo;
DVresult cmodelDrvMemcpyStubForDevErrProc(
    DVdeviceptr dst, size_t destMax, DVdeviceptr src, size_t size, drvMemcpyKind_t kind)
{
    ctrlInfo.ringBufferLen = RINGBUFFER_LEN;
    ctrlInfo.magic = RINGBUFFER_MAGIC;
    ctrlInfo.head = 0U;
    ctrlInfo.tail = 1U;
    size_t cpySize = (size < sizeof(DevRingBufferCtlInfo)) ? size : sizeof(DevRingBufferCtlInfo);
    (void)memcpy_s(reinterpret_cast<void*>(dst), cpySize, &ctrlInfo, cpySize);
    return DRV_ERROR_NONE;
}

TEST_F(ChipDeviceTest, device_error_proc2)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[16]);
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    rtError_t error = errorProc->ProcRingBufferTask(hostAddr.get(), false, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = hostAddr.get();

    MOCKER(cmodelDrvMemcpy).stubs().will(invoke(cmodelDrvMemcpyStubForDevErrProc));
    MOCKER_CPP(&DeviceErrorProc::ProcessOneElementInRingBuffer).stubs().will(returnValue(RT_ERROR_NONE));
    error = errorProc->ProcErrorInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, device_error_proc_check_ringbuffer_len)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    {
        DeviceErrorProc errorProc(device);
        DevRingBufferCtlInfo ctlInfo = {};
        ctlInfo.magic = RINGBUFFER_MAGIC;
        ctlInfo.ringBufferLen = RINGBUFFER_LEN;

        EXPECT_EQ(errorProc.CheckValid(&ctlInfo), RT_ERROR_NONE);
        ctlInfo.ringBufferLen = RINGBUFFER_LEN - 1U;
        EXPECT_EQ(errorProc.CheckValid(&ctlInfo), RT_ERROR_INVALID_VALUE);
        ctlInfo.ringBufferLen = RINGBUFFER_LEN + 1U;
        EXPECT_EQ(errorProc.CheckValid(&ctlInfo), RT_ERROR_INVALID_VALUE);
    }

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);
extern std::string g_allDlogRecordLines;

namespace {
enum ControlScenario : uint32_t {
    VALID_FIRST_INDEX,
    VALID_LAST_INDEX,
    INVALID_HEAD,
    INVALID_TAIL,
    ZERO_LENGTH,
    INVALID_MAGIC
};
enum CleanupScenario : uint32_t {
    CLEAN_SUCCESS,
    CLEAN_READ_FAILURE,
    CLEAN_RETRY_SUCCESS,
    CLEAN_RETRY_FAILURE,
    CLEAN_WRITE_FAILURE
};
enum ProcessingScenario : uint32_t {
    EMPTY_BUFFER,
    PROCESS_READ_FAILURE,
    PROCESS_WRITE_FAILURE,
    PROCESS_SUCCESS,
    RECORD_FAILURE
};
enum CapabilityScenario : uint32_t { BAD_CAPABILITY_MAGIC, BAD_CAPABILITY_DEPTH, EMPTY_CAPABILITY, VALID_CAPABILITY };
enum RecordScenario : uint32_t { CONTIGUOUS_RECORDS, WRAPPED_RECORDS };
} // namespace

class RingbufferRegressionTest : public ChipDeviceTest {
protected:
    void TearDown() override
    {
        GlobalMockObject::verify();
        ClearLastDlogRecordLine();
        ChipDeviceTest::TearDown();
    }
};

class RingbufferControlBoundaryTest : public RingbufferRegressionTest, public WithParamInterface<ControlScenario> {};

TEST_P(RingbufferControlBoundaryTest, CheckValidPreservesControlAndReturnsExpectedResult)
{
    Device* device = Runtime::Instance()->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    {
        DeviceErrorProc errorProc(device);
        const uint32_t capacity = GetRingbufferElementNum();
        ASSERT_GT(capacity, 1U);
        DevRingBufferCtlInfo control = {};
        control.magic = RINGBUFFER_MAGIC;
        control.ringBufferLen = capacity;
        const ControlScenario scenario = GetParam();
        switch (scenario) {
            case VALID_FIRST_INDEX:
                break;
            case VALID_LAST_INDEX:
                control.head = capacity - 1U;
                control.tail = capacity - 1U;
                break;
            case INVALID_HEAD:
                control.head = capacity;
                break;
            case INVALID_TAIL:
                control.tail = capacity;
                break;
            case ZERO_LENGTH:
                control.ringBufferLen = 0U;
                break;
            case INVALID_MAGIC:
                control.magic = RINGBUFFER_MAGIC ^ 1U;
                break;
        }
        const auto original = control;
        const rtError_t expected =
            (scenario == VALID_FIRST_INDEX || scenario == VALID_LAST_INDEX) ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE;
        ClearLastDlogRecordLine();
        const rtError_t actual = errorProc.CheckValid(&control);
        EXPECT_EQ(actual, expected);
        EXPECT_EQ(control.magic, original.magic);
        EXPECT_EQ(control.ringBufferLen, original.ringBufferLen);
        EXPECT_EQ(control.head, original.head);
        EXPECT_EQ(control.tail, original.tail);
        if (scenario == INVALID_HEAD || scenario == INVALID_TAIL) {
            EXPECT_TRUE(DlogRecordContains("Invalid ringbuffer control information:"));
            EXPECT_TRUE(DlogRecordContains(
                "Expected: head and tail in [0, " + std::to_string(capacity) + "), depth=" + std::to_string(capacity)));
        }
        if (scenario == ZERO_LENGTH) {
            EXPECT_TRUE(DlogRecordContains("Invalid ringbuffer length: ringBufferLen=0. Expected: ringBufferLen > 0."));
        }
        if (scenario == INVALID_MAGIC) {
            EXPECT_TRUE(DlogRecordContains(
                "Invalid ringbuffer magic: magic=" + std::to_string(control.magic) +
                ". Expected: magic=" + std::to_string(RINGBUFFER_MAGIC) + "."));
        }
        if (expected != RT_ERROR_NONE) {
            EXPECT_TRUE(DlogRecordContains(". The ringbuffer magic"));
            EXPECT_TRUE(DlogRecordContains(", the tail of ringbuffer"));
            EXPECT_TRUE(DlogRecordContains(", the elementSize of ringbuffer"));
        }
    }
    GlobalMockObject::verify();
}

INSTANTIATE_TEST_SUITE_P(
    DeviceErrorLogRegression, RingbufferControlBoundaryTest,
    Values<ControlScenario>(
        VALID_FIRST_INDEX, VALID_LAST_INDEX, INVALID_HEAD, INVALID_TAIL, ZERO_LENGTH, INVALID_MAGIC));

TEST_F(ChipDeviceTest, device_error_zero_element_size_rejects_before_processing)
{
    Device* device = Runtime::Instance()->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    {
        DeviceErrorProc errorProc(device);
        DevRingBufferCtlInfo control = {};
        control.magic = RINGBUFFER_MAGIC;
        control.ringBufferLen = GetRingbufferElementNum();
        control.tail = 1U;
        ClearLastDlogRecordLine();
        const rtError_t actual = errorProc.ProcessOneElementInRingBufferImpl(
            &control, 0U, 1U, false, nullptr, 0U, DeviceErrorProc::ExtProcessorFn{});
        EXPECT_EQ(actual, RT_ERROR_INVALID_VALUE);
        EXPECT_EQ(control.head, 0U);
        EXPECT_EQ(control.tail, 1U);
        EXPECT_TRUE(DlogRecordContains("elementSize=0 bytes. Expected: elementSize > 0 bytes."));
        ClearLastDlogRecordLine();
    }
    GlobalMockObject::verify();
}

namespace {
struct CleanupCopyState {
    CleanupScenario scenario = CLEAN_SUCCESS;
    uint32_t reads = 0U;
    uint32_t writes = 0U;
    uint32_t writtenHead = 0U;
    uint32_t writtenTail = 0U;
};
CleanupCopyState cleanupCopyState;

rtError_t CleanupCopyStub(
    NpuDriver*, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind, bool, uint32_t)
{
    EXPECT_GE(destMax, size);
    if (kind == RT_MEMCPY_DEVICE_TO_HOST) {
        ++cleanupCopyState.reads;
        if (cleanupCopyState.scenario == CLEAN_READ_FAILURE ||
            (cleanupCopyState.scenario == CLEAN_RETRY_FAILURE && cleanupCopyState.reads == 2U)) {
            return RT_ERROR_DRV_INPUT;
        }
        auto* control = static_cast<DevRingBufferCtlInfo*>(dst);
        *control = {};
        control->magic = RINGBUFFER_MAGIC;
        control->ringBufferLen = GetRingbufferElementNum();
        control->tail = 1U;
        if ((cleanupCopyState.scenario == CLEAN_RETRY_SUCCESS || cleanupCopyState.scenario == CLEAN_RETRY_FAILURE) &&
            cleanupCopyState.reads == 1U) {
            control->ringBufferLen = 0U;
        }
        return RT_ERROR_NONE;
    }
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(size, 2U * sizeof(uint32_t));
    ++cleanupCopyState.writes;
    const auto* control = static_cast<const DevRingBufferCtlInfo*>(src);
    cleanupCopyState.writtenHead = control->head;
    cleanupCopyState.writtenTail = control->tail;
    return cleanupCopyState.scenario == CLEAN_WRITE_FAILURE ? RT_ERROR_DRV_INPUT : RT_ERROR_NONE;
}
} // namespace

class RingbufferCleanupRegressionTest : public RingbufferRegressionTest, public WithParamInterface<CleanupScenario> {};

TEST_P(RingbufferCleanupRegressionTest, CleanupPropagatesCopyFailureAndWritesConsumedHead)
{
    Device* device = Runtime::Instance()->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    {
        DeviceErrorProc errorProc(device);
        // Only the external memcpy boundary is replaced; CheckValid remains real.
        // This placeholder is never dereferenced and ownership is restored before destruction.
        DevRingBufferCtlInfo placeholder = {};
        const ScopeGuard restoreBuffer([&]() { errorProc.deviceRingBufferAddr_ = nullptr; });
        errorProc.deviceRingBufferAddr_ = &placeholder;
        cleanupCopyState = {};
        cleanupCopyState.scenario = GetParam();
        const ut::ScopedLogLevel logLevel(1);
        MOCKER_CPP_VIRTUAL(static_cast<NpuDriver*>(device->Driver_()), &NpuDriver::MemCopySync)
            .stubs()
            .will(invoke(CleanupCopyStub));
        ClearLastDlogRecordLine();
        const rtError_t actual = errorProc.ProcCleanRingbuffer();
        const bool success = GetParam() == CLEAN_SUCCESS || GetParam() == CLEAN_RETRY_SUCCESS;
        EXPECT_EQ(actual, success ? RT_ERROR_NONE : RT_ERROR_DRV_INPUT);
        EXPECT_EQ(
            cleanupCopyState.reads, GetParam() == CLEAN_RETRY_SUCCESS || GetParam() == CLEAN_RETRY_FAILURE ? 2U : 1U);
        EXPECT_EQ(
            cleanupCopyState.writes, GetParam() == CLEAN_READ_FAILURE || GetParam() == CLEAN_RETRY_FAILURE ? 0U : 1U);
        if (cleanupCopyState.writes != 0U) {
            EXPECT_EQ(cleanupCopyState.writtenHead, 1U);
            EXPECT_EQ(cleanupCopyState.writtenTail, 1U);
        }
        EXPECT_EQ(DlogRecordContains("Ringbuffer cleanup is complete."), success);
        if (!success) {
            EXPECT_TRUE(DlogRecordContains(" bytes, copy size="));
            EXPECT_TRUE(DlogRecordContains(" bytes."));
        }
        GlobalMockObject::verify();
    }
    cleanupCopyState = {};
}

INSTANTIATE_TEST_SUITE_P(
    DeviceErrorLogRegression, RingbufferCleanupRegressionTest,
    Values<CleanupScenario>(
        CLEAN_SUCCESS, CLEAN_READ_FAILURE, CLEAN_RETRY_SUCCESS, CLEAN_RETRY_FAILURE, CLEAN_WRITE_FAILURE));

namespace {
ProcessingScenario processingScenario = EMPTY_BUFFER;
rtError_t ProcessingCopyStub(
    NpuDriver*, void* dst, uint64_t destMax, const void* src, uint64_t size, rtMemcpyKind_t kind, bool, uint32_t)
{
    EXPECT_GE(destMax, size);
    if (kind == RT_MEMCPY_DEVICE_TO_HOST) {
        ++cleanupCopyState.reads;
        if (processingScenario == PROCESS_READ_FAILURE) {
            return RT_ERROR_DRV_INPUT;
        }
        auto* control = static_cast<DevRingBufferCtlInfo*>(dst);
        *control = {};
        control->magic = RINGBUFFER_MAGIC;
        control->ringBufferLen = GetRingbufferElementNum();
        control->tail = processingScenario == EMPTY_BUFFER ? 0U : 1U;
        return RT_ERROR_NONE;
    }
    EXPECT_EQ(kind, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(size, 2U * sizeof(uint32_t));
    ++cleanupCopyState.writes;
    EXPECT_EQ(static_cast<const DevRingBufferCtlInfo*>(src)->head, 1U);
    return processingScenario == PROCESS_WRITE_FAILURE ? RT_ERROR_DRV_INPUT : RT_ERROR_NONE;
}

} // namespace

class RingbufferProcessingRegressionTest : public RingbufferRegressionTest,
                                           public WithParamInterface<ProcessingScenario> {};

TEST_P(RingbufferProcessingRegressionTest, ProcessingPreservesFailureBoundaryAndCompletionCode)
{
    Device* device = Runtime::Instance()->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    const auto oldProperties = device->GetDevProperties();
    const ScopeGuard restoreProperties([&]() { device->RefreshDevProperties(oldProperties); });
    auto properties = oldProperties;
    properties.ringBufferMemCopyCycleTimes = 1U;
    device->RefreshDevProperties(properties);
    const bool oldTaskError = device->GetHasTaskError();
    const ScopeGuard restoreTaskError([&]() { device->SetHasTaskError(oldTaskError); });
    {
        DeviceErrorProc errorProc(device);
        DevRingBufferCtlInfo placeholder = {};
        const ScopeGuard restoreBuffer([&]() { errorProc.deviceRingBufferAddr_ = nullptr; });
        errorProc.deviceRingBufferAddr_ = &placeholder;
        processingScenario = GetParam();
        cleanupCopyState = {};
        device->SetHasTaskError(false);
        const ut::ScopedLogLevel logLevel(1);
        MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChipIsHaveStars).stubs().will(returnValue(false));
        MOCKER_CPP(&Runtime::SetWatchDogDevStatus).stubs().will(returnValue(RT_ERROR_NONE));
        MOCKER_CPP_VIRTUAL(static_cast<NpuDriver*>(device->Driver_()), &NpuDriver::MemCopySync)
            .stubs()
            .will(invoke(ProcessingCopyStub));
        MOCKER_CPP(&DeviceErrorProc::ProcessOneElementInRingBuffer)
            .expects(exactly((GetParam() == PROCESS_SUCCESS || GetParam() == RECORD_FAILURE) ? 1U : 0U))
            .with(mockcpp::any(), eq(uint32_t{0}), eq(uint32_t{1}))
            .will(returnValue(GetParam() == RECORD_FAILURE ? RT_ERROR_DRV_INPUT : RT_ERROR_NONE));
        ClearLastDlogRecordLine();
        const rtError_t actual = errorProc.ProcErrorInfoWithoutLock(nullptr, false);
        const rtError_t expected = GetParam() == EMPTY_BUFFER ?
                                       RT_ERROR_DEVICE_RINGBUFFER_NO_DATA :
                                       (GetParam() == PROCESS_SUCCESS ? RT_ERROR_NONE : RT_ERROR_DRV_INPUT);
        EXPECT_EQ(actual, expected);
        EXPECT_EQ(cleanupCopyState.reads, 1U);
        EXPECT_EQ(
            cleanupCopyState.writes,
            (GetParam() == PROCESS_WRITE_FAILURE || GetParam() == PROCESS_SUCCESS || GetParam() == RECORD_FAILURE) ?
                1U :
                0U);
        EXPECT_EQ(
            device->GetHasTaskError(),
            (GetParam() == PROCESS_WRITE_FAILURE || GetParam() == PROCESS_SUCCESS || GetParam() == RECORD_FAILURE));
        EXPECT_EQ(DlogRecordContains("No error info for the device."), GetParam() == EMPTY_BUFFER);
        EXPECT_EQ(
            DlogRecordContains("Device error info processing is complete"),
            (GetParam() == PROCESS_SUCCESS || GetParam() == RECORD_FAILURE));
        if ((GetParam() == PROCESS_SUCCESS || GetParam() == RECORD_FAILURE)) {
            char code[32] = {};
            snprintf(code, sizeof(code), "retCode=%#x.", actual);
            EXPECT_TRUE(DlogRecordContains(code));
        } else if (GetParam() != EMPTY_BUFFER) {
            EXPECT_TRUE(DlogRecordContains(" bytes, copy size="));
        }
        GlobalMockObject::verify();
    }
    cleanupCopyState = {};
    processingScenario = EMPTY_BUFFER;
}

INSTANTIATE_TEST_SUITE_P(
    DeviceErrorLogRegression, RingbufferProcessingRegressionTest,
    Values<ProcessingScenario>(
        EMPTY_BUFFER, PROCESS_READ_FAILURE, PROCESS_WRITE_FAILURE, PROCESS_SUCCESS, RECORD_FAILURE));

TEST_F(ChipDeviceTest, device_error_sdma_log_separates_description_and_preserves_config)
{
    DeviceErrorInfo info = {};
    info.u.sdmaErrorInfo.deviceId = 7U;
    info.u.sdmaErrorInfo.channel = 0x12U;
    info.u.sdmaErrorInfo.channelStatus = SDMA_ERROR_TIMEOUT;
    info.u.sdmaErrorInfo.setting1 = 0x123456789abcdef0ULL;
    info.u.sdmaErrorInfo.setting2 = 0x23456789abcdef01ULL;
    info.u.sdmaErrorInfo.setting3 = 0x3456789abcdef012ULL;
    info.u.sdmaErrorInfo.sqBaseAddr = 0x456789abcdef0123ULL;
    ClearLastDlogRecordLine();
    EXPECT_EQ(DeviceErrorProc::ProcessSdmaErrorInfo(&info, 4294967297ULL, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("device(7), serial number is 4294967297."));
    EXPECT_TRUE(DlogRecordContains("sdma channel is 0x12"));
    EXPECT_TRUE(DlogRecordContains("time out Its config includes: setting1=0x123456789abcdef0"));
    EXPECT_TRUE(DlogRecordContains("setting2=0x23456789abcdef01, setting3=0x3456789abcdef012"));
    EXPECT_TRUE(DlogRecordContains("sq base addr=0x456789abcdef0123"));
    EXPECT_FALSE(DlogRecordContains(".. Its config includes:"));
    EXPECT_FALSE(DlogRecordContains(".;"));

    info.u.sdmaErrorInfo.channelStatus = 0U;
    info.u.sdmaErrorInfo.cqeStatus = 3U;
    ClearLastDlogRecordLine();
    EXPECT_EQ(DeviceErrorProc::ProcessSdmaErrorInfo(&info, 4294967297ULL, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("the description of CQE status: Reserved. Its config includes:"));
    EXPECT_FALSE(DlogRecordContains(".. Its config includes:"));
    EXPECT_FALSE(DlogRecordContains(".;"));
    EXPECT_TRUE(DlogRecordContains("setting1=0x123456789abcdef0"));
    EXPECT_TRUE(DlogRecordContains("sq base addr=0x456789abcdef0123"));

    info.u.sdmaErrorInfo.cqeStatus = 0xffU;
    ClearLastDlogRecordLine();
    EXPECT_EQ(DeviceErrorProc::ProcessSdmaErrorInfo(&info, 4294967297ULL, nullptr), RT_ERROR_NONE);
    EXPECT_TRUE(DlogRecordContains("the value of CQE status is 255."));
    EXPECT_TRUE(DlogRecordContains("the description of CQE status:  Its config includes:"));
    EXPECT_FALSE(DlogRecordContains(".. Its config includes:"));
    EXPECT_FALSE(DlogRecordContains(".;"));
    EXPECT_TRUE(DlogRecordContains("setting1=0x123456789abcdef0"));
    EXPECT_TRUE(DlogRecordContains("sq base addr=0x456789abcdef0123"));
    ClearLastDlogRecordLine();
    GlobalMockObject::verify();
}

namespace {
TschCapability capabilityInput = {};
uint32_t capabilityReads = 0U;
rtError_t CapabilityCopyStub(
    NpuDriver*, void* dst, uint64_t destMax, const void*, uint64_t size, rtMemcpyKind_t kind, bool, uint32_t)
{
    ++capabilityReads;
    EXPECT_EQ(kind, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(size, sizeof(TschCapability));
    EXPECT_EQ(destMax, sizeof(TschCapability));
    return memcpy_s(dst, destMax, &capabilityInput, sizeof(capabilityInput)) == EOK ? RT_ERROR_NONE :
                                                                                      RT_ERROR_SEC_HANDLE;
}
} // namespace

class TschCapabilityRegressionTest : public RingbufferRegressionTest, public WithParamInterface<CapabilityScenario> {};

TEST_P(TschCapabilityRegressionTest, InvalidHeaderUsesLegacyAndValidHeaderInitializesCapability)
{
    auto* device = static_cast<RawDevice*>(Runtime::Instance()->DeviceRetain(0, 0));
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    // Preserve existing device-owned capability; InitTschCapability deletes its previous allocation.
    const auto* oldCapability = device->tschCapability_;
    const auto oldLen = device->tschCapaLen_;
    const auto oldDepth = device->tschCapaDepth_;
    const auto oldTiling = Runtime::Instance()->GetTilingkeyFlag();
    const ScopeGuard restoreCapability([&]() {
        delete[] device->tschCapability_;
        device->tschCapability_ = oldCapability;
        device->tschCapaLen_ = oldLen;
        device->tschCapaDepth_ = oldDepth;
        Runtime::Instance()->SetTilingkeyFlag(oldTiling);
        capabilityInput = {};
        capabilityReads = 0U;
    });
    device->tschCapability_ = nullptr;
    device->tschCapaLen_ = 0U;
    device->tschCapaDepth_ = 0U;
    {
        DeviceErrorProc errorProc(device);
        std::vector<char> deviceMemory(errorProc.ringBufferSize_, 0);
        capabilityInput = {};
        capabilityInput.header.magic = RINGBUFFER_CAPABILITY_MAGIC;
        capabilityInput.header.depth = sizeof(capabilityInput.capability);
        capabilityInput.header.tail = 2U;
        capabilityInput.capability[0] = 0x5aU;
        capabilityInput.capability[1] = 0xa5U;
        if (GetParam() == BAD_CAPABILITY_MAGIC) {
            capabilityInput.header.magic ^= 1U;
        }
        if (GetParam() == BAD_CAPABILITY_DEPTH) {
            --capabilityInput.header.depth;
        }
        if (GetParam() == EMPTY_CAPABILITY) {
            capabilityInput.header.tail = 0U;
        }
        capabilityReads = 0U;
        const ut::ScopedLogLevel logLevel(1);
        MOCKER_CPP_VIRTUAL(device, &RawDevice::IsSupportFeature).stubs().will(returnValue(false));
        MOCKER_CPP_VIRTUAL(device, &RawDevice::SetSupportFlipVersionSwitch).stubs().will(ignoreReturnValue());
        MOCKER_CPP_VIRTUAL(static_cast<NpuDriver*>(device->Driver_()), &NpuDriver::MemCopySync)
            .stubs()
            .will(invoke(CapabilityCopyStub));
        ClearLastDlogRecordLine();
        EXPECT_EQ(errorProc.GetTschCapability(deviceMemory.data()), RT_ERROR_NONE);
        EXPECT_EQ(capabilityReads, 1U);
        EXPECT_EQ(
            DlogRecordContains("TSCH does not support the capability feature. Using the old solution."),
            GetParam() != VALID_CAPABILITY);
        if (GetParam() != VALID_CAPABILITY) {
            EXPECT_EQ(device->tschCapability_, nullptr);
            EXPECT_EQ(device->tschCapaLen_, 0U);
        } else {
            EXPECT_EQ(device->tschCapaLen_, 2U);
            EXPECT_EQ(device->tschCapaDepth_, sizeof(capabilityInput.capability));
            EXPECT_NE(device->tschCapability_, nullptr);
            if (device->tschCapability_ != nullptr) {
                EXPECT_EQ(device->tschCapability_[0], 0x5aU);
                EXPECT_EQ(device->tschCapability_[1], 0xa5U);
            }
        }
        GlobalMockObject::verify();
    }
}

INSTANTIATE_TEST_SUITE_P(
    DeviceErrorLogRegression, TschCapabilityRegressionTest,
    Values<CapabilityScenario>(BAD_CAPABILITY_MAGIC, BAD_CAPABILITY_DEPTH, EMPTY_CAPABILITY, VALID_CAPABILITY));

class RingbufferRecordOrderTest : public RingbufferRegressionTest, public WithParamInterface<RecordScenario> {};

TEST_P(RingbufferRecordOrderTest, ValidCompleteRecordsAreProcessedOnceInRingOrder)
{
    Device* device = Runtime::Instance()->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const ScopeGuard releaseDevice([&]() { Runtime::Instance()->DeviceRelease(device); });
    const uint32_t oldVersion = device->GetTschVersion();
    const ScopeGuard restoreVersion([&]() { device->SetTschVersion(oldVersion); });
    device->SetTschVersion(TS_VERSION_AIC_ERR_REG_EXT);
    {
        DeviceErrorProc errorProc(device);
        const uint32_t capacity = GetRingbufferElementNum();
        const size_t elementSize = sizeof(RingBufferElementInfo) + sizeof(DeviceErrorInfo);
        const size_t bytes = sizeof(DevRingBufferCtlInfo) + capacity * elementSize;
        std::vector<uint64_t> memory((bytes + sizeof(uint64_t) - 1U) / sizeof(uint64_t), 0U);
        auto* control = reinterpret_cast<DevRingBufferCtlInfo*>(memory.data());
        control->magic = RINGBUFFER_MAGIC;
        control->ringBufferLen = capacity;
        control->elementSize = elementSize;
        const uint32_t head = GetParam() == CONTIGUOUS_RECORDS ? 0U : capacity - 1U;
        const uint32_t tail = (head + 2U) % capacity;
        for (uint32_t i = 0U; i < 2U; ++i) {
            const uint32_t index = (head + i) % capacity;
            auto* element = reinterpret_cast<RingBufferElementInfo*>(
                reinterpret_cast<char*>(control) + sizeof(*control) + index * elementSize);
            element->errorType = SDMA_ERROR;
            element->errorNumber = 10001U + i;
            auto* payload = reinterpret_cast<DeviceErrorInfo*>(element + 1);
            payload->u.sdmaErrorInfo.channelStatus = SDMA_ERROR_TIMEOUT;
        }
        control->head = head;
        control->tail = tail;
        ClearLastDlogRecordLine();
        EXPECT_EQ(errorProc.ProcessOneElementInRingBuffer(control, head, tail), RT_ERROR_NONE);
        const std::string first = "serial number is 10001.";
        const std::string second = "serial number is 10002.";
        const size_t firstPos = g_allDlogRecordLines.find(first);
        const size_t secondPos = g_allDlogRecordLines.find(second);
        EXPECT_NE(firstPos, std::string::npos);
        EXPECT_NE(secondPos, std::string::npos);
        EXPECT_LT(firstPos, secondPos);
        if (firstPos != std::string::npos) {
            EXPECT_EQ(g_allDlogRecordLines.find(first, firstPos + 1U), std::string::npos);
        }
        if (secondPos != std::string::npos) {
            EXPECT_EQ(g_allDlogRecordLines.find(second, secondPos + 1U), std::string::npos);
        }
        EXPECT_EQ(control->head, head);
        EXPECT_EQ(control->tail, tail);
    }
}

INSTANTIATE_TEST_SUITE_P(
    DeviceErrorLogRegression, RingbufferRecordOrderTest, Values<RecordScenario>(CONTIGUOUS_RECORDS, WRAPPED_RECORDS));

TEST_F(ChipDeviceTest, device_error_report_ringbuffer_01)
{
    uint16_t streamId;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[16]);
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    rtError_t error = errorProc->ProcRingBufferTask(hostAddr.get(), false, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = hostAddr.get();
    EXPECT_NE(errorProc->deviceRingBufferAddr_, nullptr);
    DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(errorProc->deviceRingBufferAddr_);
    tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
    tmpCtrlInfo->head = 0;
    tmpCtrlInfo->tail = 1;

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));
    error = errorProc->ReportRingBuffer(&streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, device_error_clean_ringbuffer_01)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[16]);
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    rtError_t error = errorProc->ProcRingBufferTask(hostAddr.get(), false, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = hostAddr.get();
    EXPECT_NE(errorProc->deviceRingBufferAddr_, nullptr);
    DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(errorProc->deviceRingBufferAddr_);
    tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
    tmpCtrlInfo->head = 0;
    tmpCtrlInfo->tail = 1;

    MOCKER_CPP_VIRTUAL((NpuDriver*)(device->Driver_()), &NpuDriver::MemCopySync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE));

    MOCKER_CPP(&DeviceErrorProc::CheckValid).stubs().will(returnValue(RT_ERROR_NONE));

    error = errorProc->ProcCleanRingbuffer();
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, device_error_clean_ringbuffer_02)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[16]);
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    rtError_t error = errorProc->ProcRingBufferTask(hostAddr.get(), false, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = hostAddr.get();
    EXPECT_NE(errorProc->deviceRingBufferAddr_, nullptr);
    DevRingBufferCtlInfo* tmpCtrlInfo = reinterpret_cast<DevRingBufferCtlInfo*>(errorProc->deviceRingBufferAddr_);
    tmpCtrlInfo->magic = RINGBUFFER_MAGIC;
    tmpCtrlInfo->head = 0;
    tmpCtrlInfo->tail = 1;
    tmpCtrlInfo->ringBufferLen = 0;

    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub1));

    MOCKER_CPP(&DeviceErrorProc::CheckValid).stubs().will(returnValue(RT_ERROR_NONE));

    error = errorProc->ProcCleanRingbuffer();
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete errorProc;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, PrintSnapshotInfo)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetSnapshotFlag(false);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub0));
    device->SetTschVersion(TS_VERSION_STREAM_TIMEOUT_SNAPSHOT);
    device->IsPrintStreamTimeoutSnapshot();
    device->GetSnapshotAddr();
    device->GetSnapshotLen();
    errorProc->GetSnapshotAddr();
    errorProc->GetSnapshotLen();
    device->SetSnapshotFlag(true);
    errorProc->ProduceProcNum();
    errorProc->ConsumeProcNum(0);
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    rtError_t error;
    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_EVENT_RECORD, error);
    device->SetSnapshotFlag(true);

    g_printType = 0;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);
    g_printType = 3;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_STREAM_WAIT_EVENT, error);
    device->SetSnapshotFlag(true);
    g_printType = 4;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_RECORD, error);
    device->SetSnapshotFlag(true);
    g_printType = 5;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_WAIT, error);
    device->SetSnapshotFlag(true);
    g_printType = 6;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICORE, error);
    device->SetSnapshotFlag(true);
    g_printType = 7;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICPU, error);
    device->SetSnapshotFlag(true);
    g_printType = 8;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_MODEL_END_GRAPH, error);
    device->SetSnapshotFlag(true);
    g_printType = 9;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    DELETE_A(errorProc->deviceRingBufferAddr_);
    delete errorProc;
    delete stm;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, PrintStreamTimeoutSnapshotInfo_test)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetSnapshotFlag(false);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub0));

    device->IsPrintStreamTimeoutSnapshot();
    device->GetSnapshotAddr();
    device->GetSnapshotLen();
    errorProc->GetSnapshotAddr();
    errorProc->GetSnapshotLen();
    device->SetSnapshotFlag(true);

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    rtError_t error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    device->SetTschVersion(TS_VERSION_SET_STREAM_MODE);
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->SetTschVersion(TS_VERSION_STREAM_TIMEOUT_SNAPSHOT);
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    g_printType = 1;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    g_printType = 2;
    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICORE, error);
    device->SetSnapshotFlag(true);
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_EVENT_RECORD, error);
    device->SetSnapshotFlag(true);
    g_printType = 3;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_STREAM_WAIT_EVENT, error);
    device->SetSnapshotFlag(true);
    g_printType = 4;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_RECORD, error);
    device->SetSnapshotFlag(true);
    g_printType = 5;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_WAIT, error);
    device->SetSnapshotFlag(true);
    g_printType = 6;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICPU, error);
    device->SetSnapshotFlag(true);
    g_printType = 7;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    std::unique_ptr<char[]> hostAddr(new (std::nothrow) char[16]);
    error = errorProc->ProcRingBufferTask(hostAddr.get(), false, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    errorProc->deviceRingBufferAddr_ = hostAddr.get();
    EXPECT_NE(errorProc->deviceRingBufferAddr_, nullptr);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICPU, error);
    device->SetSnapshotFlag(true);
    g_printType = 7;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = errorProc->ProcCleanRingbuffer();
    delete errorProc;
    delete stm;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, PrintStreamTimeoutSnapshotInfo_add)
{
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    device->SetSnapshotFlag(false);
    DeviceErrorProc* errorProc = new DeviceErrorProc(device);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync).stubs().will(invoke(MemCopySyncStub0));

    device->GetSnapshotAddr();
    device->GetSnapshotLen();
    errorProc->GetSnapshotAddr();
    errorProc->GetSnapshotLen();
    device->SetSnapshotFlag(true);
    MOCKER_CPP(&DeviceErrorProc::IsPrintStreamTimeoutSnapshot).stubs().will(returnValue(true));
    g_printType = 0;
    rtError_t error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stm = new Stream(device, 1);
    stm->streamId_ = 1;
    g_printType = 2;
    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICORE, error);
    device->SetSnapshotFlag(true);
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_EVENT_RECORD, error);
    device->SetSnapshotFlag(true);
    g_printType = 3;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_STREAM_WAIT_EVENT, error);
    device->SetSnapshotFlag(true);
    g_printType = 4;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_STREAM_WAIT_EVENT, error);
    device->SetSnapshotFlag(true);
    g_printType = 4;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_RECORD, error);
    device->SetSnapshotFlag(true);
    g_printType = 5;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_NOTIFY_WAIT, error);
    device->SetSnapshotFlag(true);
    g_printType = 6;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    device->GetTaskFactory()->Alloc(stm, TS_TASK_TYPE_KERNEL_AICPU, error);
    device->SetSnapshotFlag(true);
    g_printType = 7;
    error = errorProc->PrintStreamTimeoutSnapshotInfo();
    EXPECT_EQ(error, RT_ERROR_NONE);

    DELETE_A(errorProc->deviceRingBufferAddr_);
    delete errorProc;
    delete stm;
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
}

TEST_F(ChipDeviceTest, get_davidDieNum_failed)
{
    rtError_t error;
    int32_t devId = 1;
    RawDevice* device = new RawDevice(1);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipOld = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_DRV_INPUT));
    MOCKER(halGetChipCapability)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = device->Init();
    EXPECT_EQ(error, RT_ERROR_DRV_INPUT);
    rtInstance->SetChipType(chipOld);
    GlobalContainer::SetRtChipType(chipOld);
    delete (device);
}

TEST_F(ChipDeviceTest, AS31XM1X_SPM_TEST)
{
    rtError_t error;
    RawDevice* dev = new RawDevice(1);
    error = GET_CHIP_FEATURE_SET(CHIP_AS31XM1, dev->featureSet_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    bool isSPM = dev->IsSPM(nullptr);
    EXPECT_EQ(isSPM, false);
    error = dev->FreeSPM(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete dev;
}
