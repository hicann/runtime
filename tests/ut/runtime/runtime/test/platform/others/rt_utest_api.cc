/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_event.hpp"
#include "kernel.hpp"
#include "api_impl_mem_queue.hpp"
#include "../../rt_utest_api.hpp"
#include "../../common/rt_utest_errmsg_helper.hpp"
#include "enum_log.h"
#include "acl_base_rt.h"
#include "profiling_task.h"
#include "../../data/elf.h"
#include "../../rt_utest_config_define.hpp"
#include "rt_unwrap.h"
#include "npu_driver.hpp"
#include "memset_common.h"
#include "memcpy_c.hpp"
#include "internal_error_define.hpp"
#include "acl/acl_api_error.hpp"
#include "acl_rt_device_dispatch.h"
#include "acl_rt_event_dispatch.h"
#include "acl_rt_kernel_dispatch.h"
#include "acl_rt_memory_dispatch.h"
#include "acl_rt_stream_dispatch.h"
#include "base_info.hpp"
#include "dev_info_manage.h"
#include "error_message_manage.hpp"
#include "inner_thread_local.hpp"
#include "acl_rt_soc_dispatch.h"
#include "platform_manager_v2.h"
#include "soc_info.h"
#include <atomic>
#include <cerrno>
#include <thread>
#include "task.hpp"

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
constexpr const char_t* TASK_FAIL_CALLBACK_TEST_MODULE = "ASCENDCL";
std::atomic<uint32_t> g_taskFailCallbackACount{0U};
std::atomic<uint32_t> g_taskFailCallbackBCount{0U};

void TaskFailCallbackA(rtExceptionInfo_t* exceptionInfo)
{
    (void)exceptionInfo;
    ++g_taskFailCallbackACount;
}

void TaskFailCallbackB(rtExceptionInfo_t* exceptionInfo)
{
    (void)exceptionInfo;
    ++g_taskFailCallbackBCount;
}

std::string MakeTaskFailCallbackRegName(const char_t* moduleName, const void* callback)
{
    return std::string(moduleName) + ":" + std::to_string(RtPtrToValue(callback));
}
} // namespace

static rtError_t IpcOpenNotifyStubSucc(
    cce::runtime::ApiImpl* api, Notify** const retNotify, const char_t* const name, uint32_t flag)
{
    (void)api;
    (void)name;
    (void)flag;
    if (retNotify == nullptr) {
        return RT_ERROR_INVALID_VALUE;
    }
    Notify* realNotify = new (std::nothrow) Notify(0, 0);
    if (realNotify == nullptr) {
        return RT_ERROR_NOTIFY_NEW;
    }
    InitEmbeddedInnerHandle<Notify>(realNotify);
    *retNotify = realNotify;
    return RT_ERROR_NONE;
}

static uint32_t g_halMemCreateMemType = MEM_MAX_TYPE;
static uint32_t g_halMemGetAllocationGranularityMemType = MEM_MAX_TYPE;

static drvError_t HalMemCreateRecordMemType(
    drv_mem_handle_t** handle, size_t size, const struct drv_mem_prop* prop, uint64_t flag)
{
    (void)handle;
    (void)size;
    (void)flag;
    g_halMemCreateMemType = prop->mem_type;
    return DRV_ERROR_NONE;
}

static drvError_t HalMemGetAllocationGranularityRecordMemType(
    const struct drv_mem_prop* prop, drv_mem_granularity_options option, size_t* granularity)
{
    (void)option;
    g_halMemGetAllocationGranularityMemType = prop->mem_type;
    *granularity = 0;
    return DRV_ERROR_NONE;
}

static void CheckRtMemGetAllocationGranularityByPolicy(
    Runtime* rtInstance, const rtChipType_t oriChipType, rtDrvMemProp_t* const prop)
{
    size_t granularity;
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    EXPECT_EQ(rtMemGetAllocationGranularity(prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity), ACL_RT_SUCCESS);
    MOCKER(halMemGetAllocationGranularity).stubs().will(invoke(HalMemGetAllocationGranularityRecordMemType));
    prop->mem_type = MEM_P2P_HBM_TYPE;
    EXPECT_EQ(rtMemGetAllocationGranularity(prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity), RT_ERROR_NONE);
    EXPECT_EQ(g_halMemGetAllocationGranularityMemType, static_cast<uint32_t>(MEM_P2P_DDR_TYPE));
    GlobalMockObject::verify();
    MOCKER(halMemGetAllocationGranularity).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(
        rtMemGetAllocationGranularity(prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity),
        ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
}

TEST_F(ApiTest, ModelTaskUpdateNullDestination)
{
    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(api.ModelTaskUpdate(nullptr, 0U, nullptr, nullptr), RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, util_test)
{
    rtError_t error;
    uint8_t utilValue = 0;
    MOCKER(halGetDeviceInfo).stubs().will(returnValue(DRV_ERROR_NONE));
    error = rtGetAllUtilizations(0, RT_UTIL_TYPE_AICORE, &utilValue);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtGetAllUtilizations(0, RT_UTIL_TYPE_AIVECTOR, &utilValue);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtGetAllUtilizations(0, RT_UTIL_TYPE_AICPU, &utilValue);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t type = rtInstance->chipType_;
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtGetAllUtilizations(0, RT_UTIL_TYPE_MAX, &utilValue);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    GlobalContainer::SetRtChipType(type);
}

TEST_F(ApiTest, ut_GetAddrAndPrefCntWithHandle_null)
{
    uint32_t prefetchCnt = 0;
    rtError_t error = rtGetAddrAndPrefCntWithHandle(NULL, NULL, NULL, &prefetchCnt);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, TestRtsGetDeviceInfo)
{
    ApiImpl impl;
    ApiDecorator apiDecorator(&impl);
    ApiErrorDecorator apiError(&impl);

    int32_t devid = 0;
    rtError_t error;
    bool isHugeOnly = true;
    size_t freeSize = 0;
    size_t totalSize = 0;
    int64_t val = 0;

    MOCKER_CPP(&fe::PlatformInfoManager::InitRuntimePlatformInfos).stubs().will(returnValue(0xFFFFFFFF));

    error = apiDecorator.MemGetInfoByDeviceId(devid, isHugeOnly, &freeSize, &totalSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = apiDecorator.GetDeviceInfoFromPlatformInfo(devid, "SoCInfo", "cube_core_cnt", &val);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = apiError.MemGetInfoByDeviceId(devid, isHugeOnly, &freeSize, &totalSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = apiError.GetDeviceInfoFromPlatformInfo(devid, "SoCInfo", "cube_core_cnt", &val);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, testRtDevBinaryRegisterAllApiTest)
{
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DevBinaryRegister).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.DevBinaryRegister(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetNotifyAddress).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetNotifyAddress(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::RegisterAllKernel).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.RegisterAllKernel(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BinaryRegisterToFastMemory).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BinaryRegisterToFastMemory(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DevBinaryUnRegister).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.DevBinaryUnRegister(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MetadataRegister).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.MetadataRegister(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::FunctionRegister).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.FunctionRegister(NULL, NULL, NULL, NULL, -1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetAddrAndPrefCntWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetAddrAndPrefCntWithHandle(NULL, NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::KernelGetAddrAndPrefCnt).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.KernelGetAddrAndPrefCnt(NULL, 1, NULL, 1, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::KernelGetAddrAndPrefCntV2).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.KernelGetAddrAndPrefCntV2(NULL, 1, NULL, 1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::KernelLaunchWithHandle).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.KernelLaunchWithHandle(NULL, 1, 1, NULL, NULL, NULL, false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CpuKernelLaunchExWithArgs).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.CpuKernelLaunchExWithArgs(NULL, 1, NULL, NULL, 1, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MultipleTaskInfoLaunch).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.MultipleTaskInfoLaunch(NULL, NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BinaryLoad).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BinaryLoad(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, MemCopySyncDriverSelection)
{
    ApiImpl impl;
    auto* runtime = static_cast<Runtime*>(Runtime::Instance());
    const auto originalChip = GlobalContainer::GetRtChipType();
    auto* device = runtime->CurrentContext()->Device_();
    const uint32_t devId = device->Id_();
    uint32_t src = 1U;
    uint32_t dst = 0U;
    for (const auto chip : {CHIP_CLOUD, CHIP_910_B_93}) {
        GlobalContainer::SetRtChipType(chip);
        for (const bool feature18 : {false, true}) {
            SCOPED_TRACE(testing::Message() << "chip=" << chip << ", feature18=" << feature18);
            auto expectDevice = [&](uint32_t expectedId) {
                using mockcpp::any;
                MOCKER(halSupportFeature)
                    .stubs()
                    .with(eq(devId), eq(FEATURE_SVM_MEMCPY_SUPPORT_REGISTER_ADDR))
                    .will(returnValue(feature18));
                MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::MemCopySync)
                    .expects(once())
                    .with(any(), any(), any(), any(), eq(RT_MEMCPY_DEVICE_TO_HOST), eq(true), eq(expectedId))
                    .will(returnValue(RT_ERROR_NONE));
            };
            const uint32_t checks[] = {
                INVALID_CHECK_KIND, WITHOUT_CHECK_KIND, CHECK_MEMORY_PINNED, NOT_CHECK_KIND_BUT_CHECK_PINNED};
            for (const auto check : checks) {
                SCOPED_TRACE(check);
                const bool mbuf = (chip == CHIP_910_B_93) &&
                                  ((check == WITHOUT_CHECK_KIND) || (check == NOT_CHECK_KIND_BUT_CHECK_PINNED));
                expectDevice((mbuf || feature18) ? devId : INVALID_COPY_MODULEID);
                if (check == INVALID_CHECK_KIND) {
                    EXPECT_EQ(rtMemcpy(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEVICE_TO_HOST), ACL_RT_SUCCESS);
                } else {
                    EXPECT_EQ(
                        impl.MemCopySync(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEVICE_TO_HOST, check),
                        RT_ERROR_NONE);
                }
                GlobalMockObject::verify();
            }
            expectDevice(((chip == CHIP_910_B_93) || feature18) ? devId : INVALID_COPY_MODULEID);
            EXPECT_EQ(
                impl.MemCopySyncEx(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEVICE_TO_HOST), RT_ERROR_NONE);
            GlobalMockObject::verify();
            MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChipIsHaveStars).stubs().will(returnValue(true));
            expectDevice(feature18 ? devId : INVALID_COPY_MODULEID);
            EXPECT_EQ(
                impl.MemcpyHostTask(&dst, sizeof(dst), &src, sizeof(src), RT_MEMCPY_DEVICE_TO_HOST, nullptr),
                RT_ERROR_NONE);
            GlobalMockObject::verify();
        }
    }
    GlobalContainer::SetRtChipType(originalChip);
}

TEST_F(ApiTest, testMemcpyHostTaskTest)
{
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemcpyHostTask).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.MemcpyHostTask(NULL, 1, NULL, 1, RT_MEMCPY_DEVICE_TO_HOST_EX, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DvppGroupCreate).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.DvppGroupCreate(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DvppGroupDestory).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.DvppGroupDestory(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::DvppWaitGroupReport).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.DvppWaitGroupReport(NULL, NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetVisibleDeviceIdByLogicDeviceId).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetVisibleDeviceIdByLogicDeviceId(1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CtxGetOverflowAddr).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.CtxGetOverflowAddr(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetDeviceSatStatus(NULL, 1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CleanDeviceSatStatus).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.CleanDeviceSatStatus(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetAllUtilizations).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetAllUtilizations(1, RT_UTIL_TYPE_AICORE, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, testMemAdviseTest)
{
    ApiImplMemQueue memQueue;
    MOCKER(ApiMemQueue::Instance).stubs().will(returnValue(static_cast<ApiMemQueue*>(&memQueue)));
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemAdvise).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.MemAdvise(NULL, 1, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemCopySyncEx).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.MemCopySyncEx(NULL, 1, NULL, 1, RT_MEMCPY_HOST_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemcpyAsyncPtr).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.MemcpyAsyncPtr(NULL, 1, 1, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetDevArgsAddr).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetDevArgsAddr(NULL, NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ReduceAsyncV2).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.ReduceAsyncV2(NULL, NULL, 1, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetDeviceIDs).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetDeviceIDs(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetPhyDeviceInfo).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetPhyDeviceInfo(1, 1, 1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ModelSetSchGroupId).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.ModelSetSchGroupId(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetExceptCallback).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.SetExceptCallback(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetNotifyPhyInfo).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetNotifyPhyInfo(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetMsprofReporterCallback).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.SetMsprofReporterCallback(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetFaultEvent).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetFaultEvent(1, NULL, NULL, 1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(memQueue, &ApiImplMemQueue::MemQueueInitFlowGw).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtMemQueueInitFlowGw(1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, testGetTaskBufferLenTest)
{
    ApiImplMemQueue memQueue;
    MOCKER(ApiMemQueue::Instance).stubs().will(returnValue(static_cast<ApiMemQueue*>(&memQueue)));
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetTaskBufferLen).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.GetTaskBufferLen(HWTS_STATIC_TASK_DESC, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::TaskSqeBuild).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.TaskSqeBuild(NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::FreeKernelBin).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.FreeKernelBin(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ModelCheckArchVersion).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.ModelCheckArchVersion(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BindHostPid).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BindHostPid({});
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::UnbindHostPid).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.UnbindHostPid({});
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::QueryProcessHostPid).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.QueryProcessHostPid(1, NULL, NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetStreamSqLockUnlock).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.SetStreamSqLockUnlock(NULL, false);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamClear).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.StreamClear(NULL, RT_STREAM_STOP);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetTaskAbortCallBack).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.SetTaskAbortCallBack(NULL, NULL, NULL, TaskAbortCallbackType::RT_SET_TASK_ABORT_CALLBACK);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetTaskAbortCallBack).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.SetTaskAbortCallBack(NULL, NULL, NULL, TaskAbortCallbackType::RTS_SET_DEVICE_TASK_ABORT_CALLBACK);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetMemUceInfo).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetMemUceInfo(0, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemUceRepair).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.MemUceRepair(0, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(memQueue, &ApiImplMemQueue::MemQueueReset).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtMemQueueReset(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ResourceClean).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.ResourceClean(0, RT_NOTIFY_ID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::EventDestroySync).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.EventDestroySync(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::NotifyReset).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.NotifyReset(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamTaskAbort).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.StreamTaskAbort(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamRecover).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.StreamRecover(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamTaskClean).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.StreamTaskClean(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, testBuffAllocTest)
{
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BuffAlloc).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.BuffAlloc(1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BuffConfirm).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BuffConfirm(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BuffFree).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BuffFree(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, testBinaryGetFunctionTest)
{
    ApiImpl impl;
    ApiDecorator apiDec(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BinaryGetFunction).stubs().will(returnValue(RT_ERROR_NONE));
    auto error = apiDec.BinaryGetFunction(NULL, 1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Program* prog;
    error = apiDec.MetadataRegister(prog, "test");
    EXPECT_EQ(error, RT_ERROR_METADATA);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::BinaryUnLoad).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.BinaryUnLoad(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::LaunchKernel).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.LaunchKernel(NULL, 1, NULL, NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::AicpuInfoLoad).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.AicpuInfoLoad(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::NopTask).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.NopTask(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::StreamSetMode).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.StreamSetMode(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetAvailStreamNum).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetAvailStreamNum(1, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetAvailEventNum).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.GetAvailEventNum(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::EventCreateEx).stubs().will(returnValue(RT_ERROR_NONE));
    error = apiDec.EventCreateEx(NULL, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, TEST_RT_DEV_SETLIMIT)
{
    int32_t device = 0;
    rtLimitType_t type = RT_LIMIT_TYPE_LOW_POWER_TIMEOUT;
    uint32_t value = 0;
    rtError_t error = RT_ERROR_NONE;
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetDevice(&device);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRetain(device);

    error = rtDeviceSetLimit(device, type, value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->PrimaryContextRelease(device);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, TEST_MODEL_LOAD_COMPLETE_SINK)
{
    rtError_t error = RT_ERROR_NONE;
    rtModel_t model;
    rtStream_t stream;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, TEST_MODEL_LOAD_COMPLETE_MODEL_MORE_THEN_1)
{
    rtError_t error = RT_ERROR_NONE;
    rtModel_t model;
    rtModel_t model2;
    rtStream_t stream;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model2, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, TEST_MODEL_LOAD_COMPLETE_FAIL)
{
    rtError_t error = RT_ERROR_NONE;
    rtModel_t model;
    rtStream_t stream;
    Engine* engine = new AsyncHwtsEngine(NULL);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(engine, &Engine::SubmitTask).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtModelLoadComplete(model);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream);
    EXPECT_NE(error, RT_ERROR_NONE); // synchonize fail

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_NE(error, RT_ERROR_NONE); // stream bind err

    delete engine;
    GlobalMockObject::verify();
}

TEST_F(ApiTest, TEST_MODEL_LOAD_COMPLETE)
{
    rtError_t error = RT_ERROR_NONE;
    rtModel_t model;
    rtStream_t stream;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, test_get_fault_event)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t type = rtInstance->chipType_;
    uint32_t eventCount;
    rtDmsEventFilter filter;
    rtDmsFaultEvent dmsEvent;
    MOCKER(halGetFaultEvent).stubs().will(returnValue(DRV_ERROR_NONE));
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtGetFaultEvent(0, &filter, &dmsEvent, sizeof(rtDmsFaultEvent), &eventCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtInstance->SetChipType(type);
    GlobalContainer::SetRtChipType(type);
}

TEST_F(ApiTest, TaskFailCallBackManager_Notify)
{
    rtExceptionInfo_t exceptionInfo = {0};
    TaskFailCallBackReg(
        "test", RtPtrToPtr<void*>(StubTaskFailCallback), nullptr,
        TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE);
    TaskFailCallBackNotify(&exceptionInfo);
    EXPECT_EQ(g_exception_device_id, 0);
}

TEST_F(ApiTest, TaskFailCallBackManager_NotifyException)
{
    rtExceptionInfo_t exceptionInfo = {0};
    TaskFailCallBackReg(
        "test", RtPtrToPtr<void*>(StubTaskFailCallback), nullptr,
        TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Device* dev = rtInstance->GetDevice(0, 0);
    auto& exceptionRegMap = dev->GetExceptionRegMap();

    // taskId和streamId作为key值不匹配，从Map中未获取到数据
    std::pair<uint32_t, uint32_t> invalidKey = {0, 1};
    exceptionRegMap[invalidKey] = {};
    TaskFailCallBackNotify(&exceptionInfo);
    EXPECT_EQ(g_exception_device_id, 0);

    std::pair<uint32_t, uint32_t> key = {0, 0};
    rtExceptionErrRegInfo_t regInfo = {0};
    regInfo.coreId = 1;
    exceptionRegMap[key].push_back(regInfo);
    TaskFailCallBackNotify(&exceptionInfo);
    EXPECT_EQ(g_exception_device_id, 0);
}

TEST_F(ApiTest, TaskFailCallbackMultipleRegisterAndLegacyCoexist)
{
    TaskFailCallBackManager manager;
    g_taskFailCallbackACount = 0U;
    g_taskFailCallbackBCount = 0U;
    rtExceptionInfo_t exceptionInfo = {};
    void* const callbackA = RtPtrToPtr<void*>(TaskFailCallbackA);
    void* const callbackB = RtPtrToPtr<void*>(TaskFailCallbackB);
    const std::string regNameA = MakeTaskFailCallbackRegName(TASK_FAIL_CALLBACK_TEST_MODULE, callbackA);
    const std::string regNameB = MakeTaskFailCallbackRegName(TASK_FAIL_CALLBACK_TEST_MODULE, callbackB);

    EXPECT_EQ(
        manager.RegTaskFailCallback(
            TASK_FAIL_CALLBACK_TEST_MODULE, callbackB, nullptr,
            TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    EXPECT_EQ(
        manager.RegTaskFailCallback(
            regNameA.c_str(), callbackA, nullptr, TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    EXPECT_EQ(
        manager.RegTaskFailCallback(
            regNameB.c_str(), callbackB, nullptr, TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    EXPECT_EQ(
        manager.RegTaskFailCallback(
            regNameA.c_str(), callbackA, nullptr, TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);

    manager.Notify(&exceptionInfo);
    EXPECT_EQ(g_taskFailCallbackACount.load(), 1U);
    EXPECT_EQ(g_taskFailCallbackBCount.load(), 2U);

    EXPECT_EQ(
        manager.RegTaskFailCallback(
            regNameA.c_str(), nullptr, nullptr, TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    manager.Notify(&exceptionInfo);
    EXPECT_EQ(g_taskFailCallbackACount.load(), 1U);
    EXPECT_EQ(g_taskFailCallbackBCount.load(), 4U);

    EXPECT_EQ(
        manager.RegTaskFailCallback(
            TASK_FAIL_CALLBACK_TEST_MODULE, nullptr, nullptr,
            TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    EXPECT_EQ(
        manager.RegTaskFailCallback(
            TASK_FAIL_CALLBACK_TEST_MODULE, nullptr, nullptr,
            TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
    manager.Notify(&exceptionInfo);
    EXPECT_EQ(g_taskFailCallbackACount.load(), 1U);
    EXPECT_EQ(g_taskFailCallbackBCount.load(), 5U);

    EXPECT_EQ(
        manager.RegTaskFailCallback(
            regNameB.c_str(), nullptr, nullptr, TaskFailCallbackType::RT_REG_TASK_FAIL_CALLBACK_BY_MODULE),
        RT_ERROR_NONE);
}

TEST_F(ApiTest, stub_acl_interfaces)
{
    rtError_t error;
    error = rtSetStreamSqLock(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtSetStreamSqUnlock(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtEndGraph(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtEndGraphEx(NULL, NULL, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelExit(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelExecutorSet(NULL, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtModelAbort(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsModelAbort(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, StreamGetMode_test)
{
    rtError_t error;

    ApiImpl impl;
    ApiDecorator api(&impl);

    uint64_t model = 0;
    error = api.StreamGetMode((cce::runtime::Stream*)stream_, &model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_with_vector_core_or_other_flags)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_VECTOR_CORE_USE | RT_STREAM_PERSISTENT | RT_STREAM_AICPU);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, stream_with_mc2_or_other_flags)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_CP_PROCESS_USE | RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, stream_with_flag_vector_core_ok)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_VECTOR_CORE_USE);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, stream_with_flag_mc2)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    error = rtStreamCreateWithFlags(&stream, 0, (RT_STREAM_ACSQ_LOCK | RT_STREAM_CP_PROCESS_USE));
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_CP_PROCESS_USE);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_ACSQ_LOCK);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream, 0, (RT_STREAM_CP_PROCESS_USE | RT_STREAM_FORCE_COPY));
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, stream_with_flag_external)
{
    rtError_t error;
    rtStream_t stream;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t originType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtStreamCreateWithFlagsExternal(&stream, 5, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
}

TEST_F(ApiTest, stream_with_flag_api_fast)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreateWithFlags(&stream, 0, (0x200 | 0x400));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_with_flag_api)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event = NULL;

    error = rtStreamCreateWithFlags(&stream, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventReset(event, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_wait_event_null)
{
    rtError_t error;
    error = rtStreamWaitEvent(stream_, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtEventDestroySyncFailureRestoresHandle)
{
    rtEvent_t event = nullptr;
    rtError_t error = rtEventCreate(&event);
    ASSERT_EQ(error, RT_ERROR_NONE);
    Event* eventObj = rt_ut::UnwrapOrNull<Event>(event);
    ASSERT_NE(eventObj, nullptr);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    const rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    ASSERT_NE(curCtx, nullptr);
    Device* const dev = curCtx->Device_();
    ASSERT_NE(dev, nullptr);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));
    MOCKER_CPP(&Event::WaitForBusy).stubs().will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));

    error = rtEventDestroySync(event);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_SYNC_TIMEOUT);
    Event* validatedEvent = nullptr;
    EXPECT_EQ(GetValidatedObject<Event>(event, validatedEvent), RT_ERROR_NONE);
    EXPECT_EQ(validatedEvent, eventObj);

    GlobalMockObject::verify();
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_wait_event_default_stream)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(NULL, event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_wait_event_and_sync)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;
    uint32_t event_id = 0;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetEventID(event, &event_id);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(stream_, event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_wait_event_and_sync_02)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;
    uint32_t event_id = 0;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetEventID(event, &event_id);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(stream_, event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronizeWithTimeout(stream_, 3);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_sync)
{
    rtError_t error;
    rtEvent_t event;
    uint32_t event_id = 0;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetEventID(event, &event_id);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(stream_, event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TsStreamFailureMode old = (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->GetCtxMode();
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetCtxMode(STOP_ON_FAILURE);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Device_()->SetIsRingbufferGetErr(true);
    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (rt_ut::UnwrapOrNull<Stream>(stream_))->Device_()->SetIsRingbufferGetErr(false);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetCtxMode(old);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_switch_adc)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtStreamSwitchEx(NULL, RT_EQUAL, NULL, NULL, NULL, RT_SWITCH_INT32);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    rtStream_t falseStream;
    error = rtStreamCreate(&falseStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsSwitchStream(NULL, RT_EQUAL, NULL, RT_SWITCH_INT32, NULL, falseStream, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID); // falseStream not null

    error = rtsSwitchStream(NULL, RT_EQUAL, NULL, RT_SWITCH_INT32, NULL, NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, stream_state_callback_reg)
{
    rtError_t error;
    char* regName = "lltruntime";
    error = rtRegStreamStateCallback(regName, RegStreamStateCallbackFunc);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ApiImpl impl;
    ApiDecorator api(&impl);
    error = rtRegStreamStateCallback("lltruntimeV2", RegStreamStateCallbackFunc);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_state_callback_reg_null)
{
    rtError_t error = rtRegStreamStateCallback("lltruntime", NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_state_callback_reg_notify)
{
    rtError_t error = rtRegStreamStateCallback("test", RegStreamStateCallbackFunc);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStream_t stream;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    error = rtRegStreamStateCallback("test", nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_reset_event_stream_null)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamWaitEvent(nullptr, event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventReset(event, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, stream_reset_event_and_sync)
{
    rtError_t error;
    rtStream_t stream;
    rtEvent_t event;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventReset(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_queuy)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;

    error = rtStreamCreate(&stream, 0);
    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::StreamQuery).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtStreamQuery(stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    int32_t id;
    error = rtGetStreamId(stream, &id);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    uint32_t mstr_count;
    uint32_t mtsk_count;
    ApiImpl impl;
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetMaxStreamAndTask).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtGetMaxStreamAndTask(1, &mstr_count, &mstr_count);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_get_priority)
{
    rtError_t error;
    rtStream_t stream;
    uint32_t priority = 0;

    error = rtStreamCreateWithFlags(&stream, 5, RT_STREAM_FORBIDDEN_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamGetPriority(stream, &priority);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(priority, 5);

    error = rtStreamGetPriority(nullptr, &priority);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamGetPriority(stream, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_get_flags)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    uint32_t flags = 0;

    error = rtStreamCreateWithFlags(&stream, 1, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamGetFlags(stream, &flags);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(flags, RT_STREAM_PERSISTENT);

    error = rtStreamGetFlags(nullptr, &flags);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamGetFlags(stream, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, stream_create_and_destroy_01)
{
    rtError_t error;

    Api* api_ = ((Runtime*)Runtime::Instance())->api_;
    ((Runtime*)Runtime::Instance())->api_ = NULL;

    error = rtStreamCreate(NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->api_ = api_;
}

TEST_F(ApiTest, start5612spmpool)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = rtInstance->GetSocVersion();
    Runtime::Instance()->SetSocVersion("Ascend031");
    int64_t hardwareVersion = CHIP_ASCEND_031 << 8;
    driver_ = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    MOCKER_CPP_VIRTUAL(driver_, &Driver::GetDevInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halGetDeviceInfo)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&hardwareVersion, sizeof(hardwareVersion)))
        .will(returnValue(RT_ERROR_NONE));
    RawDevice* device = new RawDevice(1);
    error = device->Init();
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream = new Stream(device, 0);
    EXPECT_NE(stream, nullptr);
    device->primaryStream_ = stream;
    device->GetPendingNum();
    delete (device);
    rtInstance->SetSocVersion(socVersion);
}

TEST_F(ApiTest, sq_lock_unlock_test)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_AS31XM1);
    GlobalContainer::SetRtChipType(CHIP_AS31XM1);
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetStreamSqLock(stream);
    error = rtSetStreamSqUnlock(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
}

TEST_F(ApiTest, set_taskFail_callback)
{
    rtError_t error;

    error = rtSetTaskFailCallback(taskFailCallback);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetTaskFailCallback(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, set_ipc_open_notify_adc)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtIpcOpenNotify(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
}

TEST_F(ApiTest, set_ipc_notify_name_adc)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtIpcSetNotifyName(NULL, NULL, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
}

TEST_F(ApiTest, set_device_repeat)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtChipType_t chipTypeOri = rtInstance->GetChipType();

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDevice(-1);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipTypeOri);
}

TEST_F(ApiTest, set_default_device_id_valid)
{
    rtError_t error = RT_ERROR_NONE;
    error = rtSetDefaultDeviceId(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_EQ(rtInstance->defaultDeviceId_, 0);
    EXPECT_EQ(rtInstance->hasSetDefaultDevId_, true);
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, set_default_device_id)
{
    rtError_t error = RT_ERROR_NONE;
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_EQ(rtInstance->defaultDeviceId_, 0xFFFFFFFF);
    EXPECT_EQ(rtInstance->hasSetDefaultDevId_, false);
}

TEST_F(ApiTest, set_default_device_id_invalid)
{
    rtError_t error = RT_ERROR_NONE;
    error = rtSetDefaultDeviceId(1000);
    EXPECT_NE(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_EQ(rtInstance->defaultDeviceId_, 0xFFFFFFFF);
    EXPECT_EQ(rtInstance->hasSetDefaultDevId_, false);
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, send_task_fail)
{
    rtError_t error;
    rtEvent_t event;
    uint32_t event_id = 0;

    error = rtEventCreate(&event);
    EXPECT_EQ(error, RT_ERROR_NONE);

    TsStreamFailureMode old = (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->GetCtxMode();
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetCtxMode(STOP_ON_FAILURE);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetFailureError(TS_ERROR_AIVEC_OVERFLOW);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->failureMode_.Set(ABORT_ON_FAILURE);
    error = rtEventRecord(event, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->failureMode_.Set(CONTINUE_ON_FAILURE);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetFailureError(0);
    (rt_ut::UnwrapOrNull<Stream>(stream_))->Context_()->SetCtxMode(old);

    error = rtEventDestroy(event);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, runtime_stream_create_test)
{
    int32_t devId = 0;
    rtError_t error;
    rtContext_t ctx;
    rtStream_t stream;

    MOCKER(Api::Instance).stubs().will(returnValue((Api*)NULL));

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiTest, runtime_memcpy_Async_test)
{
    rtError_t error;
    void* hostPtr = (void*)0x41;
    void* devPtr = (void*)0x42;
    uint64_t count = 64 * 1024 * 1024 + 1;

    error = rtMemcpyAsync(devPtr, count, hostPtr, count, RT_MEMCPY_DEVICE_TO_DEVICE, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtStreamWaitEventWithTimeout)
{
    rtError_t error;
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(CHIP_ASCEND_031);
    GlobalContainer::SetRtChipType(CHIP_ASCEND_031);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(CHIP_AS31XM1);
    GlobalContainer::SetRtChipType(CHIP_AS31XM1);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
}

TEST_F(ApiTest, rtStreamTaskClean_02)
{
    rtError_t error = RT_ERROR_NONE;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtChipType_t originType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stm = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stm);
    stm->SetBindFlag(true);
    error = rtStreamTaskClean(reinterpret_cast<rtStream_t>(stm->GetInnerHandle()));
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);
    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
    delete stm;
    delete device;
}

TEST_F(ApiTest, rtStreamSynchronizeWithTimeout)
{
    rtError_t error;

    rtStream_t stream;
    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var_t = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER_CPP_VIRTUAL(stream_var_t, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    error = rtStreamSynchronizeWithTimeout(stream, 100);
    EXPECT_NE(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtStreamSynchronize_ctx_switch)
{
    rtError_t error;
    rtStream_t stream;
    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtContext_t oldCtx;
    rtCtxGetCurrent(&oldCtx);
    rtContext_t ctx;
    rtCtxCreate(&ctx, 0, 1);
    Stream* stream_var_t = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER_CPP_VIRTUAL(stream_var_t, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));
    error = rtStreamSynchronize(stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_NE(error, RT_ERROR_NONE); // contxt != curCtx err

    (void)rtCtxDestroy(ctx);
    rtCtxSetCurrent(oldCtx);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtStreamSynchronize)
{
    rtError_t error;

    rtStream_t stream;
    error = rtStreamCreate(&stream, 5);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stream_var_t = rt_ut::UnwrapOrNull<Stream>(stream);
    MOCKER_CPP_VIRTUAL(stream_var_t, &Stream::Synchronize).stubs().will(returnValue(RT_ERROR_END_OF_SEQUENCE));

    error = rtStreamSynchronize(stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtStreamSetModeTest_chipAbnorm)
{
    rtError_t error;
    void* stm = nullptr;
    error = rtStreamSetMode(stm, 1);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtStreamAbort_02)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ts_ctrl_msg_body_t ack;
    ack.u.query_task_ack_info.status = 3;
    size_t count;
    count = sizeof(ts_ctrl_msg_body_t);
    MOCKER(halTsdrvCtl)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP((void*)&ack, sizeof(ack)),
            outBoundP(&count, sizeof(count)))
        .will(returnValue(DRV_ERROR_NONE));

    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP(&StreamSqCqManage::UpdateStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtStreamAbort(stream);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

// normal case
TEST_F(ApiTest, rtStreamAbort_00)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ts_ctrl_msg_body_t ack;
    ack.u.query_task_ack_info.status = 3;
    size_t count;
    count = sizeof(ts_ctrl_msg_body_t);
    MOCKER(halTsdrvCtl)
        .stubs()
        .with(
            mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP((void*)&ack, sizeof(ack)),
            outBoundP(&count, sizeof(count)))
        .will(returnValue(DRV_ERROR_NONE));

    MOCKER_CPP(&Context::IsStreamAbortSupported).stubs().will(returnValue(true));

    MOCKER(halSqCqFree).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER(halSqCqAllocate).stubs().will(returnValue(DRV_ERROR_NONE));
    MOCKER_CPP(&StreamSqCqManage::UpdateStreamSqCq).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtStreamAbort(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsStreamStop)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t cqid;
    uint32_t logicCqid;
    rtStreamGetCqid(stream, &cqid, &logicCqid);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtsStreamStop(stream);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsSetTaskFailCallback_001)
{
    rtError_t error;
    char* regName = "lltruntime";
    error = rtsSetTaskFailCallback(regName, &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetTaskFailCallback(regName, &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsSetTaskFailCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetTaskFailCallback(nullptr, &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    char* regName1 = "struntime-rts";
    error = rtsSetTaskFailCallback(regName1, &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsSetTaskFailCallback_002)
{
    rtError_t error;

    error = rtsSetTaskFailCallback("_DEFAULT_MODEL_NAME_", &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetTaskFailCallback("_DEFAULT_MODEL_NAME_", nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsSetTaskFailCallback_003)
{
    rtError_t error;
    char* regName = "lltruntime-fake";
    error = rtsSetTaskFailCallbackFake(regName, &stubRtsTaskFailCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsSetDeviceTaskAbortCallback_001)
{
    rtError_t error;
    char* regName = "HCCL";
    error = rtsSetDeviceTaskAbortCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetDeviceTaskAbortCallback(regName, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetDeviceTaskAbortCallback(regName, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsSetDeviceTaskAbortCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetDeviceTaskAbortCallback(regName, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSetDeviceTaskAbortCallback(nullptr, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsSetDeviceTaskAbortCallback_003)
{
    rtError_t error;
    char* regName = "HCCL-fake";
    error = rtsSetDeviceTaskAbortCallbackFake(regName, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsSetDeviceTaskAbortCallback_004)
{
    rtError_t error;
    char* regName = "task-abort";
    error = rtsSetDeviceTaskAbortCallback(regName, &stubRtsDeviceTaskAbortCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtInstance->TaskAbortCallBack(0, RT_DEVICE_ABORT_PRE, 1000);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsSetDefaultDeviceId_01)
{
    rtError_t error = RT_ERROR_NONE;
    error = rtsSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    EXPECT_EQ(rtInstance->defaultDeviceId_, 0xFFFFFFFF);
    EXPECT_EQ(rtInstance->hasSetDefaultDevId_, false);
}

TEST_F(ApiTest, rtsRegStreamStateCallback_001)
{
    rtError_t error;
    char* regName = "streamstate";
    error = rtsRegStreamStateCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegStreamStateCallback(regName, &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegStreamStateCallback(regName, &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsRegStreamStateCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegStreamStateCallback(nullptr, &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    char* regName1 = "streamstate-rts";
    error = rtsRegStreamStateCallback(regName1, &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsRegStreamStateCallback_002)
{
    rtError_t error = rtsRegStreamStateCallback("lltruntime", nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsRegStreamStateCallback_003)
{
    rtError_t error = rtsRegStreamStateCallback("test", &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtStream_t stream;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);
    error = rtsRegStreamStateCallback("test", nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

rtError_t rtsRegStreamStateCallbackFake(const char_t* regName, rtsStreamStateCallback callback, void* args)
{
    Api* const apiInstance = Api::Instance();
    const rtError_t error = apiInstance->RegStreamStateCallback(
        regName, RtPtrToPtr<void*>(callback), args, StreamStateCallback::STREAM_CALLBACK_TYPE_MAX);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

TEST_F(ApiTest, rtsRegStreamStateCallback_004)
{
    rtError_t error;
    char* regName = "streamstate-fake";
    error = rtsRegStreamStateCallbackFake(regName, &stubRtsStreamStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsRegDeviceStateCallback_001)
{
    rtError_t error;
    char* regName = "test_001";
    error = rtsRegDeviceStateCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegDeviceStateCallback(regName, &stubRtsDeviceStateCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegDeviceStateCallback(nullptr, &stubRtsDeviceStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsRegDeviceStateCallback(regName, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    char* regName2 = "test_002";
    error = rtsRegDeviceStateCallback(regName2, &stubRtsDeviceStateCallback, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsRegDeviceStateCallback(regName2, &stubRtsDeviceStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

rtError_t rtsRegDeviceStateCallbackFake(const char_t* regName, rtsDeviceStateCallback callback, void* args)
{
    Api* const apiInstance = Api::Instance();
    const rtError_t error = apiInstance->RegDeviceStateCallback(
        regName, RtPtrToPtr<void*>(callback), args, DeviceStateCallback::DEVICE_CALLBACK_TYPE_MAX, DEV_CB_POS_END);
    ERROR_RETURN_WITH_EXT_ERRCODE(error);
    return ACL_RT_SUCCESS;
}

TEST_F(ApiTest, rtsRegDeviceStateCallback_002)
{
    rtError_t error;
    char* regName = "devstate-fake";
    error = rtsRegDeviceStateCallbackFake(regName, &stubRtsDeviceStateCallback, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsRegDeviceStateCallback_003)
{
    ResetAllDeviceStateV2();
    DeviceStateCallbackManager::Instance().Notify(0, false, DEV_CB_POS_BACK, RT_DEVICE_STATE_RESET_POST);
    DeviceStateCallbackManager::Instance().Notify(1, true, DEV_CB_POS_BACK, RT_DEVICE_STATE_SET_POST);
    EXPECT_EQ(g_rtsDeviceStateCallback[0], RT_DEVICE_STATE_RESET_POST);
    EXPECT_EQ(g_rtsDeviceStateCallback[1], RT_DEVICE_STATE_SET_POST);
}

TEST_F(ApiTest, rtsProfTrace_005)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    int32_t length = 18;
    uint8_t data[length] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    error = rtsProfTrace(&data, length, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsProfTrace_006)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_FORBIDDEN_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    int32_t length = 18;
    uint8_t data[length] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    error = rtsProfTrace(&data, length, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsProfTrace_007)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RawDevice* stubDevice = new RawDevice(0);
    stubDevice->Init();

    MOCKER(ProfilerTraceExTaskInit).stubs().will(invoke(ProfilerTraceExTaskInitStub));

    int32_t length = 18;
    uint8_t data[length] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    error = rtsProfTrace(&data, length, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete stubDevice;
}

TEST_F(ApiTest, rtsPersistentTaskClean_001)
{
    rtError_t error = RT_ERROR_NONE;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    rtChipType_t originType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    RawDevice* device = new RawDevice(0);
    device->Init();
    Stream* stm = new Stream(device, 0);
    InitEmbeddedInnerHandle<Stream>(stm);
    stm->SetBindFlag(true);
    error = rtsPersistentTaskClean(reinterpret_cast<rtStream_t>(stm->GetInnerHandle()));
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);
    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
    delete stm;
    delete device;
}

TEST_F(ApiTest, rtsMemReserveAddress)
{
    rtError_t error;
    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_FIRST;

    error = rtsMemReserveAddress(nullptr, 10, policy, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    void* virPtr = nullptr;
    error = rtsMemReserveAddress(&virPtr, 0, policy, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMemReserveAddress_01)
{
    rtError_t error;

    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_ONLY;

    void* virPtr = nullptr;

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemAddressReserve).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMemReserveAddress_02)
{
    rtError_t error;
    void* virPtr = (void*)100;
    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_ONLY;

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    virPtr = (void*)100;
    MOCKER(halMemAddressReserve).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemFreeAddress(&virPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    virPtr = (void*)100;
    MOCKER(halMemAddressReserve).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtsMemReserveAddress_03)
{
    // rtMallocConfig_t cfg
    // rtMallocConfig_t cfg
    rtError_t error;
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // memType
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_ONLY_P2P;
    void* virPtr = nullptr;

    error = rtsMemReserveAddress(&virPtr, 100, policy, nullptr, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsMemMap)
{
    rtError_t error;

    void* virptr = (void*)10;
    rtMemHandle handVal;

    error = rtsMemMap(virptr, 100, 0, handVal, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemUnmap(virptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemMap(virptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemMap(nullptr, 10, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemUnmap(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMemMap_01)
{
    rtError_t error;

    void* virptr = (void*)10;
    rtMemHandle handVal;

    MOCKER(halMemMap).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsMemMap(virptr, 100, 0, handVal, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemUnmap(virptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMemMap_02)
{
    rtError_t error;

    void* virptr = (void*)10;
    rtMemHandle handVal;

    GlobalMockObject::verify();
    MOCKER(halMemMap).stubs().will(returnValue(DRV_ERROR_NOT_SUPPORT));

    error = rtsMemMap(virptr, 100, 0, handVal, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtsMemUnmap(virptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMemMallocPhysical)
{
    rtError_t error;
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[2];
    // 默认参数
    // policy
    // moduleId
    attrs[1].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[1].value.moduleId = DEFAULT_MODULEID;
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_FIRST;

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 0, policy, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemFreePhysical(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemMallocPhysical(nullptr, 0, policy, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsMemMallocPhysical_01)
{
    rtError_t error;
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[2];
    // 默认参数
    // policy
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;
    // deviceId
    attrs[1].attr = RT_MEM_MALLOC_ATTR_DEVICE_ID;
    attrs[1].value.deviceId = 0;
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_HUGE_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH);

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreePhysical(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemMallocPhysical(nullptr, 0, policy, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsMemMallocPhysical_02)
{
    rtError_t error;
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // policy
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_NORMAL_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH);

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreePhysical(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemMallocPhysical(handle, 100, policy, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemCreate).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtsMemMallocPhysical(handle, 100, policy, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    MOCKER(halMemCreate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsMemMallocPhysical(handle, 100, policy, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    GlobalMockObject::verify();
    MOCKER(halMemCreate).stubs().will(invoke(HalMemCreateRecordMemType));

    rtDrvMemHandle drvHandle = nullptr;
    rtDrvMemProp_t prop = {};
    prop.mem_type = MEM_HBM_TYPE;
    error = rtMallocPhysical(&drvHandle, 100, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_halMemCreateMemType, static_cast<uint32_t>(MEM_DDR_TYPE));

    prop.mem_type = MEM_P2P_HBM_TYPE;
    error = rtMallocPhysical(&drvHandle, 100, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(g_halMemCreateMemType, static_cast<uint32_t>(MEM_P2P_DDR_TYPE));

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
}

TEST_F(ApiTest, rtsMemMallocPhysical_03)
{
    rtError_t error;
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_NORMAL_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t originType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemFreePhysical(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
}

TEST_F(ApiTest, rtsMemMallocPhysical_04)
{
    rtError_t error;
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[2];
    // 默认参数
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;
    // error
    attrs[1].attr = RT_MEM_MALLOC_ATTR_MAX;
    // attrsNum
    rtMallocConfig_t cfg;
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);

    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_NORMAL_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH);

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsMemMallocPhysical_05)
{
    rtError_t error;
    rtMallocConfig_t cfg;
    cfg.attrs = nullptr;
    cfg.numAttrs = 1;

    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_NORMAL_ONLY | RT_MEM_TYPE_HIGH_BAND_WIDTH);

    rtMemHandle handVal;
    rtMemHandle* handle = &handVal;

    error = rtsMemMallocPhysical(handle, 100, policy, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

/* new memory api ut */
TEST_F(ApiTest, rtsMalloc_01)
{
    // rtMallocConfig_t cfg is nullptr
    rtError_t error;
    void* devPtr;
    rtMallocConfig_t* p = nullptr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, p);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMalloc_02)
{
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMalloc_03)
{
    // rtMallocConfig_t cfg  advise == RT_MEM_ADVISE_CACHED
    rtMallocAttribute_t attrs[1];
    // 默认参数

    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;

    rtMallocPolicy policy = RT_MEM_MALLOC_HUGE_FIRST;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_CACHED, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // advise == RT_MEMORY_TS

    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_TS, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // advise == RT_MEMORY_NONE, policy = RT_MEMROY_POLICY_HUGE_ONLY
    // enumerate policy
    for (uint32_t i = 0; i < 6; ++i) {
        error = rtsMalloc(&devPtr, 60, static_cast<rtMallocPolicy>(i), RT_MEM_ADVISE_NONE, &cfg);
        if (i < 3) {
            EXPECT_EQ(error, RT_ERROR_NONE);
            error = rtsFree(devPtr);
            EXPECT_EQ(error, RT_ERROR_NONE);
        } else { // device memory do not support p2p memory
            EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        }
    }
}

TEST_F(ApiTest, rtsMalloc_04)
{
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // for dvpp
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    rtMallocPolicy policy = RT_MEM_ACCESS_USER_SPACE_READONLY;
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_DVPP, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // policy not in  rtMallocPolicy use default
    policy = static_cast<rtMallocPolicy>(0xFF);
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_DVPP, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    // invalid attr RT_MEM_MALLOC_ATTR_MAX
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MAX;
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_DVPP, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMalloc_05)
{
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数

    // memType
    rtMallocPolicy policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_HUGE_FIRST | 0x100);
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_RSV;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_NONE, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    policy = static_cast<rtMallocPolicy>(RT_MEM_MALLOC_HUGE_FIRST | 0x1000);
    attrs[0].attr = RT_MEM_MALLOC_ATTR_DEVICE_ID;
    attrs[0].value.deviceId = 0;
    error = rtsMalloc(&devPtr, 60, policy, RT_MEM_ADVISE_NONE, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMalloc_06)
{
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_DEVICE_ID;
    attrs[0].value.moduleId = 0x5AU;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsMalloc_07)
{
    // rtMallocConfig_t cfg
    rtMallocAttribute_t attrs[1];
    // 默认参数
    // moduleId
    attrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attrs[0].value.moduleId = DEFAULT_MODULEID;

    rtMallocConfig_t cfg = {};
    cfg.attrs = attrs;
    cfg.numAttrs = sizeof(attrs) / sizeof(rtMallocAttribute_t);
    rtError_t error;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t ori_chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_LHISI);
    GlobalContainer::SetRtChipType(CHIP_LHISI);
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_CACHED, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(ori_chipType);
    GlobalContainer::SetRtChipType(ori_chipType);
}

TEST_F(ApiTest, label_api)
{
    rtError_t error;
    rtLabel_t label;
    rtStream_t stream;
    const char* name = "label";
    uint32_t value = 0;

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelCreate(NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtLabelCreateV2(&label, model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rt_ut::UnwrapOrNull<Label>(label)->SetLabelDevAddr(NULL);

    error = rtLabelSet(label, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelGoto(label, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, kernel_launch)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    void* stubFunc;
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelLaunch(&error, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, NULL, 0, NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 0, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetFunctionByName("foo", &stubFunc);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(stubFunc, (void*)&function);

    error = rtGetFunctionByName("fooooo", &stubFunc);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtGetFunctionByName(NULL, &stubFunc);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_launch_cloud)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtChipType_t chipType = rtInstance->GetChipType();

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_launch_fusion_not_mini)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtChipType_t chipType = rtInstance->GetChipType();

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtKernelFusionStart(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelFusionEnd(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    rtDevBinaryUnRegister(binHdl);
}

// changed
TEST_F(ApiTest, kernel_launch_l2_preload_mem_unaligned)
{
    rtError_t error;
    rtL2Ctrl_t ctrl;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    memset_s(&ctrl, sizeof(rtSmDesc_t), 0, sizeof(rtSmDesc_t));

    ctrl.size = 0;

    for (uint32_t i = 0; i < 8; i++) {
        ctrl.data[i].L2_mirror_addr = 0x40 * i;
    }
    ctrl.data[2].L2_mirror_addr = 0x41;
    ctrl.size = 128;
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), &ctrl, stream_);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_trans_arg)
{
    rtError_t error;
    void* arg = NULL;
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelConfigTransArg(NULL, 128, 0, &arg);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelConfigTransArg(&error, 128, 0, &arg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_trans_arg_cmodel)
{
    rtError_t error;
    void* arg = NULL;
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelConfigTransArg(NULL, 128, 0, &arg);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelConfigTransArg(&error, 128, 0, &arg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* args[] = {arg, NULL, NULL};
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_launch_with_default_stream)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, host_malloc_rejects_size_alignment_overflow)
{
    auto* const drv = static_cast<NpuDriver*>(Runtime::Instance()->CurrentContext()->Device_()->Driver_());
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc).expects(never());
    rtMallocAttribute_t attr = {};
    attr.attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    attr.value.moduleId = DEFAULT_MODULEID;
    rtMallocConfig_t cfg = {&attr, 1U};
    const uint64_t sizes[] = {UINT64_MAX - 30U, UINT64_MAX - 1U, UINT64_MAX};

    for (const uint64_t size : sizes) {
        SCOPED_TRACE(size);
        void* hostPtr = nullptr;
        EXPECT_EQ(rtMallocHost(&hostPtr, size, DEFAULT_MODULEID), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(hostPtr, nullptr);
        EXPECT_EQ(rtsMallocHost(&hostPtr, size, nullptr), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(hostPtr, nullptr);
        EXPECT_EQ(rtsMallocHost(&hostPtr, size, &cfg), ACL_ERROR_RT_PARAM_INVALID);
        EXPECT_EQ(hostPtr, nullptr);
    }
}

TEST_F(ApiTest, host_malloc_preserves_maximum_aligned_size)
{
    auto* const drv = static_cast<NpuDriver*>(Runtime::Instance()->CurrentContext()->Device_()->Driver_());
    const uint64_t size = UINT64_MAX - 31U;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc)
        .expects(exactly(2))
        .with(mockcpp::any(), eq(size))
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    int storage = 0;
    void* hostPtr = &storage;
    EXPECT_EQ(rtMallocHost(&hostPtr, size, DEFAULT_MODULEID), ACL_ERROR_RT_MEMORY_ALLOCATION);
    EXPECT_EQ(hostPtr, &storage);
    EXPECT_EQ(rtsMallocHost(&hostPtr, size, nullptr), ACL_ERROR_RT_MEMORY_ALLOCATION);
    EXPECT_EQ(hostPtr, &storage);
}

TEST_F(ApiTest, host_malloc_preserves_normal_size_alignment)
{
    auto* const drv = static_cast<NpuDriver*>(Runtime::Instance()->CurrentContext()->Device_()->Driver_());
    int storage = 0;
    void* allocatedPtr = &storage;
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc)
        .expects(exactly(6))
        .with(outBoundP(&allocatedPtr, sizeof(allocatedPtr)), eq(uint64_t{32U}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc)
        .expects(exactly(2))
        .with(outBoundP(&allocatedPtr, sizeof(allocatedPtr)), eq(uint64_t{64U}))
        .will(returnValue(RT_ERROR_NONE));
    const uint64_t sizes[] = {1U, 31U, 32U, 33U};

    for (const uint64_t size : sizes) {
        SCOPED_TRACE(size);
        void* hostPtr = nullptr;
        EXPECT_EQ(rtMallocHost(&hostPtr, size, DEFAULT_MODULEID), ACL_RT_SUCCESS);
        EXPECT_EQ(hostPtr, allocatedPtr);
        hostPtr = nullptr;
        EXPECT_EQ(rtsMallocHost(&hostPtr, size, nullptr), ACL_RT_SUCCESS);
        EXPECT_EQ(hostPtr, allocatedPtr);
    }
}

TEST_F(ApiTest, host_mem_alloc_free)
{
    rtError_t error;
    void* hostPtr;

    error = rtMallocHost(&hostPtr, 0, DEFAULT_MODULEID);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, host_mem_alloc_free_02)
{
    rtError_t error;
    void* hostPtr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[0].value.moduleId = 1;
    error = rtsMallocHost(&hostPtr, 0, malloCfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMallocHost(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(ApiTest, host_mem_alloc_free_03)
{
    rtError_t error;
    void* hostPtr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[1];
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MAX;
    error = rtsMallocHost(&hostPtr, 0, malloCfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMallocHost(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(ApiTest, host_mem_alloc_free_04)
{
    rtError_t error;
    void* hostPtr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = new rtMallocAttribute_t[2];
    malloCfg->numAttrs = 2;
    malloCfg->attrs = mallocAttrs;
    mallocAttrs[0].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[0].value.moduleId = 1;
    mallocAttrs[1].attr = RT_MEM_MALLOC_ATTR_MODULE_ID;
    mallocAttrs[1].value.moduleId = 3;
    error = rtsMallocHost(&hostPtr, 0, malloCfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMallocHost(&hostPtr, 60, malloCfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete[] mallocAttrs;
    free(malloCfg);
}

TEST_F(ApiTest, host_mem_alloc_free_05)
{
    rtError_t error;
    void* hostPtr;
    rtMallocConfig_t* malloCfg = (rtMallocConfig_t*)malloc(sizeof(rtMallocConfig_t));
    rtMallocAttribute_t* mallocAttrs = nullptr;
    malloCfg->numAttrs = 1;
    malloCfg->attrs = mallocAttrs;
    error = rtsMallocHost(&hostPtr, 30, malloCfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(malloCfg);
}

TEST_F(ApiTest, host_mem_alloc_free_apiDec)
{
    rtError_t error;
    void* hostPtr;

    ApiHostMemory* const api = ApiHostMemory::Instance();
    ASSERT_NE(api, nullptr);

    error = api->HostMalloc(&hostPtr, 64);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api->HostFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memory_attritue_fail)
{
    rtError_t error;
    void* hostPtr;
    rtPointerAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));

    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtPointerGetAttributes(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, memory_attritue_1)
{
    rtError_t error;
    void* hostPtr;
    rtPointerAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_1));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_3));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_4));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_5));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_6));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_7));
    error = rtPointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memory_attritue_apiDec)
{
    rtError_t error;
    void* hostPtr;
    rtPointerAttributes_t attributes;

    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    Api* api = Api::Instance();
    ApiDecorator apiDec(api);

    error = hostApi->HostMalloc(&hostPtr, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));

    error = apiDec.PointerGetAttributes(&attributes, hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = hostApi->HostFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_host_to_device_00)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    rtMemInfo_t memInfo;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemGetInfo(&free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemGetInfoByType(0, RT_MEM_INFO_TYPE_HBM_SIZE, &memInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemGetInfoEx(RT_MEMORYINFO_DDR, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemGetInfo(RT_MEMORYINFO_DDR, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_host_to_device_auto)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    rtMemInfo_t memInfo;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, 64, hostPtr, 64, RT_MEMCPY_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemGetInfo(&free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemGetInfoByType(0, RT_MEM_INFO_TYPE_HBM_P2P_SIZE, &memInfo);

    memInfo.addrInfo.memType = RT_MEMORY_TYPE_HOST;
    error = rtMemGetInfoByType(0, RT_MEM_INFO_TYPE_ADDR_CHECK, &memInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemGetInfoEx(RT_MEMORYINFO_DDR, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpyasyncex_host_to_device)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsyncWithoutCheckKind(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_and_memset_zero_size_no_op)
{
    rtTaskCfgInfo_t taskCfgInfo = {};
    rtMemcpyConfig_t memcpyConfig = {};

    EXPECT_EQ(rtMemset(nullptr, 0, 0, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemsetAsync(nullptr, 0, 0, 0, nullptr), ACL_RT_SUCCESS);

    EXPECT_EQ(rtMemcpy(nullptr, 0, nullptr, 0, RT_MEMCPY_HOST_TO_HOST), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyEx(nullptr, 0, nullptr, 0, RT_MEMCPY_DEVICE_TO_DEVICE), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsync(nullptr, 0, nullptr, 0, RT_MEMCPY_HOST_TO_DEVICE, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsyncWithoutCheckKind(nullptr, 0, nullptr, 0, RT_MEMCPY_DEVICE_TO_HOST, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemcpyAsyncEx(nullptr, 0, nullptr, 0, RT_MEMCPY_DEVICE_TO_DEVICE, nullptr, &memcpyConfig), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsyncWithCfg(nullptr, 0, nullptr, 0, RT_MEMCPY_HOST_TO_HOST, nullptr, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemcpyAsyncWithCfgV2(nullptr, 0, nullptr, 0, RT_MEMCPY_HOST_TO_HOST, nullptr, &taskCfgInfo), ACL_RT_SUCCESS);

    EXPECT_EQ(rtMemcpy(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyEx(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsync(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsyncWithoutCheckKind(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED, nullptr), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsyncEx(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED, nullptr, &memcpyConfig), ACL_RT_SUCCESS);
    EXPECT_EQ(rtMemcpyAsyncWithCfg(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED, nullptr, 0), ACL_RT_SUCCESS);
    EXPECT_EQ(
        rtMemcpyAsyncWithCfgV2(nullptr, 0, nullptr, 0, RT_MEMCPY_RESERVED, nullptr, &taskCfgInfo), ACL_RT_SUCCESS);
}

TEST_F(ApiTest, memcpy_invalid_kind_nonzero_reaches_runtime_param_check)
{
    uint32_t src[2] = {};
    uint32_t dst[2] = {};
    rtTaskCfgInfo_t taskCfgInfo = {};
    rtMemcpyConfig_t memcpyConfig = {};

    EXPECT_NE(rtMemcpy(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED), RT_ERROR_NONE);
    EXPECT_NE(rtMemcpyEx(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED), RT_ERROR_NONE);
    EXPECT_NE(rtMemcpyAsync(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED, stream_), RT_ERROR_NONE);
    EXPECT_NE(
        rtMemcpyAsyncWithoutCheckKind(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED, stream_), RT_ERROR_NONE);
    EXPECT_NE(
        rtMemcpyAsyncEx(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED, stream_, &memcpyConfig), RT_ERROR_NONE);
    EXPECT_NE(rtMemcpyAsyncWithCfg(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED, stream_, 0), RT_ERROR_NONE);
    EXPECT_NE(
        rtMemcpyAsyncWithCfgV2(dst, sizeof(dst), src, sizeof(src), RT_MEMCPY_RESERVED, stream_, &taskCfgInfo),
        RT_ERROR_NONE);
}

TEST_F(ApiTest, acl_soc_spec_validates_pointers_and_preserves_output)
{
    char value[8] = "keep";
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).expects(never());

    EXPECT_EQ(AclGetSocSpec(nullptr, "padding_size", value, sizeof(value)), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclGetSocSpec("aicore", nullptr, value, sizeof(value)), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", nullptr, sizeof(value)), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_STREQ(value, "keep");
}

TEST_F(ApiTest, acl_soc_spec_forwards_query_and_result)
{
    char value[8] = "keep";
    std::string result = "64";
    MOCKER(rtGetSocSpec).expects(never());
    MOCKER(rtGetSocVersion).expects(never());
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec)
        .expects(once())
        .with(mockcpp::any(), eq(std::string("aicore")), eq(std::string("padding_size")), outBound(result))
        .will(returnValue(int32_t{RT_ERROR_NONE}));

    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), ACL_SUCCESS);
    EXPECT_STREQ(value, "64");
}

TEST_F(ApiTest, acl_soc_spec_propagates_lookup_errors_without_writing_output)
{
    char value[8] = "keep";
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec)
        .expects(exactly(2))
        .will(returnValue(int32_t{RT_ERROR_NOT_FOUND}))
        .then(returnValue(int32_t{RT_ERROR_DRV_ERR}));

    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), RT_ERROR_NOT_FOUND);
    EXPECT_STREQ(value, "keep");
    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), RT_ERROR_DRV_ERR);
    EXPECT_STREQ(value, "keep");
}

TEST_F(ApiTest, acl_soc_spec_rejects_small_output_without_writing)
{
    char value[8] = "keep";
    std::string result = "64";
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec)
        .expects(once())
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), outBound(result))
        .will(returnValue(int32_t{RT_ERROR_NONE}));

    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, 2U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_STREQ(value, "keep");
}

TEST_F(ApiTest, acl_soc_spec_rejects_missing_version_without_lookup)
{
    char value[8] = "keep";
    MOCKER(GetSocVersionStr).expects(once()).will(returnValue(std::string{}));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).expects(never());

    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), ACL_ERROR_RT_SOC_VERSION);
    EXPECT_STREQ(value, "keep");
}

TEST_F(ApiTest, acl_soc_spec_preserves_output_when_version_copy_fails)
{
    char value[8] = "keep";
    MOCKER(memcpy_s).expects(once()).will(returnValue(errno_t{EINVAL}));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).expects(never());

    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_STREQ(value, "keep");
}

TEST_F(ApiTest, acl_sync_memory_frontend_validation)
{
    uint32_t src = 0U;
    uint32_t dst = 0U;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemSetSync).expects(never());

    EXPECT_EQ(cce::runtime::AclMemcpy(nullptr, 0U, nullptr, 0U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_RESERVED), ACL_SUCCESS);
    EXPECT_EQ(cce::runtime::AclMemset(nullptr, 0U, -1, 0U), ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(nullptr, 1U, &src, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 1U, nullptr, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 0U, &src, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 1U, &dst, 2U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclMemcpy(&dst, 1U, &dst, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT), ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 1U, &src, 1U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, RT_MEMCPY_RESERVED),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclMemset(nullptr, 1U, -1, 1U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_malloc_uses_aligned_size_and_current_target)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    using DevMalloc = rtError_t (Api::*)(void**, uint64_t, rtMemType_t, uint16_t);
    const rtMemType_t type = RT_MEMORY_DEFAULT | RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY;
    uint32_t memory = 0U;
    void* address = &memory;
    void* devPtr = nullptr;
    MOCKER_CPP_VIRTUAL(target, &Api::DevMallocCached).expects(never());
    MOCKER_CPP_VIRTUAL(target, static_cast<DevMalloc>(&Api::DevMalloc))
        .expects(exactly(2))
        .with(outBoundP(&address, sizeof(address)), eq(uint64_t{64}), eq(type), eq(static_cast<uint16_t>(APP)))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        cce::runtime::AclMalloc(nullptr, 1U, ACL_MEM_MALLOC_NORMAL_ONLY, 64U, type, 256U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclMalloc(&devPtr, 1U, ACL_MEM_MALLOC_NORMAL_ONLY, 64U, type, 256U), ACL_SUCCESS);
    EXPECT_EQ(devPtr, address);
    EXPECT_EQ(
        cce::runtime::AclMallocCached(&devPtr, 1U, ACL_MEM_MALLOC_NORMAL_ONLY, 64U, type, 256U),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_mem_alloc_validates_cfg_and_forwards_advise)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    using DevMalloc = rtError_t (Api::*)(void**, uint64_t, rtMallocPolicy, rtMallocAdvise, const rtMallocConfig_t*);
    void* devPtr = nullptr;
    aclrtMallocConfig cfg = {};
    aclrtMallocAttribute attr = {};
    const rtMallocConfig_t* const rtCfg = reinterpret_cast<const rtMallocConfig_t*>(&cfg);
    MOCKER_CPP_VIRTUAL(target, static_cast<DevMalloc>(&Api::DevMalloc))
        .expects(once())
        .with(eq(&devPtr), eq(uint64_t{37}), eq(RT_MEM_MALLOC_HUGE_ONLY), eq(RT_MEM_ADVISE_TS), eq(rtCfg))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(
        cce::runtime::AclMemAlloc(nullptr, 37U, ACL_MEM_MALLOC_HUGE_ONLY, RT_MEM_ADVISE_NONE, nullptr),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemAlloc(&devPtr, 37U, ACL_MEM_MALLOC_HUGE_ONLY, RT_MEM_ADVISE_NONE, &cfg),
        ACL_ERROR_RT_PARAM_INVALID);
    cfg.attrs = &attr;
    cfg.numAttrs = 1U;
    EXPECT_EQ(cce::runtime::AclMemAlloc(&devPtr, 37U, ACL_MEM_MALLOC_HUGE_ONLY, RT_MEM_ADVISE_TS, &cfg), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_malloc_host_preserves_driver_not_support_mapping)
{
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    uint32_t memory = 0U;
    void* address = &memory;
    void* hostPtr = nullptr;
    aclrtMallocConfig cfg = {};
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostMalloc)
        .expects(once())
        .with(outBoundP(&address, sizeof(address)), eq(uint64_t{17}), eq(uint16_t{9}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostMallocWithCfg)
        .expects(exactly(2))
        .with(eq(&hostPtr), eq(uint64_t{17}), eq(reinterpret_cast<const rtMallocConfig_t*>(&cfg)))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT))
        .then(returnValue(RT_ERROR_INVALID_VALUE));
    EXPECT_EQ(cce::runtime::AclMallocHost(&hostPtr, 17U, 9U), ACL_SUCCESS);
    EXPECT_EQ(hostPtr, address);
    EXPECT_EQ(cce::runtime::AclMallocHostWithCfg(&hostPtr, 17U, &cfg), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclMallocHostWithCfg(&hostPtr, 17U, &cfg), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_host_register_forwards_type_flags_and_device_pointer)
{
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    uint32_t memory = 0U;
    void* const ptr = &memory;
    void* mapped = &memory;
    void* devPtr = nullptr;
    const uint32_t flag = ACL_HOST_REG_MAPPED | ACL_HOST_REG_READONLY;
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostRegister)
        .expects(once())
        .with(eq(ptr), eq(uint64_t{17}), eq(RT_HOST_REGISTER_READONLY), outBoundP(&mapped, sizeof(mapped)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostRegisterV2)
        .expects(once())
        .with(eq(ptr), eq(uint64_t{29}), eq(flag))
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostUnregister)
        .expects(once())
        .with(eq(ptr))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(cce::runtime::AclHostRegister(ptr, 17U, ACL_HOST_REGISTER_READONLY, &devPtr), ACL_SUCCESS);
    EXPECT_EQ(devPtr, mapped);
    EXPECT_EQ(cce::runtime::AclHostRegisterV2(ptr, 29U, flag), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclHostUnregister(ptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_host_queries_preserve_outputs_and_feature_not_support)
{
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    uint32_t memory = 0U;
    void* const pHost = &memory;
    void* pDevice = nullptr;
    aclrtHostMemMapCapability capabilities = ACL_RT_HOST_MEM_MAP_NOT_SUPPORTED;
    rtHostMemMapCapability supported = RT_HOST_MEM_MAP_SUPPORTED;
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostGetDevicePointer)
        .expects(once())
        .with(eq(pHost), eq(&pDevice), eq(0U))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostMemMapCapabilities)
        .expects(once())
        .with(eq(3U), eq(RT_HAC_TYPE_AIC), outBoundP(&supported, sizeof(supported)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclHostGetDevicePointer(pHost, &pDevice, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pDevice, nullptr);
    EXPECT_EQ(cce::runtime::AclHostMemMapCapabilities(3U, ACL_RT_HAC_TYPE_AIC, &capabilities), ACL_SUCCESS);
    EXPECT_EQ(capabilities, ACL_RT_HOST_MEM_MAP_SUPPORTED);
}

TEST_F(ApiTest, acl_host_address_range_supports_count_only_and_driver_not_support)
{
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    uint32_t count = 0U;
    uint32_t returnedCount = 1U;
    aclrtAddrRange range = {};
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostGetDevicePointerAddrRange)
        .expects(once())
        .with(eq(static_cast<rtAddrRange*>(nullptr)), outBoundP(&returnedCount, sizeof(returnedCount)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostGetDevicePointerAddrRange)
        .expects(once())
        .with(eq(reinterpret_cast<rtAddrRange*>(&range)), eq(&count))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));

    EXPECT_EQ(cce::runtime::AclHostGetDevicePointerAddrRange(nullptr, &count), ACL_SUCCESS);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(cce::runtime::AclHostGetDevicePointerAddrRange(&range, &count), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(count, 1U);
}

TEST_F(ApiTest, acl_cache_uses_current_target_without_rt_frontend)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t memory = 0U;
    const uint64_t address = RtPtrToValue(&memory);
    MOCKER(rtFlushCache).expects(never());
    MOCKER(rtInvalidCache).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::FlushCache)
        .expects(once())
        .with(eq(address), eq(size_t{17}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::InvalidCache)
        .expects(once())
        .with(eq(address), eq(size_t{31}))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(cce::runtime::AclFlushCache(&memory, 17U), ACL_SUCCESS);
    EXPECT_EQ(cce::runtime::AclInvalidCache(&memory, 31U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rt_cache_entries_keep_standard_backend)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t memory = 0U;
    const uint64_t address = RtPtrToValue(&memory);
    MOCKER_CPP_VIRTUAL(target, &Api::FlushCache)
        .expects(exactly(2))
        .with(eq(address), eq(size_t{17}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::InvalidCache)
        .expects(exactly(2))
        .with(eq(address), eq(size_t{31}))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(rtFlushCache(&memory, 17U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtsMemFlushCache(&memory, 17U), ACL_RT_SUCCESS);
    EXPECT_EQ(rtInvalidCache(&memory, 31U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtsMemInvalidCache(&memory, 31U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_pointer_get_attributes_writes_backend_output)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t memory = 0U;
    const void* const ptr = &memory;
    rtPtrAttributes_t result = {};
    result.location = {3U, RT_MEMORY_LOC_DEVICE};
    result.devicePtr = &memory;
    result.pageSize = 4096U;
    aclrtPtrAttributes attributes = {};
    MOCKER_CPP_VIRTUAL(target, &Api::PtrGetAttributes)
        .expects(once())
        .with(eq(ptr), outBoundP(&result, sizeof(result)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(cce::runtime::AclPointerGetAttributes(nullptr, &attributes), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclPointerGetAttributes(ptr, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclPointerGetAttributes(ptr, &attributes), ACL_SUCCESS);
    EXPECT_EQ(attributes.location.type, ACL_MEM_LOCATION_TYPE_DEVICE);
    EXPECT_EQ(attributes.location.id, 3U);
    EXPECT_EQ(attributes.pageSize, 4096U);
    EXPECT_EQ(attributes.devicePtr, ptr);
}

TEST_F(ApiTest, acl_free_synchronizes_before_device_release)
{
    uint32_t memory = 0U;
    void* const devPtr = &memory;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSynchronize)
        .expects(once())
        .with(eq(-1))
        .will(returnValue(RT_ERROR_NONE))
        .id("acl_device_free_sync");
    MOCKER_CPP_VIRTUAL(target, &Api::DevFree)
        .expects(exactly(2))
        .with(eq(devPtr))
        .after("acl_device_free_sync")
        .will(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclFree(nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclFreeWithDevSync(devPtr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclFree(devPtr), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_free_synchronizes_before_host_release)
{
    uint32_t memory = 0U;
    void* const hostPtr = &memory;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSynchronize)
        .expects(once())
        .with(eq(-1))
        .will(returnValue(RT_ERROR_NONE))
        .id("acl_host_free_sync");
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostFree)
        .expects(once())
        .with(eq(hostPtr))
        .after("acl_host_free_sync")
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclFreeHostWithDevSync(hostPtr), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_free_skips_both_releases_on_sync_failure)
{
    uint32_t memory = 0U;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ApiHostMemory* const hostApi = ApiHostMemory::Instance();
    ASSERT_NE(hostApi, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSynchronize)
        .expects(exactly(2))
        .with(eq(-1))
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(target, &Api::DevFree).expects(never());
    MOCKER_CPP_VIRTUAL(hostApi, &ApiHostMemory::HostFree).expects(never());

    EXPECT_EQ(aclApi->DeviceSynchronize(0), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(aclApi->DeviceSynchronize(-2), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(cce::runtime::AclFreeWithDevSync(&memory), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclFreeHostWithDevSync(&memory), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_mem_info_validates_and_forwards_execution_type)
{
    size_t freeSize = 1U;
    size_t totalSize = 2U;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::MemGetInfoEx)
        .expects(exactly(2))
        .with(eq(RT_MEMORYINFO_P2P_HUGE1G), eq(&freeSize), eq(&totalSize))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(ACL_DDR_MEM, RT_MEMORYINFO_DDR, nullptr, &totalSize), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(ACL_DDR_MEM, RT_MEMORYINFO_DDR, &freeSize, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(
            ACL_DDR_MEM, static_cast<rtMemInfoType_t>(RT_MEMORYINFO_P2P_HUGE1G + 1), &freeSize, &totalSize),
        ACL_ERROR_RT_INVALID_MEMORY_TYPE);
    EXPECT_EQ(freeSize, 1U);
    EXPECT_EQ(totalSize, 2U);
    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(ACL_MEM_P2P_HUGE1G, RT_MEMORYINFO_P2P_HUGE1G, &freeSize, &totalSize),
        ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemGetInfoEx(ACL_MEM_P2P_HUGE1G, RT_MEMORYINFO_P2P_HUGE1G, &freeSize, &totalSize),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_mem_usage_clears_count_before_validation_and_backend)
{
    rtMemUsageInfo_t info = {};
    size_t outputNum = 1U;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::GetMemUsageInfo)
        .expects(once())
        .with(eq(0U), eq(&info), eq(size_t{1}), eq(&outputNum))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(0, &info, 1U, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(0, nullptr, 1U, &outputNum), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(outputNum, 0U);
    outputNum = 1U;
    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(0, &info, 0U, &outputNum), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(outputNum, 0U);
    outputNum = 1U;
    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(-1, &info, 1U, &outputNum), ACL_ERROR_RT_INVALID_DEVICEID);
    EXPECT_EQ(outputNum, 0U);
    outputNum = 1U;
    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(0, &info, 1U, &outputNum), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(outputNum, 0U);
}

TEST_F(ApiTest, acl_mem_usage_forwards_driver_device_id_and_output)
{
    rtMemUsageInfo_t info = {};
    size_t outputNum = 0U;
    uint32_t driverDeviceId = 0U;
    size_t returnedCount = 1U;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .expects(once())
        .with(eq(7U), outBoundP(&driverDeviceId), eq(false))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::GetMemUsageInfo)
        .expects(once())
        .with(eq(driverDeviceId), eq(&info), eq(size_t{1}), outBoundP(&returnedCount))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclGetMemUsageInfo(7, &info, 1U, &outputNum), ACL_SUCCESS);
    EXPECT_EQ(outputNum, returnedCount);
}

TEST_F(ApiTest, acl_check_mem_type_preserves_mask_and_result_order)
{
    uint32_t result = 1U;
    void* address = &result;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    constexpr uint32_t mask = ACL_RT_MEM_TYPE_DEV | ACL_RT_MEM_TYPE_DVPP;
    MOCKER_CPP_VIRTUAL(target, &Api::CheckMemType)
        .expects(once())
        .with(eq(&address), eq(1U), eq(mask), eq(&result), eq(0U))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    uint32_t returnedResult = 1U;
    MOCKER_CPP_VIRTUAL(target, &Api::CheckMemType)
        .expects(once())
        .with(eq(&address), eq(1U), eq(0U), outBoundP(&returnedResult), eq(0U))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, mask, nullptr, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclCheckMemType(nullptr, 1U, mask, &result, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(result, 0U);
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, mask, &result, 1U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 0U, mask, &result, 0U), ACL_ERROR_RT_PARAM_INVALID);
    constexpr uint32_t unsupportedMask = 0x80000000U;
    result = 1U;
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, unsupportedMask, &result, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(result, 0U);
    result = 1U;
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, mask, &result, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(result, 0U);
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, 0U, &result, 0U), ACL_SUCCESS);
    EXPECT_EQ(result, returnedResult);
}

TEST_F(ApiTest, acl_check_mem_type_rejects_acl_reserved_bit_before_dispatch)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::CheckMemType).expects(never());

    uint32_t result = 1U;
    void* address = &result;
    constexpr uint32_t mask = ACL_RT_MEM_TYPE_DEV | ACL_RT_MEM_TYPE_DVPP | ACL_RT_MEM_TYPE_RSVD;
    EXPECT_EQ(
        cce::runtime::AclCheckMemType(&address, 1U, ACL_RT_MEM_TYPE_RSVD, &result, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(result, 0U);
    result = 1U;
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, mask, &result, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(result, 0U);
}

TEST_F(ApiTest, acl_check_mem_type_forwards_legacy_rt_reserved_mask)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t result = 0U;
    void* address = &result;
    uint32_t returnedResult = 1U;
    constexpr uint32_t mask = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_DVPP_TYPE | RT_MEM_MASK_RSVD_TYPE;
    MOCKER_CPP_VIRTUAL(target, &Api::CheckMemType)
        .expects(once())
        .with(eq(&address), eq(1U), eq(RT_MEM_MASK_RSVD_TYPE), outBoundP(&returnedResult), eq(0U))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::CheckMemType)
        .expects(once())
        .with(eq(&address), eq(1U), eq(mask), eq(&result), eq(0U))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, RT_MEM_MASK_RSVD_TYPE, &result, 0U), ACL_SUCCESS);
    EXPECT_EQ(result, returnedResult);
    EXPECT_EQ(cce::runtime::AclCheckMemType(&address, 1U, mask, &result, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(result, 0U);
}

TEST_F(ApiTest, acl_sync_memory_uses_active_execution_target)
{
    uint32_t src = 0U;
    uint32_t dst = 0U;
    void* const dstPtr = &dst;
    const void* const srcPtr = &src;
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync)
        .expects(once())
        .with(eq(dstPtr), eq(uint64_t{1}), eq(srcPtr), eq(uint64_t{1}), eq(RT_MEMCPY_DEFAULT), eq(INVALID_CHECK_KIND))
        .will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(target, &Api::MemSetSync)
        .expects(once())
        .with(eq(static_cast<const void*>(&dst)), eq(uint64_t{0}), eq(UINT32_MAX), eq(uint64_t{1}))
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        cce::runtime::AclMemcpy(&dst, 1U, &src, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(cce::runtime::AclMemset(&dst, 0U, -1, 1U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_memcpy_forwards_execution_kind_and_backend_result)
{
    uint32_t dst = 0U;
    const uint32_t src = 1U;
    void* const dstPtr = &dst;
    const void* const srcPtr = &src;
    const uint64_t count = sizeof(src);
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopySync)
        .expects(exactly(2))
        .with(eq(dstPtr), eq(count), eq(srcPtr), eq(count), eq(RT_MEMCPY_HOST_TO_DEVICE), eq(INVALID_CHECK_KIND))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(
        cce::runtime::AclMemcpy(dstPtr, count, srcPtr, count, ACL_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE),
        ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemcpy(dstPtr, count, srcPtr, count, ACL_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_memset_forwards_signed_value_to_backend)
{
    uint32_t dst = 0U;
    const uint64_t maxCount = sizeof(dst);
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::MemSetSync)
        .expects(once())
        .with(eq(static_cast<const void*>(&dst)), eq(maxCount), eq(UINT32_MAX), eq(uint64_t{1U}))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclMemset(&dst, maxCount, -1, 1U), ACL_SUCCESS);
}

TEST_F(ApiTest, memcpy_host_to_device_01)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemGetInfoEx(RT_MEMORYINFO_HBM, &free, &total);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 1;
    taskCfgInfo.partId = 1;

    error = rtMemcpyAsync(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_);
    error = rtMemcpyAsyncWithCfg(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_, 0);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_);
    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(devPtr));
    input.push_back(static_cast<uintptr_t>(64));
    input.push_back(reinterpret_cast<uintptr_t>(hostPtr));
    input.push_back(static_cast<uintptr_t>(64));
    input.push_back(static_cast<uintptr_t>(RT_MEMCPY_HOST_TO_DEVICE));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    input.push_back(static_cast<uintptr_t>(0));
    error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_MEMCPY_ASYNC_CFG);

    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    error = rtMemcpyAsync(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_);
    error = rtMemcpyAsyncWithCfg(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_, 0);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, memcpy_async_qos)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_01, set qos null
    rtTaskCfgInfo_t* taskCfgInfoPtr = nullptr;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, taskCfgInfoPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_02, config qos, but not config flag
    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 2;
    taskCfgInfo.partId = 2;

    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtTaskCfgInfo_t taskCfgInfo1 = {};

    // RTS_MEMCPYASYNC_QOS_CONFIG_04, not config qos, config flag = 0
    taskCfgInfo1.d2dCrossFlag = 0;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_05, config qos, config flag = 0
    taskCfgInfo1.qos = 3;
    taskCfgInfo1.partId = 3;

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_08, config invalid flag
    taskCfgInfo1.qos = 5;
    taskCfgInfo1.partId = 5;

    // RTS_MEMCPYASYNC_QOS_CONFIG_09, config copy type != D2D
    taskCfgInfo1.d2dCrossFlag = 1;

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, memcpy_async_d2d_not_stars)
{
    rtError_t error;
    void* srcPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsyncPtr(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(srcPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_d2d_invalid_size)
{
    rtError_t error;
    void* srcPtr;
    void* dstPtr;
    uint64_t invalidSize = MAX_MEMCPY_SIZE_OF_D2D + 1;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&dstPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsyncPtr(dstPtr, invalidSize, invalidSize, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, NULL, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID); // invalid size

    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    error = rtMemcpyAsyncPtr(dstPtr, invalidSize, invalidSize, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, NULL, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID); // invalid size

    error = rtFree(srcPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(dstPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_ptr_qos)
{
    rtError_t error;
    void* srcPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_02
    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 1;
    taskCfgInfo.partId = 1;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_03
    rtTaskCfgInfo_t taskCfgInfo1 = {};
    taskCfgInfo1.d2dCrossFlag = 0;

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_04
    taskCfgInfo1.d2dCrossFlag = 1;

    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_05
    taskCfgInfo1.qos = 3;
    taskCfgInfo.partId = 3;
    taskCfgInfo1.d2dCrossFlag = 0;

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_06
    taskCfgInfo1.d2dCrossFlag = 1;
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_08
    taskCfgInfo1.qos = 5;
    taskCfgInfo1.d2dCrossFlag = 10;
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNCPTR_QOS_CONFIG_09
    taskCfgInfo1.d2dCrossFlag = 1;
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtMemcpyAsyncPtrV2(srcPtr, 64, 64, RT_MEMCPY_HOST_TO_DEVICE_EX, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtFree(srcPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device_64M)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    uint64_t memsize = 64 * 1024 * 1024 + 1;

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemcpyAsync).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtMalloc(&hostPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, memsize, hostPtr, memsize, RT_MEMCPY_HOST_TO_DEVICE, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device_64M_error)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    uint64_t memsize = 64 * 1024 * 1024 + 1;

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemcpyAsync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtMalloc(&hostPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, memsize, hostPtr, memsize, RT_MEMCPY_HOST_TO_DEVICE, NULL);
    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device_64M_auto)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    uint64_t memsize = 64 * 1024 * 1024 + 1;

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemcpyAsync)
        .stubs()
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));

    error = rtMalloc(&hostPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, memsize, hostPtr, memsize, RT_MEMCPY_DEFAULT, NULL);
    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device_64M_error2)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    uint64_t memsize = 64 * 1024 * 1024;

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemcpyAsync).stubs().will(returnValue(RT_ERROR_NONE));

    error = rtMalloc(&hostPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, memsize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, memsize, hostPtr, memsize + 1, RT_MEMCPY_HOST_TO_DEVICE, NULL);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_coverage)
{
    void* hostPtr;
    void* devPtr;
    ApiImpl impl;
    ApiDecorator api(&impl);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemcpyAsync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error =
        api.MemcpyAsync(devPtr, 64 * 1024 * 1024, hostPtr, 64 * 1024 * 1024, RT_MEMCPY_HOST_TO_DEVICE, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// changed
TEST_F(ApiTest, memcpy_asyncPtr_coverage)
{
    rtMemcpyAddrInfo* memcpyAddrInfo;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ContextGetCurrent).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    rtError_t error = api.MemcpyAsyncPtr(memcpyAddrInfo, 64 * 1024 * 1024, 64 * 1024 * 1024, NULL, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, memcpy_coverage)
{
    void* hostPtr;
    void* devPtr;
    ApiImpl impl;
    ApiDecorator api(&impl);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemCopySync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = api.MemCopySync(devPtr, 64 * 1024 * 1024, hostPtr, 64 * 1024 * 1024, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// changed
TEST_F(ApiTest, managed_mem)
{
    rtError_t error;
    void* ptr = NULL;

    error = rtMemAllocManaged(&ptr, 128, 0, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemFreeManaged(ptr);

    error = rtMemAllocManaged(&ptr, 128, RT_MEMORY_DDR_NC, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemFreeManaged(ptr);
}

TEST_F(ApiTest, kernelinfo_callback)
{
    rtError_t error;
    rtKernelReportCallback callBack = (rtKernelReportCallback)0x6000;

    error = rtSetKernelReportCallback((rtKernelReportCallback)NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}
// changed
TEST_F(ApiTest, LAUNCH_KERNEL_TEST_1)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, LAUNCH_KERNEL_TEST_3)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));
    MOCKER_CPP(&Context::GetModule).stubs().will(returnValue((Module*)NULL));

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_MEMORY_ALLOCATION);

    error = rtStreamSynchronize(stream_);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, LAUNCH_ALL_KERNEL_TEST_1)
{
    rtError_t error;
    void* m_handle;
    Program* m_prog;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;

    error = rtRegisterAllKernel(&master_bin, &m_handle);
    error = rtSetExceptionExtInfo(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtArgsSizeInfo_t argsSizeInfo;
    argsSizeInfo.infoAddr = (void*)0x12345678;
    argsSizeInfo.atomicIndex = 0x87654321;
    error = rtSetExceptionExtInfo(&argsSizeInfo);

    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    error = rtKernelLaunchWithHandle(m_handle, 355, 1, &argsInfo, NULL, NULL, "info");

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(m_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, AI_CPU_KERNEL_LAUNCH_TEST)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtSmDesc_t desc;
    const rtKernelLaunchNames_t name = {"soName", "kernelName", "opName"};
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    void* args[] = {&error, NULL};
    rtArgsEx_t argsInfo = {};
    argsInfo.args = args;
    argsInfo.argsSize = sizeof(args);

    error = rtAicpuKernelLaunchWithFlag(&name, 1, &argsInfo, &desc, stream, 2);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, LAUNCH_KERNEL_WITH_HANDLE_NO_TILINGKEY_01)
{
    size_t MAX_LENGTH = 75776;
    FILE* master = NULL;
    master = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == master) {
        printf("master open error\n");
        return;
    }

    char m_data[MAX_LENGTH];
    size_t m_len = 0;
    m_len = fread(m_data, sizeof(char), MAX_LENGTH, master);
    fclose(master);

    rtError_t error;
    void* m_handle;
    Program* m_prog;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = m_data;
    master_bin.length = m_len;

    error = rtRegisterAllKernel(&master_bin, &m_handle);
    error = rtSetExceptionExtInfo(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtArgsSizeInfo_t argsSizeInfo;
    argsSizeInfo.infoAddr = (void*)0x12345678;
    argsSizeInfo.atomicIndex = 0x87654321;
    error = rtSetExceptionExtInfo(&argsSizeInfo);

    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    error = rtKernelLaunchWithHandle(m_handle, DEFAULT_TILING_KEY, 1, &argsInfo, NULL, NULL, "info");

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(m_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, LAUNCH_KERNEL_WITH_HANDLE_NO_TILINGKEY_02)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);

    size_t MAX_LENGTH = 75776;
    FILE* master = NULL;
    master = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == master) {
        printf("master open error\n");
        return;
    }

    char m_data[MAX_LENGTH];
    size_t m_len = 0;
    m_len = fread(m_data, sizeof(char), MAX_LENGTH, master);
    fclose(master);

    rtError_t error;
    void* m_handle;
    Program* m_prog;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = m_data;
    master_bin.length = m_len;

    error = rtRegisterAllKernel(&master_bin, &m_handle);
    error = rtSetExceptionExtInfo(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtArgsSizeInfo_t argsSizeInfo;
    argsSizeInfo.infoAddr = (void*)0x12345678;
    argsSizeInfo.atomicIndex = 0x87654321;
    error = rtSetExceptionExtInfo(&argsSizeInfo);

    EXPECT_EQ(error, RT_ERROR_NONE);
    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    error = rtKernelLaunchWithHandle(m_handle, DEFAULT_TILING_KEY, 1, &argsInfo, NULL, NULL, "info");

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(m_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, LAUNCH_ALL_KERNEL_TEST_3)
{
    size_t MAX_LENGTH = 75776;
    FILE* master = NULL;
    master = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == master) {
        printf("master open error\n");
        return;
    }

    char m_data[MAX_LENGTH];
    size_t m_len = 0;
    m_len = fread(m_data, sizeof(char), MAX_LENGTH, master);
    fclose(master);

    rtError_t error;
    void* m_handle;
    Program* m_prog;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = m_data;
    master_bin.length = m_len;

    error = rtRegisterAllKernel(&master_bin, &m_handle);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);

    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 1;
    taskCfgInfo.partId = 1;
    error = rtKernelLaunchWithHandleV2(m_handle, 355, 1, &argsInfo, NULL, NULL, &taskCfgInfo);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(m_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, LAUNCH_ALL_KERNEL_TEST_4)
{
    rtError_t error;
    void* m_handle;
    Program* m_prog;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;

    error = rtRegisterAllKernel(&master_bin, &m_handle);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);

    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 1;
    taskCfgInfo.partId = 1;
    LaunchArgment& launchArg = ThreadLocalContainer::GetLaunchArg();
    launchArg.argCount = 0U;
    error = rtVectorCoreKernelLaunchWithHandle(m_handle, 355, 1, &argsInfo, NULL, NULL, &taskCfgInfo);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(m_handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_async_host_to_device_ex)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    void* hostPtr;
    void* devPtr;

    rtError_t error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID); // RT_MEMORY_TYPE_HOST
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID); // RT_MEMORY_TYPE_DEVICE
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStream_t stream;
    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyAsync(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE_EX, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, kernel_launch_1)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelLaunch(&error, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, NULL, 0, NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtKernelLaunch(&function, 0, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_config_dump)
{
    rtError_t error;
    void* dumpBaseVAddr = NULL;
    NpuDriver drv;

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 0, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, kernel_config_dump_host_malloc_fail)
{
    rtError_t error;
    void* dumpBaseVAddr = NULL;
    NpuDriver drv;

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 0, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 0, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 3, &dumpBaseVAddr, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    MOCKER_CPP_VIRTUAL(drv, &NpuDriver::HostMemAlloc).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, kernel_launch_with_dump)
{
    rtError_t error;
    void* dumpBaseVAddr = NULL;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
    GlobalMockObject::reset();
}

TEST_F(ApiTest, kernel_launch_with_dump_error)
{
    rtError_t error;
    void* dumpBaseVAddr = NULL;
    void* args[] = {&error, NULL};

    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    error = rtKernelConfigDump(RT_DATA_DUMP_KIND_DUMP, 100, 3, &dumpBaseVAddr, ApiTest::stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    MOCKER_CPP(&Context::GetModule).stubs().will(returnValue((Module*)NULL));

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
    GlobalMockObject::reset();
}

TEST_F(ApiTest, ipc_set_notify_pid2)
{
    rtError_t error;
    uint64_t devAddrOffset = 0;
    Notify* notify = NULL;
    Notify notify1(0, 0);
    int32_t pid[] = {1};
    int num = 1;

    Api* api = Api::Instance();
    ApiDecorator apiDec(api);

    MOCKER(drvNotifyIdAddrOffset).stubs().will(returnValue(DRV_ERROR_NONE));

    error = apiDec.NotifyGetAddrOffset(&notify1, &devAddrOffset);
    EXPECT_EQ(error, RT_ERROR_DRV_NULL);
}

TEST_F(ApiTest, kernel_launch_set_kernel_task_id)
{
    rtError_t error;
    rtStream_t stream;
    rtL2Ctrl_t ctrl;
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    memset_s(&ctrl, sizeof(rtSmDesc_t), 0, sizeof(rtSmDesc_t));
    ctrl.size = 128;
    for (uint32_t i = 0; i < 8; i++) {
        ctrl.data[i].L2_mirror_addr = 0x40 * i;
    }

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ctrl.size = 128;
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), &ctrl, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, label_create_error)
{
    rtError_t error;
    rtLabel_t label;

    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelCreate).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = api.LabelCreate((Label**)&label, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelCreateV2(&label, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelDestroy(label);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(ApiTest, label_destroy_error)
{
    rtError_t error;
    rtLabel_t label;

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelCreateV2(&label, model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelDestroy).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = api.LabelDestroy(rt_ut::UnwrapOrNull<Label>(label));
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    error = rtLabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete apiImpl;
}

TEST_F(ApiTest, label_task_api_error)
{
    rtError_t error;

    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelGoto).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelSet).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelSwitchListCreate).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = api.LabelGoto(NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = api.LabelSet(NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = api.LabelSwitchListCreate(NULL, 0, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(ApiTest, GetDevicePhyIdByIndex)
{
    rtError_t error;
    uint32_t devIndex = 0;
    uint32_t phyId = 0;

    error = rtGetDevicePhyIdByIndex(devIndex, &phyId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetDevicePhyIdByIndex(devIndex, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvDeviceGetPhyIdByIndex).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));

    error = rtGetDevicePhyIdByIndex(devIndex, &phyId);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiTest, GetDeviceIndexByPhyId)
{
    rtError_t error;
    uint32_t devIndex = 0;
    uint32_t phyId = 0;

    error = rtGetDeviceIndexByPhyId(phyId, &devIndex);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetDeviceIndexByPhyId(phyId, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvDeviceGetIndexByPhyId).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));

    error = rtGetDeviceIndexByPhyId(phyId, &devIndex);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(ApiTest, kernel_launch_with_onlineprof2)
{
    rtError_t error;
    ProfilefDataInfo ProfilefData_t = {0};
    void* args[] = {&error, NULL};
    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));
    error = rtStartOnlineProf(stream_, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);

    error = rtGetOnlineProfData(stream_, &ProfilefData_t, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStopOnlineProf(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, kernel_launch_with_onlineprof_dulstart)
{
    rtError_t error;
    ProfilefDataInfo ProfilefData_t = {0};
    void* args[] = {&error, NULL};

    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);
    error = rtStartOnlineProf(stream_, 1);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStartOnlineProf(stream_, 1);
    EXPECT_NE(error, ACL_RT_SUCCESS);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream_);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtGetOnlineProfData(stream_, &ProfilefData_t, 1);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStopOnlineProf(stream_);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    rtDevBinaryUnRegister(binHdl);
}

TEST_F(ApiTest, kernel_launch_ex_dump)
{
    rtError_t error;
    rtStream_t stream;

    error = rtKernelLaunchEx(NULL, 0, 2, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtKernelLaunchEx((void*)1, 1, 2, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stream0 = rt_ut::UnwrapOrNull<Stream>(stream);
    Context* context0 = (Context*)stream0->Context_();
    stream0->SetContext((Context*)NULL);

    error = rtKernelLaunchEx((void*)1, 1, 2, stream);
    EXPECT_NE(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);
    stream0->SetContext(context0);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, GetOpTimeOut_set)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = rtInstance->GetSocVersion();

    rtInstance->SetSocVersion("Ascend910B4-1");
    uint32_t aiCpuCnt = 0U;
    MOCKER(rtGetAiCpuCount).stubs().with(outBoundP(&aiCpuCnt, sizeof(aiCpuCnt))).will(returnValue(ACL_RT_SUCCESS));

    rtError_t error;
    error = rtSetOpWaitTimeOut(1);

    uint32_t timeout = 0;
    rtGetOpExecuteTimeOut(&timeout);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetOpExecuteTimeOut(&timeout);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetSocVersion(socVersion);
}

TEST_F(ApiTest, GetDeviceCapModelUpdate)
{
    rtError_t error;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    int32_t value = 0;

    error = rtGetDeviceCapability(0, RT_MODULE_TYPE_TSCPU, FEATURE_TYPE_MODEL_TASK_UPDATE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(value, RT_DEV_CAP_NOT_SUPPORT);
}

TEST_F(ApiTest, GetDeviceCapModelUpdate_StubDev)
{
    rtError_t error;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    int32_t value = 0;

    error = rtGetDeviceCapability(64, RT_MODULE_TYPE_TSCPU, FEATURE_TYPE_MODEL_TASK_UPDATE, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(value, RT_DEV_CAP_NOT_SUPPORT);
}

TEST_F(ApiTest, ADCProfiler)
{
    rtError_t error;
    void* addr;
    uint32_t length = 256 * 1024;

    error = rtStartADCProfiler(&addr, length);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtStopADCProfiler(addr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}
// changed
TEST_F(ApiTest, memcpy_async_device_to_host_310b)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);

    void* hostPtr;
    void* devPtr;

    rtError_t error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID); // RT_MEMORY_TYPE_HOST
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID); // RT_MEMORY_TYPE_DEVICE
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stream = static_cast<Stream*>(stream_);
    error = rtMemcpyAsync(devPtr, 64, hostPtr, 64, RT_MEMCPY_DEVICE_TO_HOST_EX, stream_);
    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
}

TEST_F(ApiTest, memcpy2d_host_to_device_00)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2d(devPtr, 100, hostPtr, 100, 10, 1, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_host_to_device_01)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtMemcpy2DParams_t para;
    para.dst = devPtr;
    para.dstPitch = 100;
    para.src = hostPtr;
    para.srcPitch = 100;
    para.height = 10;
    para.width = 1;
    para.kind = RT_MEMCPY_KIND_HOST_TO_DEVICE;

    error = rtsMemcpy2D(&para, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_host_to_device_02)
{
    rtError_t error;
    error = rtsMemcpy2D(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, memcpy2d_zero_size_success)
{
    rtError_t error = rtMemcpy2d(nullptr, 0, nullptr, 0, 0, 1, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2dAsync(nullptr, 0, nullptr, 0, 1, 0, RT_MEMCPY_DEVICE_TO_HOST, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2d(nullptr, 0, nullptr, 0, 0, 1, RT_MEMCPY_HOST_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2dAsync(nullptr, 0, nullptr, 0, 1, 0, RT_MEMCPY_RESERVED, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtMemcpy2DParams_t para = {};
    para.height = 1;
    para.width = 0;
    para.kind = RT_MEMCPY_KIND_HOST_TO_HOST;
    rtMemcpyConfig_t config = {};
    error = rtsMemcpy2D(&para, &config);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemcpy2DAsync(&para, &config, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    para.width = 1;
    para.height = 0;
    para.kind = RT_MEMCPY_KIND_MAX;
    error = rtsMemcpy2D(&para, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemcpy2DAsync(&para, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    para.dst = nullptr;
    para.src = nullptr;
    para.dstPitch = 1;
    para.srcPitch = 1;
    para.width = 1;
    para.height = 1;
    para.kind = RT_MEMCPY_KIND_HOST_TO_DEVICE;
    error = rtsMemcpy2D(&para, &config);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsMemcpy2DAsync(&para, &config, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    uint32_t src[2] = {};
    uint32_t dst[2] = {};
    para.dst = dst;
    para.src = src;
    para.kind = RT_MEMCPY_KIND_HOST_TO_HOST;
    error = rtMemcpy2d(dst, sizeof(dst), src, sizeof(src), 1, 1, RT_MEMCPY_HOST_TO_HOST);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtMemcpy2dAsync(dst, sizeof(dst), src, sizeof(src), 1, 1, RT_MEMCPY_RESERVED, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtsMemcpy2D(&para, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtsMemcpy2DAsync(&para, nullptr, stream_);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, acl_memcpy2d_error_decorator_uses_acl_contract)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    uint32_t src = 0U;
    uint32_t dst = 0U;

    EXPECT_EQ(
        aclApi.MemCopy2DSync(
            nullptr, sizeof(dst), &src, sizeof(src), sizeof(src), 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(
        aclApi.MemCopy2DSync(
            &dst, sizeof(dst), &src, sizeof(src), sizeof(src), 1U, ACL_MEMCPY_DEVICE_TO_DEVICE,
            RT_MEMCPY_DEVICE_TO_DEVICE),
        RT_ERROR_FEATURE_NOT_SUPPORT);

    rtInnerObject invalidStream;
    InitializeInnerObject(invalidStream, RT_EVENT_MAGIC, nullptr);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(
            nullptr, 0U, nullptr, 0U, 0U, 1U, static_cast<aclrtMemcpyKind>(INT32_MAX), RT_MEMCPY_RESERVED),
        ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            nullptr, 0U, nullptr, 0U, 1U, 0U, static_cast<aclrtMemcpyKind>(INT32_MAX), RT_MEMCPY_RESERVED,
            reinterpret_cast<aclrtStream>(&invalidStream)),
        ACL_SUCCESS);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            &dst, sizeof(dst), &src, sizeof(src), sizeof(src), 1U, ACL_MEMCPY_HOST_TO_DEVICE, RT_MEMCPY_HOST_TO_DEVICE,
            reinterpret_cast<aclrtStream>(&invalidStream)),
        ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            &dst, sizeof(dst), &src, sizeof(src), sizeof(src), 1U, ACL_MEMCPY_HOST_TO_HOST, RT_MEMCPY_HOST_TO_HOST,
            stream_),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(
            &dst, sizeof(dst), &src, sizeof(src), sizeof(src), 1U, ACL_MEMCPY_DEVICE_TO_DEVICE,
            RT_MEMCPY_DEVICE_TO_DEVICE),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

static void MockAclMemcpy2dLocations(
    Driver* const driver, const void* const src, const rtMemLocationType srcLocation, const void* const dst,
    const rtMemLocationType dstLocation)
{
    const rtMemLocationType srcRealLocation =
        srcLocation == RT_MEMORY_LOC_UNREGISTERED ? RT_MEMORY_LOC_HOST : srcLocation;
    const rtMemLocationType dstRealLocation =
        dstLocation == RT_MEMORY_LOC_UNREGISTERED ? RT_MEMORY_LOC_HOST : dstLocation;
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation)
        .expects(once())
        .with(eq(src), outBound(srcLocation), outBound(srcRealLocation))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::PtrGetRealLocation)
        .expects(once())
        .with(eq(dst), outBound(dstLocation), outBound(dstRealLocation))
        .will(returnValue(RT_ERROR_NONE));
}

TEST_F(ApiTest, acl_memcpy2d_sync_forwards_inferred_direction)
{
    constexpr uint64_t dstPitch = 8U;
    constexpr uint64_t srcPitch = 6U;
    constexpr uint64_t width = 4U;
    constexpr uint64_t height = 2U;
    uint8_t dst[dstPitch * height] = {};
    const uint8_t src[srcPitch * height] = {};
    void* const dstPtr = dst;
    const void* const srcPtr = src;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MockAclMemcpy2dLocations(stream->Device_()->Driver_(), srcPtr, RT_MEMORY_LOC_HOST, dstPtr, RT_MEMORY_LOC_DEVICE);
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync)
        .expects(once())
        .with(eq(dstPtr), eq(dstPitch), eq(srcPtr), eq(srcPitch), eq(width), eq(height), eq(RT_MEMCPY_HOST_TO_DEVICE))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(
            dstPtr, dstPitch, srcPtr, srcPitch, width, height, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_SUCCESS);
}

TEST_F(ApiTest, acl_memcpy2d_async_pinned_host_uses_async_copy)
{
    constexpr uint64_t dstPitch = 8U;
    constexpr uint64_t srcPitch = 6U;
    constexpr uint64_t width = 4U;
    constexpr uint64_t height = 2U;
    constexpr rtMemcpyKind_t kind = RT_MEMCPY_HOST_TO_DEVICE;
    uint64_t copySize = width * height;
    uint8_t dst[dstPitch * height] = {};
    const uint8_t src[srcPitch * height] = {};
    void* const dstPtr = dst;
    const void* const srcPtr = src;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    Driver* const driver = device->Driver_();
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MockAclMemcpy2dLocations(driver, srcPtr, RT_MEMORY_LOC_HOST, dstPtr, RT_MEMORY_LOC_DEVICE);
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync).expects(never());
    MOCKER(Memcpy2DAsync)
        .expects(once())
        .with(eq(dstPtr), eq(dstPitch), eq(srcPtr), eq(srcPitch), eq(width), eq(height), eq(kind), outBoundP(&copySize))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            dstPtr, dstPitch, srcPtr, srcPitch, width, height, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_),
        ACL_SUCCESS);
}

TEST_F(ApiTest, acl_memcpy2d_async_pageable_host_synchronizes_before_copy)
{
    constexpr uint64_t dstPitch = 8U;
    constexpr uint64_t srcPitch = 6U;
    constexpr uint64_t width = 4U;
    constexpr uint64_t height = 2U;
    uint8_t dst[dstPitch * height] = {};
    const uint8_t src[srcPitch * height] = {};
    void* const dstPtr = dst;
    const void* const srcPtr = src;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    Driver* const driver = device->Driver_();
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MockAclMemcpy2dLocations(driver, srcPtr, RT_MEMORY_LOC_DEVICE, dstPtr, RT_MEMORY_LOC_UNREGISTERED);
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize)
        .expects(once())
        .with(eq(stream), eq(-1))
        .will(returnValue(RT_ERROR_NONE))
        .id("acl_memcpy2d_sync_stream");
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync)
        .expects(once())
        .with(eq(dstPtr), eq(dstPitch), eq(srcPtr), eq(srcPitch), eq(width), eq(height), eq(RT_MEMCPY_DEVICE_TO_HOST))
        .after("acl_memcpy2d_sync_stream")
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DAsync).expects(never());

    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            dstPtr, dstPitch, srcPtr, srcPitch, width, height, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_),
        ACL_SUCCESS);
}

TEST_F(ApiTest, acl_memcpy2d_async_pageable_host_skips_copy_on_sync_timeout)
{
    uint32_t dst = 0U;
    const uint32_t src = 1U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    Driver* const driver = device->Driver_();
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MockAclMemcpy2dLocations(driver, &src, RT_MEMORY_LOC_UNREGISTERED, &dst, RT_MEMORY_LOC_DEVICE);
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize)
        .expects(once())
        .with(eq(stream), eq(-1))
        .will(returnValue(RT_ERROR_STREAM_SYNC_TIMEOUT));
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DAsync).expects(never());

    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(&dst, 1U, &src, 1U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_),
        ACL_ERROR_RT_STREAM_SYNC_TIMEOUT);
}

TEST_F(ApiTest, acl_memcpy2d_invalid_dimensions_skip_pointer_lookup)
{
    uint32_t dst = 0U;
    const uint32_t src = 1U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    MOCKER_CPP_VIRTUAL(stream->Device_()->Driver_(), &Driver::PtrGetRealLocation).expects(never());
    constexpr uint64_t tooWide = RT_MAX_MEMCPY2D_WIDTH + 1U;

    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, 0U, &src, 1U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, 1U, &src, 0U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, 1U, &src, 2U, 2U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, 2U, &src, 1U, 2U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(
            &dst, 1U, &src, 1U, 1U, RT_MAX_MEMCPY2D_HEIGHT + 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, tooWide, &src, tooWide, tooWide, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_memcpy2d_pointer_lookup_failure_skips_copy)
{
    uint32_t dst = 0U;
    const uint32_t src = 1U;
    const void* const srcPtr = &src;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(device->Driver_(), &Driver::PtrGetRealLocation)
        .expects(exactly(2))
        .with(eq(srcPtr), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DAsync).expects(never());

    EXPECT_EQ(
        cce::runtime::AclMemcpy2d(&dst, 1U, srcPtr, 1U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(&dst, 1U, srcPtr, 1U, 1U, 1U, ACL_MEMCPY_DEFAULT, RT_MEMCPY_DEFAULT, stream_),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_memcpy2d_async_rejects_kind_not_allowed_for_pointer_locations)
{
    uint32_t dst = 0U;
    const uint32_t src = 1U;
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Device* const device = stream->Device_();
    Driver* const driver = device->Driver_();
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(device, &Device::IsSupportUserMem).stubs().will(returnValue(true));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetRunMode)
        .stubs()
        .will(returnValue(static_cast<uint32_t>(RT_RUN_MODE_ONLINE)));
    MockAclMemcpy2dLocations(driver, &src, RT_MEMORY_LOC_HOST, &dst, RT_MEMORY_LOC_UNREGISTERED);
    MOCKER_CPP_VIRTUAL(target, &Api::StreamSynchronize).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DSync).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::MemCopy2DAsync).expects(never());

    EXPECT_EQ(
        cce::runtime::AclMemcpy2dAsync(
            &dst, 1U, &src, 1U, 1U, 1U, ACL_MEMCPY_DEVICE_TO_DEVICE, RT_MEMCPY_DEVICE_TO_DEVICE, stream_),
        ACL_ERROR_RT_PARAM_INVALID);
}

// changed
TEST_F(ApiTest, memcpy2d_host_to_device_auto)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2d(devPtr, 100, hostPtr, 100, 10, 1, RT_MEMCPY_DEFAULT);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_async_success_coverage)
{
    void* hostPtr;
    void* devPtr;
    ApiImpl impl;
    ApiDecorator api(&impl);
    ApiErrorDecorator errApi(&impl);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemCopy2DAsync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MemCopy2DSync).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error = api.MemCopy2DAsync(devPtr, 100, hostPtr, 100, 10, 1, NULL, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = api.MemCopy2DSync(devPtr, 100, hostPtr, 100, 10, 1, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = errApi.MemCopy2DAsync(devPtr, 100, hostPtr, 100, 10, 1, NULL, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = errApi.MemCopy2DAsync(devPtr, 100, hostPtr, 100, 10, 1, NULL, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, memcpy2d_async_success_d2d)
{
    void* destPtr;
    void* srcPtr;
    rtError_t error = RT_ERROR_NONE;
    ApiImpl impl;

    rtStream_t stm;
    error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stm);

    error = impl.MemCopy2DAsync(destPtr, 150, srcPtr, 150, 0, 0, exeStream, RT_MEMCPY_DEVICE_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_async_host_to_device_cloud_device2host)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMallocHost(&hostPtr, 100, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemCopy2DAsync).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtMemcpy2dAsync(hostPtr, 100, devPtr, 100, 10, 1, RT_MEMCPY_DEVICE_TO_HOST, stream_);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_async_host_to_device_cloud_device2host_01)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMallocHost(&hostPtr, 100, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtMemcpy2DParams_t para;
    para.dst = hostPtr;
    para.dstPitch = 100;
    para.src = devPtr;
    para.srcPitch = 100;
    para.height = 10;
    para.width = 1;
    para.kind = RT_MEMCPY_KIND_DEVICE_TO_HOST;

    Api* api = Api::Instance();
    MOCKER_CPP_VIRTUAL(api, &Api::MemCopy2DAsync).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtsMemcpy2DAsync(&para, NULL, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_host_to_device_fail)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&hostPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 100, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy2d(devPtr, 100, hostPtr, 100, 10, 1, RT_MEMCPY_HOST_TO_HOST);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy2d_async_param_fail)
{
    rtError_t error;
    error = rtsMemcpy2DAsync(NULL, NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, ipc_memory_ex)
{
    rtError_t error;
    void* ptr1 = NULL;
    void* ptr2 = (void*)0x20000;
    void* ptr3 = (void*)0x10000;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t originType = Runtime::Instance()->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtSetDevice(0);
    NpuDriver* rawDrv = new NpuDriver();

    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::OpenIpcMem).stubs().will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMalloc(&ptr1, 128, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtIpcOpenMemory(&ptr2, "mem1");
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(ptr1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
    delete rawDrv;
}

TEST_F(ApiTest, GetDevArgsAddrForError)
{
    rtStream_t stm;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t originType = rtInstance->GetChipType();

    rtError_t error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    void *devArgsAddr = nullptr, *argsHandle = nullptr;
    error = rtGetDevArgsAddr(stm, &argsInfo, &devArgsAddr, &argsHandle);
    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
}

TEST_F(ApiTest, hdc_server_create)
{
    rtError_t error;
    rtHdcServer_t server = nullptr;

    error = rtHdcServerCreate(-1, RT_HDC_SERVICE_TYPE_DMP, &server);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
    error = rtHdcServerCreate(0, RT_HDC_SERVICE_TYPE_MAX, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_NONE));
    for (int32_t type = RT_HDC_SERVICE_TYPE_DMP; type < RT_HDC_SERVICE_TYPE_MAX; type++) {
        error = rtHdcServerCreate(0, static_cast<rtHdcServiceType_t>(type), &server);
        EXPECT_EQ(error, ACL_RT_SUCCESS);
    }

    GlobalMockObject::verify();

    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));
    for (int32_t type = RT_HDC_SERVICE_TYPE_DMP; type < RT_HDC_SERVICE_TYPE_MAX; type++) {
        error = rtHdcServerCreate(0, static_cast<rtHdcServiceType_t>(type), &server);
        EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
    }

    GlobalMockObject::verify();

    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    for (int32_t type = RT_HDC_SERVICE_TYPE_DMP; type < RT_HDC_SERVICE_TYPE_MAX; type++) {
        error = rtHdcServerCreate(0, static_cast<rtHdcServiceType_t>(type), &server);
        EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    }

    GlobalMockObject::verify();

    MOCKER(drvHdcServerCreate).stubs().will(returnValue(DRV_ERROR_SERVER_CREATE_FAIL));
    for (int32_t type = RT_HDC_SERVICE_TYPE_DMP; type < RT_HDC_SERVICE_TYPE_MAX; type++) {
        error = rtHdcServerCreate(0, static_cast<rtHdcServiceType_t>(type), &server);
        EXPECT_EQ(error, ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    }

    GlobalMockObject::verify();

    MOCKER(NpuDriver::HdcServerCreate).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    for (int32_t type = RT_HDC_SERVICE_TYPE_DMP; type < RT_HDC_SERVICE_TYPE_MAX; type++) {
        error = rtHdcServerCreate(0, static_cast<rtHdcServiceType_t>(type), &server);
        EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    }
}

TEST_F(ApiTest, hdc_server_destroy)
{
    rtError_t error;
    rtHdcServer_t server = (void*)&error;

    error = rtHdcServerDestroy(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvHdcServerDestroy)
        .stubs()
        .will(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_INVALID_DEVICE))
        .then(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_CLIENT_BUSY));
    error = rtHdcServerDestroy(server);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtHdcServerDestroy(server);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
    error = rtHdcServerDestroy(server);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtHdcServerDestroy(server);
    EXPECT_EQ(error, ACL_ERROR_RT_DRV_INTERNAL_ERROR);

    MOCKER(NpuDriver::HdcServerDestroy).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    error = rtHdcServerDestroy(server);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, hdc_session_connect)
{
    rtError_t error;
    rtHdcSession_t session = nullptr;
    rtHdcClient_t client = &error;

    error = rtHdcSessionConnect(0, 0, nullptr, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHdcSessionConnect(0, 0, client, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtHdcSessionConnect(0, -1, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);

    MOCKER(drvHdcSessionConnect)
        .stubs()
        .will(returnValue(DRV_ERROR_NONE))
        .then(returnValue(DRV_ERROR_INVALID_DEVICE))
        .then(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_OUT_OF_MEMORY))
        .then(returnValue(DRV_ERROR_SOCKET_CONNECT));
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_MEMORY_ALLOCATION);
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_DRV_INTERNAL_ERROR);

    MOCKER(NpuDriver::HdcSessionConnect).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    error = rtHdcSessionConnect(0, 0, client, &session);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, hdc_session_close)
{
    rtError_t error;
    rtHdcSession_t session = &error;

    error = rtHdcSessionClose(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvHdcSessionClose).stubs().will(returnValue(DRV_ERROR_NONE)).then(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtHdcSessionClose(session);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtHdcSessionClose(session);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(NpuDriver::HdcSessionClose).stubs().will(returnValue(RT_ERROR_DRV_NOT_SUPPORT));
    error = rtHdcSessionClose(session);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, mem_wait_record_task_02)
{
    rtError_t error;
    rtStream_t stream;
    void* devPtr;

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWrite(devPtr, 0, 0, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtsValueWait(devPtr, 0, 0, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, host_register_test)
{
    rtError_t error;
    int ptr = 10;
    void* devPtr = nullptr;

    ApiImplHostMemory apiImpl;
    ApiHostMemory* const api = &apiImpl;
    error = api->HostRegister(&ptr, 100, RT_HOST_REGISTER_MAPPED, &devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, memcpy_batch)
{
    rtError_t error;
    size_t failIdx = 0U;
    size_t sizes[] = {0U};
    error = rtsMemcpyBatch(nullptr, nullptr, sizes, 1, nullptr, nullptr, 0, &failIdx);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(ApiTest, memcpy_batch_async)
{
    rtError_t error;
    size_t failIdx = 0U;
    size_t sizes[] = {0U};
    error = rtsMemcpyBatchAsync(nullptr, nullptr, nullptr, sizes, 1, nullptr, nullptr, 0, &failIdx, stream_);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(ApiTest, ipc_set_notify_pid3)
{
    Notify notifyObj(0, 0);
    InitEmbeddedInnerHandle<Notify>(&notifyObj);
    rtNotify_t notify = reinterpret_cast<rtNotify_t>(notifyObj.GetInnerHandle());
    rtError_t error;
    int32_t pid[] = {1};
    int num = 1;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);
    error = rtsNotifySetImportPid(notify, nullptr, num);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, rtsNotifySetImportPid_ChipNotSupport)
{
    Notify notifyObj(0, 0);
    InitEmbeddedInnerHandle<Notify>(&notifyObj);
    rtNotify_t notify = reinterpret_cast<rtNotify_t>(notifyObj.GetInnerHandle());
    rtError_t error;
    int32_t pid[] = {1};
    int num = 1;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    rtChipType_t oldGlobalChipType = GlobalContainer::GetRtChipType();

    GlobalContainer::SetRtChipType(CHIP_MINI);
    rtInstance->SetChipType(CHIP_MINI);

    error = rtsNotifySetImportPid(notify, pid, num);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    GlobalContainer::SetRtChipType(oldGlobalChipType);
    rtInstance->SetChipType(oldChipType);
}

TEST_F(ApiTest, rts_notify_import_by_key_rejects_flag_above_uint32_max)
{
    rtNotify_t notify = nullptr;
    const uint64_t flag = static_cast<uint64_t>(UINT32_MAX) + 1ULL;
    MOCKER(rtIpcOpenNotifyWithFlag).expects(never());

    EXPECT_EQ(rtsNotifyImportByKey(&notify, "key", flag), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(notify, nullptr);
}

TEST_F(ApiTest, rts_ipc_open_with_flag_succ)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t phyDevId;
    uint32_t tsId;
    uint32_t notifyId;
    rtNotifyPhyInfo notifyInfo;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t originType = rtInstance->GetChipType();

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::IpcOpenNotify).stubs().will(invoke(IpcOpenNotifyStubSucc));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetNotifyPhyInfo).stubs().will(invoke(GetNotifyPhyInfoStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::NotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));

    rtNotify_t notify2 = nullptr;
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    error = rtsNotifyImportByKey(&notify2, "aaaa", 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    if (error != ACL_RT_SUCCESS) {
        rtInstance->SetChipType(originType);
        GlobalContainer::SetRtChipType(originType);
        return;
    }
    error = rtNotifyGetPhyInfo(notify2, &phyDevId, &tsId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(phyDevId, 1);
    EXPECT_EQ(tsId, 2);
    error = rtNotifyGetPhyInfoExt(notify2, &notifyInfo);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtNotifyDestroy(notify2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    rtInstance->SetChipType(originType);
    GlobalContainer::SetRtChipType(originType);
}

TEST_F(ApiTest, rtMallocPysical)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtDrvMemHandle handVal;
    rtDrvMemProp_t prop = {};
    prop.mem_type = 1;
    prop.pg_type = 2;
    rtDrvMemHandle* handle = &handVal;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    rtInstance->SetIsSupport1GHugePage(false);
    error = rtMallocPhysical(handle, 0, &prop, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rts_memset_sync)
{
    rtError_t error;
    void* devPtr;
    rtMallocConfig_t* p = nullptr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, p);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemset(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_memset_async)
{
    rtError_t error;
    void* devPtr;
    void* tmp_devPtr = (void*)0x10000000;

    error = rtsMemsetAsync(NULL, 60, 0, 60, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtMallocConfig_t* p = nullptr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, p);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsMemsetAsync(devPtr, 60, 0, 60, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_memset_async_sdma)
{
    rtError_t error;
    void* devPtr;
    rtMallocConfig_t* p = nullptr;
    error = rtsMalloc(&devPtr, 60, RT_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, p);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stm, nullptr);
    const DevProperties origProps = stm->Device_()->GetDevProperties();
    DevProperties sdmaProps = origProps;
    sdmaProps.memsetTaskSupport = MemsetTaskSupportType::MEMSET_TASK_SUPPORT;
    stm->Device_()->RefreshDevProperties(sdmaProps);
    struct SdmaPropGuard {
        Stream* s;
        const DevProperties& p;
        ~SdmaPropGuard() { s->Device_()->RefreshDevProperties(p); }
    } propGuard{stm, origProps};

    error = rtsMemsetAsync(devPtr, 60, 1, 60, stream_);
    EXPECT_EQ(error, 207000);

    stm->Device_()->RefreshDevProperties(origProps);
    error = rtsMemsetAsync(devPtr, 60, 1, 60, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsLabelSwitchListCreate)
{
    rtError_t error;
    const size_t labelNum = 65535U;
    rtLabel_t label[labelNum];
    rtLabel_t labelInfo[labelNum];
    for (size_t i = 0; i < labelNum; i++) {
        error = rtsLabelCreate(&label[i]);
        EXPECT_EQ(error, RT_ERROR_NONE);
        labelInfo[i] = label[i];
    }
    rtLabel_t labelTmp;
    error = rtsLabelCreate(&labelTmp); // 超规格
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    void* labelList = nullptr;
    error = rtsLabelSwitchListCreate(nullptr, labelNum, &labelList);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsLabelSwitchListCreate(&labelInfo[0], 0U, &labelList);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsLabelSwitchListCreate(&labelInfo[0], 65536U, &labelList);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsLabelSwitchListCreate(&labelInfo[0], labelNum, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtsLabelSwitchListCreate(&labelInfo[0], labelNum, &labelList);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLabelSwitchListDestroy(labelList);
    EXPECT_EQ(error, RT_ERROR_NONE);
    for (size_t i = 0; i < labelNum; i++) {
        error = rtsLabelDestroy(label[i]);
        EXPECT_EQ(error, RT_ERROR_NONE);
    }
}

TEST_F(ApiTest, rtsLabelSwitchByIndex)
{
    typedef void* rtAddr_t;
    typedef struct {
        uint32_t* hostAddr = nullptr;
        uint32_t* devAddr = nullptr;
    } memUnit;

    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    Profiler* profiler = new Profiler(oldApi_);
    profiler->Init();

    rtStream_t streamExe;
    rtStream_t stream[2];
    rtError_t error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[0], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[1], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtLabel_t label[3];
    error = rtsLabelCreate(&label[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelCreate(&label[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelCreate(&label[2]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream[0], 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, stream[1], 0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* args[] = {&error, NULL};
    error = rtsLabelSet(label[0], stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelSet(label[1], stream[1]);
    ;
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const uint32_t ptrMemSize = 4;
    memUnit memPtr;
    error = rtMallocHost((void**)&memPtr.hostAddr, ptrMemSize, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    *(uint32_t*)memPtr.hostAddr = 1;
    error = rtMalloc((void**)&memPtr.devAddr, ptrMemSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemcpy(memPtr.devAddr, ptrMemSize, memPtr.hostAddr, ptrMemSize, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtLabel_t labelInfo[2];
    labelInfo[0] = label[0];
    labelInfo[1] = label[1];
    const uint32_t labelMax = 2;
    const uint32_t labelMemSize = sizeof(rtLabelDevInfo) * labelMax;
    memUnit labelPtr;
    error = rtMalloc((void**)&labelPtr.devAddr, ptrMemSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    void* labelList = nullptr;
    error = rtsLabelSwitchListCreate(&labelInfo[0], labelMax, &labelList);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLabelSwitchByIndex((void*)memPtr.devAddr, labelMax, labelList, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelGotoEx(label[2], stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileDecorator_->LabelGotoEx(
        rt_ut::UnwrapOrNull<Label>(label[2]), rt_ut::UnwrapOrNull<Stream>(stream[0]));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelSet(label[2], stream[0]);
    ;
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelExecute(model, streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(labelPtr.devAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtFree(memPtr.devAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtFreeHost(memPtr.hostAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelUnbindStream(model, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelDestroy(label[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelDestroy(label[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelDestroy(label[2]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsLabelSwitchListDestroy(labelList);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
    delete profiler;
}

TEST_F(ApiTest, rtSetProfDirEx)
{
    rtError_t error = rtSetProfDirEx(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtSetDeviceSatMode)
{
    rtError_t ret;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_SATURATION);
    EXPECT_EQ(ret, ACL_RT_SUCCESS);

    ret = rtSetDeviceSatMode(RT_OVERFLOW_MODE_INFNAN);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtsGetInterCoreSyncAddr)
{
    rtError_t error;
    uint64_t addr;
    uint32_t len;
    error = rtsGetInterCoreSyncAddr(&addr, &len);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsGetHardwareSyncAddr)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtError_t error;
    void* addr = nullptr;
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    error = rtsGetHardwareSyncAddr(&addr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtGetC2cCtrlAddr)
{
    rtError_t error;
    uint64_t addr;
    uint32_t len;
    error = rtGetC2cCtrlAddr(&addr, &len);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtGetC2cCtrlAddr_david)
{
    rtError_t error;
    uint64_t addr;
    uint32_t len;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DAVID);
    GlobalContainer::SetRtChipType(CHIP_DAVID);

    error = rtGetC2cCtrlAddr(&addr, &len);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtLabelSwitchByIndex)
{
    typedef void* rtAddr_t;
    typedef struct {
        uint32_t* hostAddr = nullptr;
        uint32_t* devAddr = nullptr;
    } memUnit;

    char function;
    void* binHdl = nullptr;
    rtDevBinary_t master_bin;
    master_bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    master_bin.version = 2;
    master_bin.data = (void*)elf_o;
    master_bin.length = elf_o_len;
    rtError_t error3 = rtDevBinaryRegister(&master_bin, &binHdl);
    EXPECT_EQ(error3, RT_ERROR_NONE);
    rtError_t error4 = rtFunctionRegister(binHdl, &function, "foo", nullptr, 0);
    EXPECT_EQ(error4, RT_ERROR_NONE);

    Api* oldApi_ = const_cast<Api*>(Runtime::runtime_->api_);
    Profiler* profiler = new Profiler(oldApi_);
    profiler->Init();

    rtStream_t streamExe;
    rtStream_t stream[2];
    rtError_t error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[0], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[1], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtLabel_t label[3];
    error = rtLabelCreateV2(&label[0], model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label[1], model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label[2], model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream[0], 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, stream[1], 0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* args[] = {&error, NULL};
    error = rtLabelSet(label[0], stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelSet(label[1], stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    const uint32_t ptrMemSize = 4;
    memUnit memPtr;
    error = rtMallocHost((void**)&memPtr.hostAddr, ptrMemSize, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    *(uint32_t*)memPtr.hostAddr = 1;
    error = rtMalloc((void**)&memPtr.devAddr, ptrMemSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemcpy(memPtr.devAddr, ptrMemSize, memPtr.hostAddr, ptrMemSize, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtLabel_t labelInfo[2];
    labelInfo[0] = label[0];
    labelInfo[1] = label[1];
    const uint32_t labelMax = 2;
    const uint32_t labelMemSize = sizeof(rtLabelDevInfo) * labelMax;
    memUnit labelPtr;
    error = rtMalloc((void**)&labelPtr.devAddr, labelMemSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelListCpy(&labelInfo[0], labelMax, (void*)labelPtr.devAddr, labelMemSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Label* realLabelInfo[2] = {rt_ut::UnwrapOrNull<Label>(labelInfo[0]), rt_ut::UnwrapOrNull<Label>(labelInfo[1])};
    error =
        profiler->apiProfileDecorator_->LabelListCpy(realLabelInfo, labelMax, (void*)labelPtr.devAddr, labelMemSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelSwitchByIndex((void*)memPtr.devAddr, labelMax, (void*)labelPtr.devAddr, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = profiler->apiProfileDecorator_->LabelSwitchByIndex(
        (void*)memPtr.devAddr, labelMax, (void*)labelPtr.devAddr, rt_ut::UnwrapOrNull<Stream>(stream[0]));
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelGotoEx(label[2], stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileDecorator_->LabelGotoEx(
        rt_ut::UnwrapOrNull<Label>(label[2]), rt_ut::UnwrapOrNull<Stream>(stream[0]));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunch(&function, 1, (void*)args, sizeof(args), NULL, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelSet(label[2], stream[0]);
    ;
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelExecute(model, streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamSynchronize(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(labelPtr.devAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtFree(memPtr.devAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtFreeHost(memPtr.hostAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelUnbindStream(model, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[2]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtDevBinaryUnRegister(binHdl);
    delete profiler;
}

TEST_F(ApiTest, rtQueryDevPid)
{
    uint32_t dst = (uint32_t)DEVDRV_PROCESS_CP1;
    EXPECT_EQ(RT_DEV_PROCESS_CP1, dst);
    dst = (uint32_t)DEVDRV_PROCESS_CP2;
    EXPECT_EQ(RT_DEV_PROCESS_CP2, dst);
    dst = (uint32_t)DEVDRV_PROCESS_DEV_ONLY;
    EXPECT_EQ(RT_DEV_PROCESS_DEV_ONLY, dst);
    dst = (uint32_t)DEVDRV_PROCESS_QS;
    EXPECT_EQ(RT_DEV_PROCESS_QS, dst);

    EXPECT_EQ(PROCESS_SIGN_LENGTH, RT_DEV_PROCESS_SIGN_LENGTH);

    dst = (uint32_t)ONLY;
    EXPECT_EQ(RT_SCHEDULE_POLICY_ONLY, dst);
    dst = (uint32_t)FIRST;
    EXPECT_EQ(RT_SCHEDULE_POLICY_FIRST, dst);

    // normal
    rtBindHostpidInfo_t info = {0};
    pid_t devPid = 0;
    rtError_t error = rtQueryDevPid(&info, &devPid);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtQueryDevPid(nullptr, &devPid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtQueryDevPid(&info, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueryDevpid).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtQueryDevPid(&info, &devPid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufInit)
{
    EXPECT_EQ(RT_MEM_BUFF_MAX_CFG_NUM, BUFF_MAX_CFG_NUM);

    // normal
    rtMemBuffCfg_t cfg = {{0}};
    rtError_t error = rtMbufInit(&cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMbufInit(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halBuffInit).stubs().will(returnValue(code));
    error = rtMbufInit(&cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufAlloc)
{
    // normal
    rtMbufPtr_t mbuf = nullptr;
    rtError_t error = rtMbufAlloc(&mbuf, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufAlloc(nullptr, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufAlloc).stubs().will(returnValue(code));
    error = rtMbufAlloc(&mbuf, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufAllocEx_malloc)
{
    // normal
    rtMbufPtr_t mbuf = nullptr;
    rtError_t error = rtMbufAllocEx(&mbuf, 1, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMbufAllocEx(&mbuf, 1, 3, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // invalid parameter
    error = rtMbufAllocEx(nullptr, 1, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufAlloc).stubs().will(returnValue(code));
    error = rtMbufAllocEx(&mbuf, 1, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufBuild)
{
    // normal
    rtMbufPtr_t mbuf = nullptr;
    const uint64_t alloc_size = 100;
    void* buff = malloc(alloc_size);
    rtError_t error = rtMbufBuild(buff, alloc_size, &mbuf);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufBuild(nullptr, alloc_size, &mbuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufBuild).stubs().will(returnValue(code));
    error = rtMbufBuild(buff, alloc_size, &mbuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    free(buff);
}

TEST_F(ApiTest, rtMbufUnBuild)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    uint64_t alloc_size_free = 0U;
    void* buff = nullptr;
    rtError_t error = rtMbufUnBuild(mbuf, &buff, &alloc_size_free);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufUnBuild(nullptr, &buff, &alloc_size_free);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufUnBuild).stubs().will(returnValue(code));
    error = rtMbufUnBuild(mbuf, &buff, &alloc_size_free);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufAllocEx_malloc_ex)
{
    // normal
    rtMbufPtr_t mbuf = nullptr;
    rtError_t error = rtMbufAllocEx(&mbuf, 1, 1, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufAllocEx(nullptr, 1, 1, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufAllocEx).stubs().will(returnValue(code));
    error = rtMbufAllocEx(&mbuf, 1, 1, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufFree)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    rtError_t error = rtMbufFree(mbuf);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufFree(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufFree).stubs().will(returnValue(code));
    error = rtMbufFree(mbuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufSetDataLen)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    rtError_t error = rtMbufSetDataLen(mbuf, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufSetDataLen(nullptr, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufSetDataLen).stubs().will(returnValue(code));
    error = rtMbufSetDataLen(mbuf, 1);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufGetDataLen)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    uint64_t size = 0U;
    rtError_t error = rtMbufGetDataLen(mbuf, &size);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufGetDataLen(nullptr, &size);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtMbufGetDataLen(mbuf, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufGetDataLen).stubs().will(returnValue(code));
    error = rtMbufGetDataLen(mbuf, &size);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufGetBuffAddr)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    void* buff = nullptr;
    rtError_t error = rtMbufGetBuffAddr(mbuf, &buff);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufGetBuffAddr(nullptr, &buff);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufGetBuffAddr(mbuf, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufGetBuffAddr).stubs().will(returnValue(code));
    error = rtMbufGetBuffAddr(mbuf, &buff);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufGetBuffSize)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    uint64_t totalSize = 0;
    rtError_t error = rtMbufGetBuffSize(mbuf, &totalSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufGetBuffSize(nullptr, &totalSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufGetBuffSize(mbuf, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufGetBuffSize).stubs().will(returnValue(code));
    error = rtMbufGetBuffSize(mbuf, &totalSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufGetPrivInfo)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    void* priv = nullptr;
    uint64_t size = 0;
    rtError_t error = rtMbufGetPrivInfo(mbuf, &priv, &size);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufGetPrivInfo(nullptr, &priv, &size);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufGetPrivInfo(mbuf, nullptr, &size);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufGetPrivInfo(mbuf, &priv, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufCopyBufRef)
{
    // normal
    rtMbufPtr_t mbuf = (rtMbufPtr_t)1;
    rtMbufPtr_t newMbuf = (rtMbufPtr_t)2;
    rtError_t error = rtMbufCopyBufRef(mbuf, &newMbuf);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufCopyBufRef(nullptr, &newMbuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufCopyBufRef(mbuf, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufChainAppend)
{
    // normal
    rtMbufPtr_t memBufChainHead = (rtMbufPtr_t)1;
    rtMbufPtr_t memBuf = (rtMbufPtr_t)2;
    rtError_t error = rtMbufChainAppend(memBufChainHead, memBuf);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufChainAppend(nullptr, memBuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufChainAppend(memBufChainHead, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufChainAppend).stubs().will(returnValue(code));
    error = rtMbufChainAppend(memBufChainHead, memBuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufChainGetMbufNum)
{
    // normal
    rtMbufPtr_t memBufChainHead = (rtMbufPtr_t)1;
    uint32_t num = 0;
    rtError_t error = rtMbufChainGetMbufNum(memBufChainHead, &num);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufChainGetMbufNum(nullptr, &num);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufChainGetMbufNum(memBufChainHead, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufChainGetMbufNum).stubs().will(returnValue(code));
    error = rtMbufChainGetMbufNum(memBufChainHead, &num);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMbufChainGetMbuf)
{
    // normal
    rtMbufPtr_t memBufChainHead = (rtMbufPtr_t)1;
    rtMbufPtr_t memBuf = (rtMbufPtr_t)2;
    rtError_t error = rtMbufChainGetMbuf(memBufChainHead, 0, &memBuf);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMbufChainGetMbuf(nullptr, 0, &memBuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMbufChainGetMbuf(memBufChainHead, 0, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halMbufChainGetMbuf).stubs().will(returnValue(code));
    error = rtMbufChainGetMbuf(memBufChainHead, 0, &memBuf);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtLabelListCpyV2)
{
    rtError_t error;
    rtContext_t ctx;
    error = rtCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Device* device = (Device*)((Context*)ctx)->Device_();
    device->SetTschVersion(2);

    typedef struct {
        uint32_t* hostAddr = nullptr;
        uint32_t* devAddr = nullptr;
    } memUnit;
    rtLabel_t label[3];
    const uint32_t ptrMemSize = 4;

    rtStream_t streamExe;
    rtStream_t stream[2];
    error = rtStreamCreate(&streamExe, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[0], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamCreateWithFlags(&stream[1], 5, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelCreateV2(&label[0], model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label[1], model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelCreateV2(&label[2], model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, stream[0], 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelBindStream(model, stream[1], 0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtLabel_t labelInfo1[2];
    labelInfo1[0] = label[0];
    labelInfo1[1] = label[1];
    const uint32_t labelMax1 = 2;
    memUnit labelPtr;
    const uint32_t labelMemSize1 = sizeof(rtLabelDevInfo) * labelMax1;
    error = rtMalloc((void**)&labelPtr.devAddr, ptrMemSize, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelListCpy(&labelInfo1[0], labelMax1, (void*)labelPtr.devAddr, labelMemSize1);
    EXPECT_NE(error, RT_ERROR_NONE);

    void* args[] = {&error, NULL};
    error = rtLabelSet(label[0], stream[1]);
    ;
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtLabelSet(label[1], stream[1]);
    ;
    EXPECT_NE(error, RT_ERROR_NONE);

    rtLabel_t labelInfo[2];
    labelInfo[0] = label[0];
    labelInfo[1] = label[1];
    const uint32_t labelMax = 2;
    const uint32_t labelMemSize = sizeof(rtLabelDevInfo) * labelMax;
    error = rtLabelListCpy(&labelInfo[0], labelMax, (void*)labelPtr.devAddr, labelMemSize);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtFree(labelPtr.devAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelUnbindStream(model, stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelUnbindStream(model, stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtLabelDestroy(label[2]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[0]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream[1]);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(streamExe);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemQueueInitQS)
{
    char grpName[] = "group_name";
    // normal
    rtError_t error = rtMemQueueInitQS(0, grpName);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemQueueInitFlowGw)
{
    rtInitFlowGwInfo_t info = {nullptr, 0};
    // normal
    rtError_t error = rtMemQueueInitFlowGw(0, &info);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemQueueCreate)
{
    EXPECT_EQ(RT_MQ_MAX_NAME_LEN, QUEUE_MAX_STR_LEN);
    uint32_t workMode = (uint32_t)QUEUE_MODE_PUSH;
    EXPECT_EQ(RT_MQ_MODE_PUSH, workMode);
    workMode = (uint32_t)QUEUE_MODE_PULL;
    EXPECT_EQ(RT_MQ_MODE_PULL, workMode);

    rtMemQueueAttr_t attr;
    memset_s(&attr, sizeof(attr), 0, sizeof(attr));
    attr.depth = RT_MQ_DEPTH_MIN;
    uint32_t qid = 0;
    // normal
    rtError_t error = rtMemQueueCreate(0, &attr, &qid);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid param
    error = rtMemQueueCreate(0, nullptr, &qid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemQueueCreate(0, &attr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    attr.depth = 0;
    error = rtMemQueueCreate(0, &attr, &qid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    attr.depth = RT_MQ_DEPTH_MIN;
}

TEST_F(ApiTest, rtMemQueueDestroy)
{
    // normal
    rtError_t error = rtMemQueueDestroy(0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halQueueDestroy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueDestroy(0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueInit)
{
    // normal
    rtError_t error = rtMemQueueInit(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDefaultDeviceId(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtMemQueueInit(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halGetAPIVersion).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE)).then(invoke(halGetAPIVersionStub));
    error = rtMemQueueInit(0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtMemQueueInit(0);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtMemQueueEnQueue)
{
    // normal
    uint64_t value = 0;
    rtError_t error = rtMemQueueEnQueue(0, 0, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueEnQueue(0, 0, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueEnQueue).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueEnQueue(0, 0, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueDeQueue)
{
    // normal
    void* value = nullptr;
    rtError_t error = rtMemQueueDeQueue(0, 0, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueDeQueue(0, 0, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueDeQueue).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueDeQueue(0, 0, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueuePeek)
{
    // normal
    size_t value = 0;
    rtError_t error = rtMemQueuePeek(0, 0, &value, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueuePeek(0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueuePeek).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueuePeek(0, 0, &value, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueEnQueueBuff)
{
    // normal
    rtMemQueueBuff_t buff = {nullptr};
    rtError_t error = rtMemQueueEnQueueBuff(0, 0, &buff, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueEnQueueBuff(0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueEnQueueBuff).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueEnQueueBuff(0, 0, &buff, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueEnQueueBuff_QueueFull)
{
    // queue full
    rtMemQueueBuff_t buff = {nullptr};
    MOCKER(halQueueEnQueueBuff).stubs().will(returnValue(DRV_ERROR_QUEUE_FULL));
    rtError_t error = rtMemQueueEnQueueBuff(0, 0, &buff, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_QUEUE_FULL);
}

TEST_F(ApiTest, rtMemQueueEnQueueBuff_128)
{
    // normal
    rtMemQueueBuff_t queueBuf = {nullptr, 0, nullptr, 0};
    int32_t dataTmp = 0;
    rtMemQueueBuffInfo tmpInfo = {&dataTmp, sizeof(dataTmp)};
    std::vector<rtMemQueueBuffInfo> queueBufInfoVec;
    for (size_t i = 0U; i < 130; ++i) {
        queueBufInfoVec.push_back(tmpInfo);
    }
    queueBuf.buffCount = queueBufInfoVec.size();
    queueBuf.buffInfo = queueBufInfoVec.data();
    rtError_t error = rtMemQueueEnQueueBuff(0, 0, &queueBuf, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    queueBufInfoVec[0].len = SIZE_MAX;
    queueBufInfoVec[1].len = 1U;
    error = rtMemQueueEnQueueBuff(0, 0, &queueBuf, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    queueBufInfoVec[0].len = sizeof(dataTmp);
    queueBufInfoVec[1].len = sizeof(dataTmp);
    MOCKER(drvMemcpy).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueEnQueueBuff(0, 0, &queueBuf, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueDeQueueBuff)
{
    // normal
    rtMemQueueBuff_t buff = {nullptr};
    rtError_t error = rtMemQueueDeQueueBuff(0, 0, &buff, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueDeQueueBuff(0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueDeQueueBuff).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueDeQueueBuff(0, 0, &buff, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueQueryInfo)
{
    // normal
    rtMemQueueInfo_t queInfo = {0};
    rtError_t error = rtMemQueueQueryInfo(0, 0, &queInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueQueryInfo(0, 0, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueQueryInfo).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueQueryInfo(0, 0, &queInfo);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueQuery)
{
    rtMemQueueQueryCmd_t queryCmd = (rtMemQueueQueryCmd_t)QUEUE_QUERY_QUE_ATTR_OF_CUR_PROC;
    EXPECT_EQ(RT_MQ_QUERY_QUE_ATTR_OF_CUR_PROC, queryCmd);
    queryCmd = (rtMemQueueQueryCmd_t)QUEUE_QUERY_QUES_OF_CUR_PROC;
    EXPECT_EQ(RT_MQ_QUERY_QUES_OF_CUR_PROC, queryCmd);

    // normal
    rtMemQueueBuff_t buff = {nullptr};
    rtMemQueueQueryCmd_t cmd = RT_MQ_QUERY_QUE_ATTR_OF_CUR_PROC;
    rtMemQueueShareAttr_t attr = {0};
    uint32_t qid = 0;
    uint32_t outLen = sizeof(attr);
    rtError_t error = rtMemQueueQuery(0, cmd, &qid, sizeof(qid), &attr, &outLen);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtMemQueueQueryCmd_t tmpCmd = RT_MQ_QUERY_QUES_ATTR_ENTITY_TYPE;
    uint32_t tmpOutLen = sizeof(uint32_t);
    uint32_t tmpOutInfo = 0U;
    error = rtMemQueueQuery(0, tmpCmd, &qid, sizeof(qid), &tmpOutInfo, &tmpOutLen);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueQuery(0, cmd, nullptr, sizeof(qid), &attr, &outLen);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemQueueQuery(0, cmd, &qid, sizeof(qid), nullptr, &outLen);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemQueueQuery(0, cmd, &qid, sizeof(qid), &attr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halQueueQuery).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueQuery(0, cmd, &qid, sizeof(qid), &attr, &outLen);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueAttach)
{
    // normal
    rtError_t error = rtMemQueueAttach(0, 0, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(halQueueAttach).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemQueueAttach(0, 0, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpAddProc)
{
    // normal
    rtMemGrpShareAttr_t attr = {0};
    const char* name = "grp0";
    int32_t pid = 0;
    rtError_t error = rtMemGrpAddProc(name, pid, &attr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpAddProc(nullptr, pid, &attr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemGrpAddProc(name, pid, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpAddProc).stubs().will(returnValue(code));
    error = rtMemGrpAddProc(name, pid, &attr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpAttach)
{
    // normal
    const char* name = "grp0";
    int32_t timeout = 0;
    rtError_t error = rtMemGrpAttach(name, timeout);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpAttach(nullptr, timeout);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpAttach).stubs().will(returnValue(code));
    error = rtMemGrpAttach(name, timeout);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpCacheAlloc)
{
    // normal
    rtMemGrpCacheAllocPara para = {};
    const int32_t devId = 0;
    const char* name = "grp0";
    rtError_t error = rtMemGrpCacheAlloc(name, devId, &para);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpCacheAlloc(nullptr, devId, &para);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemGrpCacheAlloc(name, devId, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpCacheAlloc).stubs().will(returnValue(code));
    error = rtMemGrpCacheAlloc(name, devId, &para);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueSet)
{
    // normal
    rtMemQueueSetInputPara para = {};
    rtError_t error = rtMemQueueSet(0, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, &para);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueSet(0, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halQueueSet).stubs().will(returnValue(code));
    error = rtMemQueueSet(0, RT_MQ_QUEUE_ENABLE_LOCAL_QUEUE, &para);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpCreate)
{
    // normal
    rtMemGrpConfig_t cfg = {0};
    const char* name = "grp0";
    rtError_t error = rtMemGrpCreate(name, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpCreate(nullptr, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemGrpCreate(name, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpCreate).stubs().will(returnValue(code));
    error = rtMemGrpCreate(name, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpQuery)
{
    uint32_t value = (uint32_t)GRP_QUERY_GROUPS_OF_PROCESS;
    EXPECT_EQ(RT_MEM_GRP_QUERY_GROUPS_OF_PROCESS, value);
    EXPECT_EQ(RT_MEM_GRP_NAME_LEN, BUFF_GRP_NAME_LEN);

    // normal
    rtMemGrpQueryInput_t input;
    input.cmd = RT_MEM_GRP_QUERY_GROUPS_OF_PROCESS;
    input.grpQueryByProc.pid = 0;
    rtMemGrpOfProc_t proc[5];
    memset_s(&proc, sizeof(proc), 0, sizeof(proc));
    rtMemGrpQueryOutput_t output;
    output.maxNum = 5;
    output.groupsOfProc = &proc[0];
    output.resultNum = 0;
    rtError_t error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpQuery(nullptr, &output);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemGrpQuery(&input, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpQuery).stubs().will(returnValue(code));
    error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemGrpQuery_addrInfo)
{
    // normal
    rtMemGrpQueryInput_t input;
    input.cmd = RT_MEM_GRP_QUERY_GROUP_ADDR_INFO;
    input.grpQueryGroupAddrPara.devId = 0;

    rtMemGrpQueryGroupAddrInfo_t addrInfo;
    memset_s(&addrInfo, sizeof(addrInfo), 0, sizeof(addrInfo));

    rtMemGrpQueryOutput_t output;
    output.maxNum = 1;
    output.groupAddrInfo = &addrInfo;
    output.resultNum = 0;
    rtError_t error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemGrpQuery_addrInfo_maxGrp)
{
    rtMemGrpQueryInput_t input;
    input.cmd = RT_MEM_GRP_QUERY_GROUP_ADDR_INFO;
    input.grpQueryGroupAddrPara.devId = 0;

    const std::unique_ptr<rtMemGrpQueryGroupAddrInfo_t[]> addrInfo(new (std::nothrow)
                                                                       rtMemGrpQueryGroupAddrInfo_t[BUFF_GRP_MAX_NUM]);
    memset_s(
        reinterpret_cast<rtMemGrpQueryGroupAddrInfo_t*>(addrInfo.get()),
        sizeof(rtMemGrpQueryGroupAddrInfo_t) * BUFF_GRP_MAX_NUM, 0x0,
        sizeof(rtMemGrpQueryGroupAddrInfo_t) * BUFF_GRP_MAX_NUM);

    rtMemGrpQueryOutput_t output;
    output.maxNum = BUFF_GRP_MAX_NUM + 1U;
    output.groupAddrInfo = reinterpret_cast<rtMemGrpQueryGroupAddrInfo_t*>(addrInfo.get());
    output.resultNum = 0U;
    unsigned int outLen = (sizeof(GrpQueryGroupAddrInfo) * (BUFF_GRP_MAX_NUM + 1U));
    MOCKER(halGrpQuery)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any(), mockcpp::any(), outBoundP(&outLen, sizeof(outLen)))
        .will(returnValue(RT_ERROR_NONE));
    rtError_t error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemGrpQuery_grpId)
{
    uint32_t value = (uint32_t)GRP_QUERY_GROUP_ID;
    EXPECT_EQ(RT_MEM_GRP_QUERY_GROUP_ID, value);
    EXPECT_EQ(RT_MEM_GRP_NAME_LEN, BUFF_GRP_NAME_LEN);

    // normal
    rtMemGrpQueryInput_t input;
    input.cmd = GRP_QUERY_GROUP_ID;
    strcpy(input.grpQueryGroupId.grpName, "test name");
    rtMemGrpQueryGroupIdInfo_t proc[5];
    memset_s(&proc, sizeof(proc), 0, sizeof(proc));
    rtMemGrpQueryOutput_t output;
    output.maxNum = 5;
    output.groupIdInfo = &proc[0];
    output.resultNum = 0;
    rtError_t error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemGrpQuery(nullptr, &output);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemGrpQuery(&input, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    int32_t code = (int32_t)DRV_ERROR_INVALID_VALUE;
    MOCKER(halGrpQuery).stubs().will(returnValue(code));
    error = rtMemGrpQuery(&input, &output);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtMemQueueGetQidByName)
{
    int32_t device = 0;
    char name[] = "buffer_group";
    uint32_t qid = 0;

    rtError_t error = rtMemQueueGetQidByName(device, name, &qid);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid parameter
    error = rtMemQueueGetQidByName(device, nullptr, &qid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtMemQueueGetQidByName(device, name, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    drvError_t code = DRV_ERROR_INVALID_VALUE;
    MOCKER(halQueueGetQidbyName).stubs().will(returnValue(code));
    error = rtMemQueueGetQidByName(device, name, &qid);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtQueueSubscribe)
{
    int32_t device = 0;
    uint32_t qid = 0;
    uint32_t groupId = 1;
    int type = 2; // QUEUE_TYPE

    MOCKER(NpuDriver::QueueSubscribe).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    rtError_t error = rtQueueSubscribe(device, qid, groupId, type);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtQueueSubF2NFEvent)
{
    int32_t device = 0;
    uint32_t qid = 0;
    uint32_t groupId = 1;

    MOCKER(NpuDriver::QueueSubF2NFEvent).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    rtError_t error = rtQueueSubF2NFEvent(device, qid, groupId);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtGetTsMemType)
{
    uint32_t memType = 0U;
    memType = rtGetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, 1024U);

    EXPECT_EQ(memType, RT_MEMORY_HBM);
}

TEST_F(ApiTest, rtProfilingCommandHandle)
{
    void* data = malloc(8);
    uint32_t len = 8;

    rtError_t error = rtProfilingCommandHandle(0, data, len);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    error = rtProfilingCommandHandle(1, data, len);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    free(data);
}

TEST_F(ApiTest, rtProfilingCommandHandle_02)
{
    rtProfCommandHandle_t profilerConfig;
    memset_s(&profilerConfig, sizeof(rtProfCommandHandle_t), 0, sizeof(rtProfCommandHandle_t));
    profilerConfig.type = PROF_COMMANDHANDLE_TYPE_START;
    profilerConfig.profSwitch = 1;
    profilerConfig.devNums = 1;
    rtError_t error =
        rtProfilingCommandHandle(PROF_CTRL_SWITCH, (void*)(&profilerConfig), sizeof(rtProfCommandHandle_t));
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtProfilingCommandHandle_03)
{
    rtProfCommandHandle_t profilerConfig;
    memset_s(&profilerConfig, sizeof(rtProfCommandHandle_t), 0, sizeof(rtProfCommandHandle_t));
    profilerConfig.type = PROF_COMMANDHANDLE_TYPE_STOP;
    profilerConfig.profSwitch = 1;
    profilerConfig.devNums = 1;
    rtError_t error =
        rtProfilingCommandHandle(PROF_CTRL_SWITCH, (void*)(&profilerConfig), sizeof(rtProfCommandHandle_t));
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtProfilerInit)
{
    rtError_t error = rtProfilerInit(nullptr, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtProfilerConfig)
{
    rtError_t error;
    uint16_t type = 0;

    error = rtProfilerConfig(type);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtsFreeAddress_null)
{
    rtError_t error;
    error = rtsMemFreePhysical(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsMemFreeAddress(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_st_notify_with_flag_notsupport)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;

    error = rtNotifyCreateWithFlag(device_id, &notify, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtLabelGotoEx)
{
    rtError_t error;

    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelGotoEx).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = api.LabelGotoEx(NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelGotoEx(NULL, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(ApiTest, rtLabelListCpy)
{
    rtError_t error;

    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LabelListCpy).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    error = api.LabelListCpy(NULL, 0, NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelListCpy(NULL, 0, NULL, 0);
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(ApiTest, rtLabelCreateEx)
{
    rtError_t error;
    rtLabel_t labelEx;
    rtStream_t stream;

    rtModel_t model;
    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelCreateExV2(&labelEx, model, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLabelDestroy(labelEx);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_read_aicore_mem)
{
    Context* const curCtx = Runtime::Instance()->CurrentContext();
    EXPECT_EQ(curCtx != nullptr, true);
    Device* const dev = curCtx->Device_();
    EXPECT_EQ(dev != nullptr, true);
    MOCKER_CPP_VIRTUAL(dev, &Device::CheckFeatureSupport).stubs().will(returnValue(true));

    ApiImpl impl;
    ApiDecorator api(&impl);
    EXPECT_EQ(rtsDebugSetDumpMode(RT_DEBUG_DUMP_ON_EXCEPTION), ACL_RT_SUCCESS);
    EXPECT_EQ(api.DebugSetDumpMode(RT_DEBUG_DUMP_ON_EXCEPTION), ACL_RT_SUCCESS);

    rtDbgCoreInfo_t coreInfo = {};
    EXPECT_EQ(rtsDebugGetStalledCore(&coreInfo), ACL_RT_SUCCESS);
    EXPECT_EQ(api.DebugGetStalledCore(&coreInfo), ACL_RT_SUCCESS);

    uint8_t data[8192U];
    rtDebugMemoryParam param = {};
    param.debugMemType = RT_DEBUG_MEM_TYPE_L0A;
    param.coreType = RT_CORE_TYPE_AIC;
    param.coreId = 0U;
    param.elementSize = 0U;
    param.srcAddr = 0U;
    param.dstAddr = reinterpret_cast<uint64_t>(&data[0U]);
    param.memLen = 8192U;
    EXPECT_EQ(rtsDebugReadAICore(&param), ACL_RT_SUCCESS);
    param.debugMemType = RT_DEBUG_MEM_TYPE_REGISTER;
    param.elementSize = 8U;
    EXPECT_EQ(rtsDebugReadAICore(&param), ACL_RT_SUCCESS);
}

TEST_F(ApiTest, rtGetPriCtxByDeviceId)
{
    rtContext_t ctx;
    rtError_t error;

    error = rtGetPriCtxByDeviceId(0, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtGetPriCtxByDeviceId(0, &ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetPriCtxByDeviceId(65, &ctx);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtGetSocVersion)
{
    GlobalContainer::SetHardwareSocVersion("");
    rtError_t error;
    char version[50] = {0};

    MOCKER(halGetDeviceInfo).stubs().will(invoke(stubHalGetDeviceInfo));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socBak = rtInstance->GetSocVersion();

    error = rtGetSocVersion(nullptr, 50);
    EXPECT_NE(error, RT_ERROR_NONE);

    drvStubInit("Ascend910A");
    rtInstance->InitSocVersion();

    rtInstance->SetSocVersion("Ascend910A");
    GlobalContainer::SetSocVersion("Ascend910A");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend910A", version), 0);

    rtInstance->SetSocVersion("Ascend610");
    GlobalContainer::SetSocVersion("Ascend610");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend610", version), 0);

    rtInstance->SetSocVersion("Ascend310");
    GlobalContainer::SetSocVersion("Ascend310");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend310", version), 0);

    rtInstance->SetSocVersion("Ascend910B");
    GlobalContainer::SetSocVersion("Ascend910B");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend910B", version), 0);

    rtInstance->SetSocVersion("Ascend910ProA");
    GlobalContainer::SetSocVersion("Ascend910ProA");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend910ProA", version), 0);

    rtInstance->SetSocVersion("Ascend910PremiumA");
    GlobalContainer::SetSocVersion("Ascend910PremiumA");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend910PremiumA", version), 0);

    rtInstance->SetSocVersion("Ascend310P3");
    GlobalContainer::SetSocVersion("Ascend310P3");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend310P3", version), 0);

    rtInstance->SetSocVersion("BS9SX1AA");
    GlobalContainer::SetSocVersion("BS9SX1AA");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("BS9SX1AA", version), 0);

    rtInstance->SetSocVersion("BS9SX1AB");
    GlobalContainer::SetSocVersion("BS9SX1AB");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("BS9SX1AB", version), 0);

    rtInstance->SetSocVersion("BS9SX1AC");
    GlobalContainer::SetSocVersion("BS9SX1AC");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("BS9SX1AC", version), 0);

    rtInstance->SetSocVersion("");
    GlobalContainer::SetSocVersion("");
    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtSetSocVersion("BS9SX1AA");
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetSocVersion("BS9SX1AB");
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetSocVersion("BS9SX1AC");
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetSocVersion("ERROR");
    EXPECT_NE(error, RT_ERROR_NONE);

    drvStubInit("SD3403");
    rtInstance->InitSocVersion();

    drvStubInit("Ascend910B1");
    rtInstance->InitSocVersion();

    drvStubInit("Ascend910B2");
    rtInstance->InitSocVersion();

    drvStubInit("Ascend910B3");
    rtInstance->InitSocVersion();

    drvStubInit("Ascend910B4");
    rtInstance->InitSocVersion();

    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 0));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 1));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 2));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 3));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 4));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 5));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 6));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 7));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 8));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 9));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 10));
    rtInstance->InitSocTypeFrom910BVersion(PLAT_COMBINE(ARCH_V200, CHIP_910_B_93, 11));

    drvStubInit("Ascend310B1");
    rtInstance->InitSocVersion();
    rtInstance->UpdateDevProperties(CHIP_MINI_V3, "Ascend310B1");

    drvStubInit("Ascend310B1");
    rtInstance->InitSocVersion();
    rtInstance->UpdateDevProperties(CHIP_MINI_V3, "Ascend310B1");

    drvStubInit("Hi3796CV300ES");
    rtInstance->InitSocVersion();

    drvStubInit("Ascend031");
    rtInstance->InitSocVersion();
    rtInstance->UpdateDevProperties(CHIP_MINI_V3, "Ascend310B1");

    // restore soc type
    drvStubInit(socBak);
    rtInstance->InitSocVersion();
    ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
    GlobalContainer::SetHardwareSocVersion("");
}

TEST_F(ApiTest, InitSocVersionFailedWhenInitSocVersionAndChipTypeFailed)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    const rtChipType_t oldChipType = rtInstance->chipType_;
    const rtChipType_t oldGlobalChipType = GlobalContainer::GetRtChipType();
    const std::string oldRuntimeSocVersion = rtInstance->GetRawSocVersion();
    const std::string oldGlobalSocVersion = GlobalContainer::GetSocVersion();
    const std::string oldUserSocVersion = GlobalContainer::GetUserSocVersion();
    const uint32_t oldTsNum = rtInstance->tsNum_;
    const bool oldConnectUbFlag = rtInstance->connectUbFlag_;

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    GlobalContainer::SetSocVersion("");
    GlobalContainer::SetUserSocVersion("");
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_INVALID_VALUE));

    const rtError_t error = rtInstance->InitSocVersion();
    EXPECT_NE(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldGlobalChipType);
    rtInstance->SetSocVersion(oldRuntimeSocVersion);
    GlobalContainer::SetSocVersion(oldGlobalSocVersion);
    GlobalContainer::SetUserSocVersion(oldUserSocVersion);
    rtInstance->tsNum_ = oldTsNum;
    rtInstance->connectUbFlag_ = oldConnectUbFlag;
    drvStubInit(oldRuntimeSocVersion);
}

TEST_F(ApiTest, InitSocVersionGetConnectUbFlagSuccess)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    const rtChipType_t oldChipType = rtInstance->chipType_;
    const rtChipType_t oldGlobalChipType = GlobalContainer::GetRtChipType();
    const std::string oldRuntimeSocVersion = rtInstance->GetRawSocVersion();
    const std::string oldGlobalSocVersion = GlobalContainer::GetSocVersion();
    const std::string oldUserSocVersion = GlobalContainer::GetUserSocVersion();
    const uint32_t oldTsNum = rtInstance->tsNum_;
    const bool oldConnectUbFlag = rtInstance->connectUbFlag_;

    drvStubInit("Ascend910A");
    rtInstance->SetChipType(CHIP_CLOUD);
    rtInstance->SetSocVersion("Ascend910A");
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    GlobalContainer::SetSocVersion("Ascend910A");
    GlobalContainer::SetUserSocVersion("");
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NOT_SUPPORT));
    MOCKER(halGetDeviceInfo).stubs().will(invoke(stubHalGetDeviceInfo));

    const rtError_t error = rtInstance->InitSocVersion();
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldGlobalChipType);
    rtInstance->SetSocVersion(oldRuntimeSocVersion);
    GlobalContainer::SetSocVersion(oldGlobalSocVersion);
    GlobalContainer::SetUserSocVersion(oldUserSocVersion);
    rtInstance->tsNum_ = oldTsNum;
    rtInstance->connectUbFlag_ = oldConnectUbFlag;
    drvStubInit(oldRuntimeSocVersion);
}

TEST_F(ApiTest, InitSocVersionUserSocKeepsHardwareRawSocVersion)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    const rtChipType_t oldChipType = rtInstance->chipType_;
    const rtChipType_t oldGlobalChipType = GlobalContainer::GetRtChipType();
    const std::string oldRuntimeSocVersion = rtInstance->GetRawSocVersion();
    const std::string oldGlobalSocVersion = GlobalContainer::GetSocVersion();
    const std::string oldUserSocVersion = GlobalContainer::GetUserSocVersion();
    const uint32_t oldTsNum = rtInstance->tsNum_;
    const bool oldConnectUbFlag = rtInstance->connectUbFlag_;

    char* hardwareSocVersion = const_cast<char*>("Ascend910_9382");
    drvStubInit("Ascend910A");
    rtInstance->SetChipType(CHIP_CLOUD);
    rtInstance->SetSocVersion("Ascend910A");
    GlobalContainer::SetRtChipType(CHIP_MC62CM12A);
    GlobalContainer::SetSocVersion("MC62CM12AA");
    GlobalContainer::SetUserSocVersion("MC62CM12AA");
    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), outBoundP(hardwareSocVersion, strlen("Ascend910_9382")), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(halGetDeviceInfo).stubs().will(invoke(stubHalGetDeviceInfo));

    const rtError_t error = rtInstance->InitSocVersion();
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(rtInstance->chipType_, CHIP_MC62CM12A);
    EXPECT_EQ(rtInstance->GetRawSocVersion(), "Ascend910_9382");
    EXPECT_EQ(GlobalContainer::GetSocVersion(), "MC62CM12AA");

    GlobalMockObject::verify();
    rtInstance->SetChipType(oldChipType);
    GlobalContainer::SetRtChipType(oldGlobalChipType);
    rtInstance->SetSocVersion(oldRuntimeSocVersion);
    GlobalContainer::SetSocVersion(oldGlobalSocVersion);
    GlobalContainer::SetUserSocVersion(oldUserSocVersion);
    rtInstance->tsNum_ = oldTsNum;
    rtInstance->connectUbFlag_ = oldConnectUbFlag;
    drvStubInit(oldRuntimeSocVersion);
}

TEST_F(ApiTest, rtModelCheckCompatibility_socVersion)
{
    rtError_t error;
    char version[50] = {0};

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    std::string socBak = rtInstance->GetSocVersion();

    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);
    rtInstance->SetSocVersion("Ascend910B");
    GlobalContainer::SetSocVersion("Ascend910B");

    memset_s(version, 50, 0, 50);
    error = rtGetSocVersion(version, 50);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend910B", version), 0);

    // OMSocVersion is null
    error = rtModelCheckCompatibility("", "10");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    // OMSocVersion is nullptr
    error = rtModelCheckCompatibility(nullptr, "10");
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelCheckCompatibility("Ascend910A", "10");
    EXPECT_EQ(error, RT_ERROR_NONE);

    // restore all type
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    drvStubInit(socBak);
    rtInstance->InitSocVersion();
}

TEST_F(ApiTest, rtGetPairDevicesInfo)
{
    rtError_t error;
    int64_t value = 0;

    error = rtGetPairDevicesInfo(0, 1, 0, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetPairDevicesInfo(0, 1, 0, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(halGetPairDevicesInfo)
        .stubs()
        .will(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_NOT_SUPPORT));

    error = rtGetPairDevicesInfo(0, 1, 0, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetPairDevicesInfo(0, 1, 0, &value);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtGetPairPhyDevicesInfo)
{
    rtError_t error;
    int64_t value = 0;

    error = rtGetPairPhyDevicesInfo(0, 1, 0, &value);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetPairPhyDevicesInfo(0, 1, 0, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtLaunchSqeUpdateTask_FEATURE_NOT_SUPPORT)
{
    rtError_t error;
    uint32_t streamId = 1U;
    uint32_t taskId = 1U;
    uint64_t src_addr = 0U;
    uint64_t cnt = 40U;

    // not support chiptype
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtLaunchSqeUpdateTask(streamId, taskId, reinterpret_cast<void*>(src_addr), cnt, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemAddress)
{
    rtError_t error = rtReserveMemAddress(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtReleaseMemAddress(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t ori_chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    rtDrvMemHandle handVal;
    rtDrvMemProp_t prop = {};
    prop.mem_type = 1;
    prop.pg_type = 1;
    rtDrvMemHandle* handle = &handVal;
    error = rtMallocPhysical(handle, 0, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(ori_chipType);
    GlobalContainer::SetRtChipType(ori_chipType);

    error = rtFreePhysical(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMapMem(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtUnmapMem(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t shareableHandle;
    error = rtMemExportToShareableHandle(handle, RT_MEM_HANDLE_TYPE_NONE, 0, &shareableHandle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtMemImportFromShareableHandle(shareableHandle, 0, handle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    int pid[1024];
    error = rtMemSetPidToShareableHandle(shareableHandle, pid, 2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    CheckRtMemGetAllocationGranularityByPolicy(rtInstance, ori_chipType, &prop);
}

TEST_F(ApiTest, rtOperateWithHostid)
{
    rtBindHostpidInfo info = {};
    rtError_t error = rtBindHostPid(info);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtUnbindHostPid(info);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtQueryProcessHostPid(0, nullptr, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t chipId = UINT32_MAX;
    error = rtQueryProcessHostPid(0, &chipId, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemcpyD2DAddrAsync)
{
    rtError_t error;
    void* srcPtr;
    void* dstPtr;
    error = rtMalloc(&srcPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&dstPtr, 64, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyD2DAddrAsync(dstPtr, 64, 0, srcPtr, 1, 0, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtFree(srcPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(dstPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemcpyD2DAddrAsyncZeroSizeNoOp)
{
    EXPECT_EQ(rtMemcpyD2DAddrAsync(nullptr, 0, 0, nullptr, 0, 0, nullptr), ACL_RT_SUCCESS);
}

TEST_F(ApiTest, rtLabel_CreateEx)
{
    rtError_t error;
    error = rtLabelCreateEx(NULL, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, rtNpuGetFloatDebugStatus)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    FeatureToTsVersionInit();

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(descBuf));
    input.push_back(static_cast<uintptr_t>(descBufLen));
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));

    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
    free(descBuf);
}

TEST_F(ApiTest, rtNpuGetFloatDebugStatus_02)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(descBuf));
    input.push_back(static_cast<uintptr_t>(descBufLen));
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS);
    EXPECT_EQ(error, RT_ERROR_NONE);
    free(descBuf);
    rtInstance->SetChipType(chipType);
    GlobalContainer::SetRtChipType(chipType);
}

TEST_F(ApiTest, rtNpuClearFloatDebugStatus_02)
{
    uint32_t checkmode = 0;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtInstance->SetChipType(CHIP_CLOUD);
    GlobalContainer::SetRtChipType(CHIP_CLOUD);

    std::vector<uintptr_t> input;
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_DEBUG_STATUS);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemAddress_01)
{
    rtError_t error = rtReserveMemAddress(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtReleaseMemAddress(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t ori_chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    rtDrvMemHandle handVal;
    rtDrvMemProp_t prop = {};
    prop.mem_type = 1;
    prop.pg_type = 1;
    rtDrvMemHandle* handle = &handVal;
    error = rtMallocPhysical(handle, 0, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtInstance->SetChipType(ori_chipType);
    GlobalContainer::SetRtChipType(ori_chipType);

    error = rtFreePhysical(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMapMem(nullptr, 0, 0, nullptr, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtUnmapMem(nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t shareableHandle;
    error = rtsMemExportToShareableHandle(handle, RT_MEM_HANDLE_TYPE_NONE, 0, &shareableHandle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtsMemImportFromShareableHandle(shareableHandle, 0, handle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    int pid[1024];
    error = rtsMemSetPidToShareableHandle(shareableHandle, pid, 2);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    size_t granularity;
    error = rtsMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    MOCKER(halMemGetAllocationGranularity).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &granularity);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtInstance->SetChipType(ori_chipType);
    GlobalContainer::SetRtChipType(ori_chipType);
}

TEST_F(ApiTest, rtsDvppLaunch_test_01)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    void* stubFunc;

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));

    error = rtLaunchDvppTask(nullptr, 0, stream_, nullptr);
    EXPECT_NE(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiTest, rtMultipleTaskInfoLaunchCtrl_aicpuTask)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    rtMultipleTaskInfo_t multipleTaskInfo = {0};
    rtTaskDesc_t taskDesc;
    multipleTaskInfo.taskNum = 1;
    multipleTaskInfo.taskDesc = &taskDesc;
    memset(multipleTaskInfo.taskDesc, 0, sizeof(rtTaskDesc_t));
    multipleTaskInfo.taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_AICPU;
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.soName = "librts_aicpulaunch.so";
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.kernelName = "cpu4_add_multiblock_device";
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.kernelLaunchNames.opName = "cpu4_add_multiblock_device";
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.blockDim = 2;
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.argsInfo.args = args;
    multipleTaskInfo.taskDesc[0].u.aicpuTaskDesc.argsInfo.argsSize = sizeof(args);

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(&multipleTaskInfo));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_MULTIPLE_TSK);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMultipleTaskInfoLaunchCtrl_dvppTask)
{
    rtTaskDesc_t taskDesc;
    rtMultipleTaskInfo_t multipleTaskInfo = {0};
    multipleTaskInfo.taskNum = 1;
    multipleTaskInfo.taskDesc = &taskDesc;
    memset(multipleTaskInfo.taskDesc, 0, sizeof(rtTaskDesc_t));

    void* devPtr;
    rtMalloc(&devPtr, 16, RT_MEMORY_HBM, DEFAULT_MODULEID);
    multipleTaskInfo.taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_DVPP;
    multipleTaskInfo.taskDesc[0].u.dvppTaskDesc.sqe.sqeHeader.type = 14; // RT_STARS_SQE_TYPE_JPEGD;
    multipleTaskInfo.taskDesc[0].u.dvppTaskDesc.aicpuTaskPos = 1 + 3;    // for dvpp rr, add 3 write value

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(&multipleTaskInfo));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_MULTIPLE_TSK);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtFree(devPtr);
}

TEST_F(ApiTest, rtMultipleTaskInfoLaunchCtrl_InvalidTask)
{
    rtTaskDesc_t taskDesc;
    rtMultipleTaskInfo_t multipleTaskInfo = {0};
    multipleTaskInfo.taskNum = 1;
    multipleTaskInfo.taskDesc = &taskDesc;
    memset(multipleTaskInfo.taskDesc, 0, sizeof(rtTaskDesc_t));
    multipleTaskInfo.taskDesc[0].type = RT_MULTIPLE_TASK_TYPE_MAX;
    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(&multipleTaskInfo));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    auto ret = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_MULTIPLE_TSK);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rtsDvppLaunch_test_02)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t chipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_DC);
    GlobalContainer::SetRtChipType(CHIP_DC);
    rtError_t error;
    void* args[] = {&error, NULL};
    void* stubFunc;

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));
    cce::runtime::rtStarsCommonSqe_t sqe = {};
    sqe.sqeHeader.type = RT_STARS_SQE_TYPE_VPC;
    rtDvppAttr_t attr = {RT_DVPP_CMDLIST_NOT_FREE, true};
    rtDvppCfg_t cfg = {&attr, 1};
    error = rtLaunchDvppTask(&sqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream_, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtsCmoAsyncWithBarrier_test)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    uint64_t srcAddr = 0;
    uint32_t logicId = 1;
    rtInstance->SetChipType(CHIP_MINI_V3);
    GlobalContainer::SetRtChipType(CHIP_MINI_V3);
    // srcAddr is nullptr
    rtError_t error = rtsCmoAsyncWithBarrier(nullptr, 4, RT_CMO_PREFETCH, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // srcLen is zero invalid
    error = rtsCmoAsyncWithBarrier(&srcAddr, 0, RT_CMO_INVALID, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // prefetch, writeback, flush, can't set logicId
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_PREFETCH, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_FLUSH, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_WRITEBACK, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    // upsupport cmotype
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_RESERVED, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    // invalid op, but logicId is 0
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_INVALID, 0, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // success case
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_PREFETCH, 0, stream_);
    EXPECT_EQ(error, 507000);
    error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_INVALID, logicId, stream_);
    EXPECT_EQ(error, 507000);
}

TEST_F(ApiTest, rts_memroy_attritue_fail)
{
    rtError_t error;
    void* hostPtr;
    rtPtrAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));

    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsPointerGetAttributes(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rts_get_bin_and_stack_buffer)
{
    unsigned char* m_data = g_m_data;
    size_t m_len = sizeof(g_m_data) / sizeof(g_m_data[0]);
    rtBinHandle bin_handle = nullptr;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF_AICUBE;
    bin.version = 2;
    bin.data = m_data;
    bin.length = m_len;
    EXPECT_EQ(rtBinaryLoad(&bin, &bin_handle), RT_ERROR_NONE);
    Program* const program = rt_ut::UnwrapOrNull<Program>(bin_handle);
    ASSERT_NE(program, nullptr);
    rtBinHandle real_bin_handle = RtPtrToPtr<rtBinHandle>(program);

    ApiImpl impl;
    ApiDecorator api(&impl);
    void* outputBin = nullptr;
    uint32_t binSize = 0U;
    EXPECT_EQ(rtsBinaryGetDevAddress(bin_handle, &outputBin, &binSize), RT_ERROR_NONE);
    EXPECT_LT(binSize, m_len);

    const void* stack = nullptr;
    uint32_t stackSize = 0U;
    EXPECT_EQ(rtGetStackBuffer(bin_handle, 0, 1, 0, 0, &stack, &stackSize), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.GetStackBuffer(real_bin_handle, 0, 1, 0, 0, &stack, &stackSize), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtGetStackBuffer(bin_handle, 0, 0, RT_CORE_TYPE_AIC, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(rtGetStackBuffer(bin_handle, 0, 0, RT_CORE_TYPE_AIV, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(api.GetStackBuffer(real_bin_handle, 0, 0, RT_CORE_TYPE_AIV, 0, &stack, &stackSize), RT_ERROR_NONE);
    EXPECT_EQ(rtBinaryUnLoad(bin_handle), RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_callback_subscribe_interface)
{
    rtError_t error;
    rtStream_t stream;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsSubscribeReport(1, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsUnSubscribeReport(1, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    Stream* stream_var = rt_ut::UnwrapOrNull<Stream>(stream);
    stream_var->pendingNum_.Set(0);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_memory_attritue_1)
{
    rtError_t error;
    void* hostPtr;
    rtPtrAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // The PC build does not compile the halMemGetAddrAttr slow path, so the old query is always used.
    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(attributes.location.type, RT_MEMORY_LOC_HOST);
    EXPECT_EQ(attributes.hostPtr, nullptr);
    EXPECT_EQ(attributes.devicePtr, nullptr);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_NE(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_memory_attritue_2)
{
    rtError_t error;
    void* hostPtr;
    rtPtrAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsPointerGetAttributes(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, rts_memory_attritue_3)
{
    rtError_t error;
    void* hostPtr;
    rtPtrAttributes_t attributes;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    bool tmp = rtInstance->isHaveDevice_;
    rtInstance->isHaveDevice_ = false;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(drvMemGetAttribute).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsPointerGetAttributes(NULL, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    rtInstance->isHaveDevice_ = tmp;
}

TEST_F(ApiTest, rts_memory_attritue_4)
{
    rtError_t error;
    void* hostPtr;
    rtPtrAttributes_t attributes;

    error = rtMallocHost(&hostPtr, 60, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(false));

    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER(ContextManage::CheckContextIsValid).stubs().will(returnValue(true));

    error = rtsPointerGetAttributes(hostPtr, &attributes);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_memory_reallocation)
{
    rtError_t error;
    void* hostPtr;
    rtMemLocationType location;
    rtMemLocationType realLocation;

    NpuDriver drv;

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_1));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_3));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_4));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_5));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_6));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_7));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_8));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_NE(error, RT_ERROR_NONE);
    GlobalMockObject::verify();

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_10));
    error = drv.PtrGetRealLocation(hostPtr, location, realLocation);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, get_taskid_streamid)
{
    uint32_t streamid;
    uint32_t taskid;
    rtError_t error;

    error = rtGetTaskIdAndStreamID(&taskid, &streamid);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetTaskIdAndStreamID(NULL, &streamid);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtGetTaskIdAndStreamID(&taskid, NULL);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rts_api_get_taskid)
{
    uint32_t taskId = 0U;
    EXPECT_EQ(rtsGetThreadLastTaskId(&taskId), RT_ERROR_NONE);
    EXPECT_EQ(rtsGetThreadLastTaskId(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_get_thread_last_task_id_no_instance)
{
    uint32_t taskId = 123U;
    MOCKER(AclApi::Instance).expects(once()).will(returnValue(static_cast<AclApi*>(nullptr)));
    EXPECT_EQ(cce::runtime::AclGetThreadLastTaskId(&taskId), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(taskId, 123U);
}

TEST_F(ApiTest, acl_get_thread_last_task_id_null)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::GetThreadLastTaskId).expects(never());

    EXPECT_EQ(aclApi->GetThreadLastTaskId(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(cce::runtime::AclGetThreadLastTaskId(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_get_thread_last_task_id_error_mapping)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t taskId = 123U;
    MOCKER_CPP_VIRTUAL(target, &Api::GetThreadLastTaskId)
        .expects(once())
        .with(eq(&taskId))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));
    constexpr const char_t* const apiName = "aclrtGetThreadLastTaskId";
    MOCKER(ErrorMessageUtils::FuncErrorReason).expects(once()).with(eq(RT_ERROR_CONTEXT_NULL), smirror(apiName));

    EXPECT_EQ(cce::runtime::AclGetThreadLastTaskId(&taskId), ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(taskId, 123U);
}

TEST_F(ApiTest, acl_get_thread_last_task_id_thread_local)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    const uint32_t savedTaskId = InnerThreadLocalContainer::GetLastTaskId();
    InnerThreadLocalContainer::SetLastTaskId(101U);
    std::thread worker([] {
        AclApi* const workerApi = AclApi::Instance();
        ASSERT_NE(workerApi, nullptr);
        uint32_t taskId = 0U;
        EXPECT_EQ(workerApi->GetThreadLastTaskId(&taskId), RT_ERROR_NONE);
        EXPECT_EQ(taskId, UINT32_MAX);
        InnerThreadLocalContainer::SetLastTaskId(0x80000001U);
        EXPECT_EQ(cce::runtime::AclGetThreadLastTaskId(&taskId), ACL_SUCCESS);
        EXPECT_EQ(taskId, 0x80000001U);
    });
    worker.join();

    uint32_t taskId = 0U;
    EXPECT_EQ(aclApi->GetThreadLastTaskId(&taskId), RT_ERROR_NONE);
    EXPECT_EQ(taskId, 101U);
    taskId = 0U;
    EXPECT_EQ(cce::runtime::AclGetThreadLastTaskId(&taskId), ACL_SUCCESS);
    EXPECT_EQ(taskId, 101U);
    taskId = 0U;
    EXPECT_EQ(rtsGetThreadLastTaskId(&taskId), RT_ERROR_NONE);
    EXPECT_EQ(taskId, 101U);
    InnerThreadLocalContainer::SetLastTaskId(savedTaskId);
}

TEST_F(ApiTest, rtGetOpTimeOutInterval)
{
    rtError_t error;
    uint64_t interval = 0UL;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_610LITE);
    GlobalContainer::SetRtChipType(CHIP_610LITE);
    std::string socVersion = rtInstance->GetSocVersion();
    rtInstance->SetSocVersion("Ascend910B1");
    rtInstance->InitChipTypeAndSocVersion();
    error = rtGetOpTimeOutInterval(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID); // nullptr
    Runtime::Instance()->timeoutConfig_.isInit = false;
    error = rtGetOpTimeOutInterval(&interval);
    EXPECT_EQ(error, ACL_ERROR_RT_DEV_SETUP_ERROR);

    Runtime::Instance()->timeoutConfig_.isInit = false;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0); // set device
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(false));
    ((Runtime*)Runtime::Instance())->InitOpExecTimeout(device);
    error = rtGetOpTimeOutInterval(&interval);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    rtInstance->SetSocVersion(socVersion);
}
TEST_F(ApiTest, rtSetOpExecuteTimeOutV2)
{
    rtError_t error;
    uint64_t timeout = 100 * 1000 * 100UL; // 100s
    uint64_t actualTimeout = 0UL;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oriChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_610LITE);
    GlobalContainer::SetRtChipType(CHIP_610LITE);
    std::string socVersion = rtInstance->GetSocVersion();
    rtInstance->SetSocVersion("Ascend910B1");
    rtInstance->InitChipTypeAndSocVersion();
    error = rtSetOpExecuteTimeOutV2(timeout, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID); // nullptr
    Runtime::Instance()->timeoutConfig_.isInit = false;
    error = rtSetOpExecuteTimeOutV2(timeout, &actualTimeout);
    EXPECT_EQ(error, ACL_ERROR_RT_DEV_SETUP_ERROR);                       // not set device

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0); // set device
    Runtime::Instance()->timeoutConfig_.isInit = false;
    MOCKER_CPP_VIRTUAL(device, &Device::CheckFeatureSupport).stubs().will(returnValue(false));
    ((Runtime*)Runtime::Instance())->InitOpExecTimeout(device);
    error = rtSetOpExecuteTimeOutV2(timeout, &actualTimeout);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
    rtInstance->SetChipType(oriChipType);
    GlobalContainer::SetRtChipType(oriChipType);
    rtInstance->SetSocVersion(socVersion);
}

TEST_F(ApiTest, CheckMemCpyAttr_NumaCoverage)
{
    char d_obj = 0;
    char s_obj = 0;
    void* dst_ptr = &d_obj;
    void* src_ptr = &s_obj;
    rtMemcpyBatchAttr memAttr{};
    rtPtrAttributes_t dstAttr_actual{};
    rtPtrAttributes_t srcAttr_actual{};
    memAttr.dstLoc.type = RT_MEMORY_LOC_HOST_NUMA;
    memAttr.dstLoc.id = 1;
    memAttr.srcLoc.type = RT_MEMORY_LOC_HOST_NUMA;
    memAttr.srcLoc.id = 1;
    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    rtError_t error = CheckMemCpyAttr(dst_ptr, src_ptr, memAttr, dstAttr_actual, srcAttr_actual);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, GetPtrAttributesCommon)
{
    char ptr = 0;
    rtPtrAttributes_t attributes{};
    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_2));
    EXPECT_EQ(GetPtrAttributes(&ptr, &attributes), RT_ERROR_NONE);
    EXPECT_EQ(attributes.location.type, RT_MEMORY_LOC_HOST);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemsetD32_host_success)
{
    rtError_t error;
    void* hostPtr = nullptr;
    const uint64_t count = 1024;
    const uint64_t size = count * sizeof(uint32_t);
    const uint32_t value = 0xDEADBEEF;

    error = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(error, RT_ERROR_NONE);

    error = rtMemsetD32(hostPtr, size, value, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < count; ++i) {
        EXPECT_EQ(p[i], value);
    }

    error = rtFreeHost(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemsetD32_memory_type_host)
{
    void* hostPtr = nullptr;
    const uint64_t count = 1024;
    const uint64_t size = count * sizeof(uint32_t);
    rtError_t error = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(error, RT_ERROR_NONE);

    // 直接调用，内部应走 Host 路径（MemsetD32OnHost）
    error = rtMemsetD32(hostPtr, size, 0xDEADBEEF, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 验证填充
    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (uint64_t i = 0; i < count; ++i) {
        EXPECT_EQ(p[i], 0xDEADBEEF);
    }
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_unaligned_host_address)
{
    const uint64_t count = 1024;
    const uint64_t size = count * sizeof(uint32_t);
    // 分配对齐内存，然后偏移 2 字节（不是 4 的倍数）
    void* alignedPtr = nullptr;
    rtMallocHost(&alignedPtr, size + 4, DEFAULT_MODULEID);
    ASSERT_NE(alignedPtr, nullptr);

    uint8_t* bytePtr = static_cast<uint8_t*>(alignedPtr);
    uint32_t* unalignedDst = reinterpret_cast<uint32_t*>(bytePtr + 2); // 非 4 字节对齐
    uint64_t availableCount = (size - 2) / sizeof(uint32_t);

    rtError_t error = rtMemsetD32(unalignedDst, size - 2, 0xDEADBEEF, availableCount);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtFreeHost(alignedPtr);
}

TEST_F(ApiTest, rtMemsetD32_unaligned_count_in_simd)
{
    // 测试非 SIMD 步长的 count（例如 count = 1025，需要 SIMD + 标量尾部）
    const uint64_t count = 1025; // 不是 8 的倍数（AVX2 步长 8）
    const uint64_t size = count * sizeof(uint32_t);
    void* hostPtr = nullptr;
    rtError_t error = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(error, RT_ERROR_NONE);

    error = rtMemsetD32(hostPtr, size, 0x5A5A5A5A, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (uint64_t i = 0; i < count; ++i) {
        EXPECT_EQ(p[i], 0x5A5A5A5A);
    }
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_min_count)
{
    const uint64_t count = 1;
    const uint64_t size = count * sizeof(uint32_t);
    void* hostPtr = nullptr;
    rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);

    rtError_t error = rtMemsetD32(hostPtr, size, 0xDEADBEEF, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    EXPECT_EQ(p[0], 0xDEADBEEF);
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_value_all_zero)
{
    const uint64_t count = 1024;
    const uint64_t size = count * sizeof(uint32_t);
    void* hostPtr = nullptr;
    rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);

    rtError_t error = rtMemsetD32(hostPtr, size, 0, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (uint64_t i = 0; i < count; ++i) {
        EXPECT_EQ(p[i], 0);
    }
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_value_all_one)
{
    const uint64_t count = 1024;
    const uint64_t size = count * sizeof(uint32_t);
    void* hostPtr = nullptr;
    rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);

    const uint32_t value = 0xFFFFFFFF;
    rtError_t error = rtMemsetD32(hostPtr, size, value, count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (uint64_t i = 0; i < count; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
}

// 同步 Host 填充（应走到 MemsetD32OnHost）
TEST_F(ApiTest, rtMemsetD32_host_sync)
{
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    void* hostPtr = nullptr;
    ASSERT_EQ(rtMallocHost(&hostPtr, size, DEFAULT_MODULEID), RT_ERROR_NONE);
    uint32_t value = 0xDEADBEEF;
    rtError_t ret = rtMemsetD32(hostPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
}

// ==================== 覆盖 Host 路径 ====================
TEST_F(ApiTest, rtMemsetD32_host_sync_1)
{
    // 使用 rtMallocHost 分配 Host 锁页内存，使内存类型为 RT_MEMORY_LOC_HOST
    void* hostPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint32_t value = 0xDEADBEEF;
    ret = rtMemsetD32(hostPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        ASSERT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
}

// 同步装饰器 + Host 路径覆盖
TEST_F(ApiTest, rtMemsetD32_decorator_host)
{
    void* hostPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    // 使用 rtMallocHost 分配 Host 锁页内存
    ASSERT_EQ(rtMallocHost(&hostPtr, size, DEFAULT_MODULEID), RT_ERROR_NONE);
    uint32_t value = 0xDEADBEEF;
    rtError_t ret = rtMemsetD32(hostPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i)
        EXPECT_EQ(p[i], value);
    rtFreeHost(hostPtr);
}

// ==================== 覆盖 Host 路径（同步 & 异步） ====================
TEST_F(ApiTest, rtMemsetD32_host_sync_2)
{
    void* hostPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint32_t value = 0xDEADBEEF;
    ret = rtMemsetD32(hostPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_async_host)
{
    void* hostPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream = nullptr;
    ret = rtStreamCreate(&stream, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint32_t value = 0xBAADF00D;
    ret = rtMemsetD32Async(hostPtr, size, value, N, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    ret = rtStreamSynchronize(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtStreamDestroy(stream);
    rtFreeHost(hostPtr);
}

// ==================== 覆盖 Device 路径（同步 & 异步） ====================
TEST_F(ApiTest, rtMemsetD32_device_sync)
{
    void* devPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint32_t value = 0x12345678;
    ret = rtMemsetD32(devPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    // 回拷验证
    void* hostPtr = nullptr;
    ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemcpy(hostPtr, size, devPtr, size, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
    rtFree(devPtr);
}

TEST_F(ApiTest, rtMemsetD32_async_device)
{
    void* devPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream = nullptr;
    ret = rtStreamCreate(&stream, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    uint32_t value = 0x5A5A5A5A;
    ret = rtMemsetD32Async(devPtr, size, value, N, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamSynchronize(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    void* hostPtr = nullptr;
    ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemcpy(hostPtr, size, devPtr, size, RT_MEMCPY_DEVICE_TO_HOST);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t* p = static_cast<uint32_t*>(hostPtr);
    for (size_t i = 0; i < N; ++i) {
        EXPECT_EQ(p[i], value);
    }
    rtFreeHost(hostPtr);
    rtStreamDestroy(stream);
    rtFree(devPtr);
}

TEST_F(ApiTest, rtMemsetD32_test_sdma_path)
{
    void* devPtr = nullptr;
    const size_t N = 1024;
    const size_t size = N * sizeof(uint32_t);
    rtError_t ret = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    rtStream_t stream = nullptr;
    ret = rtStreamCreate(&stream, 0);
    ASSERT_EQ(ret, RT_ERROR_NONE);

    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream);
    ASSERT_NE(stm, nullptr);
    const DevProperties origProps = stm->Device_()->GetDevProperties();
    DevProperties sdmaProps = origProps;
    sdmaProps.memsetTaskSupport = MemsetTaskSupportType::MEMSET_TASK_SUPPORT;
    stm->Device_()->RefreshDevProperties(sdmaProps);

    ret = rtMemsetD32Async(devPtr, size, 1U, N, stream);
    EXPECT_EQ(ret, 207000);

    stm->Device_()->RefreshDevProperties(origProps);
    ret = rtMemsetD32Async(devPtr, size, 1U, N, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtStreamSynchronize(stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    stm->Device_()->RefreshDevProperties(origProps);
    rtStreamDestroy(stream);
    rtFree(devPtr);
}

TEST_F(ApiTest, rtMemsetD32OnDeviceByMemcpy_exceeds_destMax)
{
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stm, nullptr);
    rtError_t ret = MemsetD32OnDeviceByMemcpy(nullptr, 8U, 0xABABABABU, 10U, stm, false);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
}

// 大数据量（256MB）测试，验证分块逻辑
TEST_F(ApiTest, rtMemsetD32_large_device)
{
    const size_t N = 64 * 1024 * 1024 / sizeof(uint32_t); // 64MB 元素 = 256MB
    size_t size = N * sizeof(uint32_t);
    void* devPtr = nullptr;
    rtError_t ret = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    if (ret != RT_ERROR_NONE)
        GTEST_SKIP() << "Cannot allocate 256MB device memory";
    uint32_t value = 0x5A5A5A5A;
    ret = rtMemsetD32(devPtr, size, value, N);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtFree(devPtr);
}

TEST_F(ApiTest, MemSetAsync_fillCount_exceeds_destMax)
{
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stm, nullptr);
    void* devPtr = nullptr;
    rtError_t ret = rtMalloc(&devPtr, 1024, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    // fillCount=2048 > destMax=1024, device memory path returns error
    ret = MemSetAsync(stm, devPtr, 1024, 0x5AU, 2048);
    EXPECT_NE(ret, RT_ERROR_NONE);
    rtFree(devPtr);
}

TEST_F(ApiTest, DevMemSetAsyncByMemcpy_large_fillCount)
{
    Stream* stm = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stm, nullptr);
    // fillCount > MEM_BLOCK_SIZE (64MB): covers step2 (D2D full block) + step3 (D2D remainder)
    const uint64_t fillCount = 2ULL * MEM_BLOCK_SIZE + 100ULL;
    void* devPtr = nullptr;
    rtError_t ret = rtMalloc(&devPtr, fillCount, RT_MEMORY_HBM, DEFAULT_MODULEID);
    if (ret != RT_ERROR_NONE)
        GTEST_SKIP() << "Cannot allocate large device memory";
    ret = DevMemSetAsyncByMemcpy(stm, devPtr, fillCount, 0x5AU, fillCount);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtFree(devPtr);
}

TEST_F(ApiTest, rtMemsetD32_host_mem_alloc_failure)
{
    // Mock rtMallocHost 返回错误
    MOCKER(rtMallocHost)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_MEMORY_ALLOCATION));

    void* hostPtr = nullptr;
    rtError_t error = rtMallocHost(&hostPtr, 1024, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_MEMORY_ALLOCATION);
}

// 参数校验：仅验证返回非成功
TEST_F(ApiTest, rtMemsetD32_invalid_params)
{
    void* dummy = (void*)0x1234;
    EXPECT_NE(rtMemsetD32(nullptr, 1024, 0, 100), RT_ERROR_NONE);
    EXPECT_NE(rtMemsetD32(dummy, 100, 0, 100), RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemsetD32_async_invalid_params)
{
    void* dummy = (void*)0x1234;
    EXPECT_NE(rtMemsetD32Async(nullptr, 1024, 0, 100, stream_), RT_ERROR_NONE);
    EXPECT_NE(rtMemsetD32Async(dummy, 100, 0, 100, stream_), RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemsetD32_zero_N)
{
    void* hostPtr = nullptr;
    size_t size = 1024;
    rtError_t ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemsetD32(hostPtr, size, 0xDEADBEEF, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtFreeHost(hostPtr);
}

TEST_F(ApiTest, rtMemsetD32_null_dst)
{
    rtError_t ret = rtMemsetD32(nullptr, 1024, 0xDEADBEEF, 100);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMemsetD32_insufficient_destMax)
{
    void* devPtr = nullptr;
    size_t N = 1024;
    size_t fullSize = N * sizeof(uint32_t);
    rtError_t ret = rtMalloc(&devPtr, fullSize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ret = rtMemsetD32(devPtr, fullSize - 1, 0xDEADBEEF, N);
    EXPECT_NE(ret, RT_ERROR_NONE);
    rtFree(devPtr);
}

// 异步版本同样
TEST_F(ApiTest, rtMemsetD32Async_null_dst)
{
    rtStream_t stream = nullptr;
    rtStreamCreate(&stream, 0);
    rtError_t ret = rtMemsetD32Async(nullptr, 1024, 0xDEADBEEF, 100, stream);
    EXPECT_NE(ret, RT_ERROR_NONE);
    rtStreamDestroy(stream);
}

TEST_F(ApiTest, rtMemsetD32Async_zero_N)
{
    void* hostPtr = nullptr;
    size_t size = 1024;
    rtError_t ret = rtMallocHost(&hostPtr, size, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    rtStreamCreate(&stream, 0);
    ret = rtMemsetD32Async(hostPtr, size, 0xDEADBEEF, 0, stream);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    rtFreeHost(hostPtr);
    rtStreamDestroy(stream);
}

TEST_F(ApiTest, rtMemsetD32Async_insufficient_destMax)
{
    void* devPtr = nullptr;
    size_t N = 1024;
    size_t fullSize = N * sizeof(uint32_t);
    rtError_t ret = rtMalloc(&devPtr, fullSize, RT_MEMORY_HBM, DEFAULT_MODULEID);
    ASSERT_EQ(ret, RT_ERROR_NONE);
    rtStream_t stream = nullptr;
    rtStreamCreate(&stream, 0);
    ret = rtMemsetD32Async(devPtr, fullSize - 1, 0xDEADBEEF, N, stream);
    EXPECT_NE(ret, RT_ERROR_NONE);
    rtFree(devPtr);
    rtStreamDestroy(stream);
}

TEST_F(ApiTest, rtMemQueueImport_timeout_without_Export)
{
    MOCKER(halQueueImport).stubs().will(returnValue(DRV_ERROR_RESUME));
    const char* shareName = "timeout_test_queue";
    uint32_t qid = 0;
    rtError_t error = rtMemQueueImport(0, 1, shareName, &qid);
    EXPECT_EQ(error, ACL_ERROR_RT_TIMEOUT);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemQueueExport_normal_path)
{
    MOCKER(halQueueExport).stubs().will(returnValue(DRV_ERROR_NONE));
    const char* shareName = "normal_export_queue";
    rtError_t error = rtMemQueueExport(0, 0, 1, shareName);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemQueueExport_drv_error)
{
    MOCKER(halQueueExport).stubs().will(returnValue(DRV_ERROR_RESUME));
    const char* shareName = "error_export_queue";
    rtError_t error = rtMemQueueExport(0, 0, 1, shareName);
    EXPECT_EQ(error, ACL_ERROR_RT_TIMEOUT);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemQueueUnExport_normal_path)
{
    MOCKER(halQueueUnexport).stubs().will(returnValue(DRV_ERROR_NONE));
    const char* shareName = "normal_unexport_queue";
    rtError_t error = rtMemQueueUnExport(0, 0, 1, shareName);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemQueueUnExport_drv_error)
{
    MOCKER(halQueueUnexport).stubs().will(returnValue(DRV_ERROR_RESUME));
    const char* shareName = "error_unexport_queue";
    rtError_t error = rtMemQueueUnExport(0, 0, 1, shareName);
    EXPECT_EQ(error, ACL_ERROR_RT_TIMEOUT);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtMemQueueUnImport_normal_path)
{
    MOCKER(halQueueUnimport).stubs().will(returnValue(DRV_ERROR_NONE));
    const char* shareName = "normal_unimport_queue";
    rtError_t error = rtMemQueueUnImport(0, 0, 1, shareName);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
}

TEST_F(ApiTest, rtGetSocVersionWithSetDevice)
{
    rtError_t error;
    char version[SOC_VERSION_LEN] = {0};

    MOCKER(halGetSocVersion)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), mockcpp::any())
        .will(returnValue(DRV_ERROR_NONE));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string bakSoc = rtInstance->GetSocVersion();
    bool bakIsUserSetSocVersion = rtInstance->GetIsUserSetSocVersion();
    std::string bakUserSocVer = GlobalContainer::GetUserSocVersion();

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 不调用rtSetSocVersion, 直接获取socVersion
    error = rtGetSocVersion(version, sizeof(version));
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp(bakSoc.c_str(), version), 0);

    // 不调用rtSetSocVersion, 直接获取socVersion
    error = rtGetSocVersion(version, sizeof(version));
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp(bakSoc.c_str(), version), 0);

    error = rtSetSocVersion("Ascend950PR_9599");
    EXPECT_EQ(error, RT_ERROR_NONE);

    // 调用rtSetSocVersion后, 获取rtSetSocVersion设置的socVersion
    error = rtGetSocVersion(version, sizeof(version));
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(strcmp("Ascend950PR_9599", version), 0);

    // restore
    error = rtSetSocVersion(bakSoc.c_str());
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtInstance->SetIsUserSetSocVersion(bakIsUserSetSocVersion);
    GlobalContainer::SetUserSocVersion(bakUserSocVer);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMallocCached_success)
{
    rtError_t error;
    void* devMem = nullptr;
    error = rtMallocCached((void**)&devMem, 100 * sizeof(uint32_t), RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(devMem, nullptr);

    error = rtFree(devMem);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, rtMallocCached_alloc_failed)
{
    MOCKER(halMemAlloc).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    void* devMem = nullptr;
    rtError_t error = rtMallocCached((void**)&devMem, 100 * sizeof(uint32_t), RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(ApiTest, MultipleTaskByHandlePreservesValidatedArgumentsAndDownstreamError)
{
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    ASSERT_NE(stream, nullptr);
    Kernel kernel("libtest.so", "testKernel", "testOp");
    InitEmbeddedInnerHandle<Kernel>(&kernel);
    uint64_t args = 0U;
    rtTaskDesc_t desc = {};
    desc.type = RT_MULTIPLE_TASK_TYPE_AICPU_BY_HANDLE;
    desc.u.aicpuTaskDescByHandle.funcHdl = kernel.GetInnerHandle();
    desc.u.aicpuTaskDescByHandle.blockDim = 1U;
    desc.u.aicpuTaskDescByHandle.argsInfo.args = &args;
    desc.u.aicpuTaskDescByHandle.argsInfo.argsSize = sizeof(args);
    rtMultipleTaskInfo_t info = {1U, &desc};
    ApiImpl impl;
    ApiErrorDecorator decorator(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MultipleTaskInfoLaunch)
        .expects(once())
        .with(eq(static_cast<const rtMultipleTaskInfo_t*>(&info)), eq(stream), eq(RT_KERNEL_DEFAULT))
        .will(returnValue(RT_ERROR_DRV_INPUT));

    EXPECT_EQ(decorator.MultipleTaskInfoLaunch(&info, stream, RT_KERNEL_DEFAULT), RT_ERROR_DRV_INPUT);
    EXPECT_EQ(desc.u.aicpuTaskDescByHandle.funcHdl, &kernel);
    EXPECT_EQ(desc.u.aicpuTaskDescByHandle.blockDim, 1U);
    EXPECT_EQ(desc.u.aicpuTaskDescByHandle.argsInfo.args, &args);
    EXPECT_EQ(desc.u.aicpuTaskDescByHandle.argsInfo.argsSize, sizeof(args));
}

TEST_F(ApiTest, MultipleTaskByHandleRejectsInvalidInputBeforeLaunch)
{
    Kernel kernel("libtest.so", "testKernel", "testOp");
    InitEmbeddedInnerHandle<Kernel>(&kernel);
    uint64_t args = 0U;
    ApiImpl impl;
    ApiErrorDecorator decorator(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MultipleTaskInfoLaunch).expects(never());
    for (const bool zeroBlockDim : {true, false}) {
        SCOPED_TRACE(zeroBlockDim);
        rtTaskDesc_t desc = {};
        desc.type = RT_MULTIPLE_TASK_TYPE_AICPU_BY_HANDLE;
        desc.u.aicpuTaskDescByHandle.funcHdl = kernel.GetInnerHandle();
        desc.u.aicpuTaskDescByHandle.blockDim = zeroBlockDim ? 0U : 1U;
        desc.u.aicpuTaskDescByHandle.argsInfo.args = zeroBlockDim ? &args : nullptr;
        desc.u.aicpuTaskDescByHandle.argsInfo.argsSize = sizeof(args);
        rtMultipleTaskInfo_t info = {1U, &desc};

        EXPECT_EQ(
            decorator.MultipleTaskInfoLaunch(&info, rt_ut::UnwrapOrNull<Stream>(stream_), RT_KERNEL_DEFAULT),
            RT_ERROR_INVALID_VALUE);
        EXPECT_EQ(desc.u.aicpuTaskDescByHandle.funcHdl, &kernel);
        EXPECT_EQ(desc.u.aicpuTaskDescByHandle.blockDim, zeroBlockDim ? 0U : 1U);
        EXPECT_EQ(desc.u.aicpuTaskDescByHandle.argsInfo.args, zeroBlockDim ? &args : nullptr);
    }
}

TEST_F(ApiTest, MultipleTaskByHandleRejectsInvalidHandleBeforeLaunch)
{
    rtInnerObject invalidHandle;
    InitializeInnerObject(invalidHandle, 0U, nullptr);
    ApiImpl impl;
    ApiErrorDecorator decorator(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::MultipleTaskInfoLaunch).expects(never());
    for (const bool nullHandle : {true, false}) {
        SCOPED_TRACE(nullHandle);
        rtTaskDesc_t desc = {};
        desc.type = RT_MULTIPLE_TASK_TYPE_AICPU_BY_HANDLE;
        void* const handle = nullHandle ? nullptr : static_cast<void*>(&invalidHandle);
        desc.u.aicpuTaskDescByHandle.funcHdl = handle;
        desc.u.aicpuTaskDescByHandle.blockDim = 1U;
        rtMultipleTaskInfo_t info = {1U, &desc};

        EXPECT_EQ(
            decorator.MultipleTaskInfoLaunch(&info, rt_ut::UnwrapOrNull<Stream>(stream_), RT_KERNEL_DEFAULT),
            nullHandle ? RT_ERROR_INVALID_VALUE : RT_ERROR_INVALID_HANDLE);
        EXPECT_EQ(desc.u.aicpuTaskDescByHandle.funcHdl, handle);
    }
}

TEST_F(ApiTest, acl_get_avail_event_num_validation)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::GetAvailEventNum).expects(never());

    EXPECT_EQ(aclApi->GetAvailEventNum(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(cce::runtime::AclGetAvailEventNum(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_get_avail_event_num_success)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t expected = 10U;
    uint32_t eventCount = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::GetAvailEventNum)
        .expects(once())
        .with(outBoundP(&expected, sizeof(expected)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclGetAvailEventNum(&eventCount), ACL_SUCCESS);
    EXPECT_EQ(eventCount, expected);
}

TEST_F(ApiTest, acl_get_avail_event_num_context_null)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t eventCount = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::GetAvailEventNum)
        .expects(once())
        .with(eq(&eventCount))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));

    EXPECT_EQ(cce::runtime::AclGetAvailEventNum(&eventCount), ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(ApiTest, acl_remaining_09_event_output_and_flag_validation)
{
    EXPECT_EQ(AclEventCreate(nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclEventCreateExWithFlag(nullptr, ACL_EVENT_SYNC), ACL_ERROR_RT_PARAM_INVALID);
    aclrtEvent output = reinterpret_cast<aclrtEvent>(0x1234);
    const auto sentinel = output;
    EXPECT_EQ(AclEventCreateWithFlag(&output, 0U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclEventCreateWithFlag(&output, ACL_EVENT_DEVICE_USE_ONLY | ACL_EVENT_SYNC), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclEventCreateExWithFlag(&output, ACL_EVENT_IPC | ACL_EVENT_SYNC), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(output, sentinel);
    rtInnerObject invalid;
    InitializeInnerObject(invalid, 0U, nullptr);
    EXPECT_EQ(AclEventDestroy(&invalid), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(AclEventDestroy(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_09_event_exported_handle_and_current_target)
{
    rtEvent_t original = nullptr;
    ASSERT_EQ(rtEventCreate(&original), ACL_SUCCESS);
    auto* realEvent = rt_ut::UnwrapOrNull<Event>(original);
    ASSERT_NE(realEvent, nullptr);
    auto* aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    auto* target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::EventCreate)
        .expects(once())
        .with(outBoundP(&realEvent, sizeof(realEvent)), eq(uint64_t{RT_EVENT_DEFAULT}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::EventCreate)
        .expects(once())
        .with(outBoundP(&realEvent, sizeof(realEvent)), eq(uint64_t{ACL_EVENT_TIME_LINE}))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::EventCreateEx)
        .expects(once())
        .with(outBoundP(&realEvent, sizeof(realEvent)), eq(uint64_t{ACL_EVENT_SYNC}))
        .will(returnValue(RT_ERROR_NONE));
    aclrtEvent output = nullptr;
    EXPECT_EQ(AclEventCreate(&output), ACL_SUCCESS);
    EXPECT_EQ(output, original);
    EXPECT_EQ(AclEventCreateWithFlag(&output, ACL_EVENT_TIME_LINE), ACL_SUCCESS);
    EXPECT_EQ(output, original);
    EXPECT_EQ(AclEventCreateExWithFlag(&output, ACL_EVENT_SYNC), ACL_SUCCESS);
    EXPECT_EQ(output, original);
    // All three mocked creations export the same pre-existing object; destroy it exactly once.
    EXPECT_EQ(AclEventDestroy(original), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_remaining_09_event_unsupported_and_failure_preserve_output)
{
    auto* aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    auto* target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::EventCreate)
        .expects(once())
        .with(mockcpp::any(), eq(uint64_t{4U}))
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(target, &Api::EventCreateEx)
        .expects(once())
        .with(mockcpp::any(), eq(uint64_t{ACL_EVENT_SYNC}))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    aclrtEvent output = reinterpret_cast<aclrtEvent>(0x1234);
    const auto sentinel = output;
    EXPECT_EQ(AclEventCreateWithFlag(&output, 4U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclEventCreateExWithFlag(&output, ACL_EVENT_SYNC), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(output, sentinel);
}

TEST_F(ApiTest, acl_remaining_09_event_capability_is_checked_before_target)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    aclrtEvent output = nullptr;
    EXPECT_EQ(AclEventCreateWithFlag(&output, ACL_EVENT_EXTERNAL), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclEventCreateExWithFlag(&output, ACL_EVENT_IPC), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(output, nullptr);
}

TEST_F(ApiTest, acl_remaining_10_event_time_guards_and_shared_validation)
{
    float ms = 9.0F;
    uint64_t timestamp = 7U;
    rtInnerObject invalid;
    InitializeInnerObject(invalid, 0U, nullptr);
    EXPECT_EQ(AclEventElapsedTime(&ms, &invalid, nullptr), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(AclEventElapsedTime(&ms, nullptr, &invalid), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(AclEventGetTimeStamp(&timestamp, &invalid), ACL_ERROR_RT_INVALID_HANDLE);
    EXPECT_EQ(AclEventElapsedTime(nullptr, nullptr, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclEventGetTimeStamp(nullptr, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_FLOAT_EQ(ms, 9.0F);
    EXPECT_EQ(timestamp, 7U);
}

TEST_F(ApiTest, acl_remaining_10_event_time_routes_existing_event_api)
{
    rtEvent_t start = nullptr;
    rtEvent_t end = nullptr;
    ASSERT_EQ(rtEventCreate(&start), ACL_SUCCESS);
    ASSERT_EQ(rtEventCreate(&end), ACL_SUCCESS);
    auto* startObject = rt_ut::UnwrapOrNull<Event>(start);
    auto* endObject = rt_ut::UnwrapOrNull<Event>(end);
    ASSERT_NE(startObject, nullptr);
    ASSERT_NE(endObject, nullptr);
    auto* api = ApiEvent::Instance();
    ASSERT_NE(api, nullptr);
    float measuredMs = 1.5F;
    uint64_t measuredTimestamp = 12345U;
    MOCKER_CPP_VIRTUAL(api, &ApiEvent::EventElapsedTime)
        .expects(once())
        .with(outBoundP(&measuredMs, sizeof(measuredMs)), eq(startObject), eq(endObject))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(api, &ApiEvent::EventGetTimeStamp)
        .expects(once())
        .with(outBoundP(&measuredTimestamp, sizeof(measuredTimestamp)), eq(startObject))
        .will(returnValue(RT_ERROR_NONE));
    float ms = 0.0F;
    uint64_t timestamp = 0U;
    EXPECT_EQ(AclEventElapsedTime(&ms, start, end), ACL_SUCCESS);
    EXPECT_FLOAT_EQ(ms, measuredMs);
    EXPECT_EQ(AclEventGetTimeStamp(&timestamp, start), ACL_SUCCESS);
    EXPECT_EQ(timestamp, measuredTimestamp);
    EXPECT_EQ(rtEventDestroy(end), ACL_SUCCESS);
    EXPECT_EQ(rtEventDestroy(start), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_remaining_10_event_time_preserves_unsupported_mapping)
{
    auto* api = ApiEvent::Instance();
    ASSERT_NE(api, nullptr);
    MOCKER_CPP_VIRTUAL(api, &ApiEvent::EventElapsedTime)
        .expects(once())
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    MOCKER_CPP_VIRTUAL(api, &ApiEvent::EventGetTimeStamp)
        .expects(once())
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    float ms = 9.0F;
    uint64_t timestamp = 7U;
    EXPECT_EQ(AclEventElapsedTime(&ms, nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclEventGetTimeStamp(&timestamp, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_FLOAT_EQ(ms, 9.0F);
    EXPECT_EQ(timestamp, 7U);
}

TEST_F(ApiTest, acl_remaining_10_event_time_instance_failure_precedes_handles)
{
    MOCKER_CPP(&ApiEvent::Instance).stubs().will(returnValue(static_cast<ApiEvent*>(nullptr)));
    rtInnerObject invalid;
    InitializeInnerObject(invalid, 0U, nullptr);
    float ms = 0.0F;
    uint64_t timestamp = 0U;
    EXPECT_EQ(AclEventElapsedTime(&ms, &invalid, &invalid), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclEventGetTimeStamp(&timestamp, &invalid), ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiTest, acl_device_get_stream_priority_range_optional_outputs)
{
    int32_t least = -1;
    int32_t greatest = -1;
    EXPECT_EQ(cce::runtime::AclDeviceGetStreamPriorityRange(&least, &greatest), ACL_SUCCESS);
    EXPECT_EQ(least, RT_STREAM_LEAST_PRIORITY);
    EXPECT_EQ(greatest, RT_STREAM_GREATEST_PRIORITY);

    least = -1;
    greatest = -1;
    EXPECT_EQ(cce::runtime::AclDeviceGetStreamPriorityRange(&least, nullptr), ACL_SUCCESS);
    EXPECT_EQ(least, RT_STREAM_LEAST_PRIORITY);
    EXPECT_EQ(cce::runtime::AclDeviceGetStreamPriorityRange(nullptr, &greatest), ACL_SUCCESS);
    EXPECT_EQ(greatest, RT_STREAM_GREATEST_PRIORITY);
    EXPECT_EQ(cce::runtime::AclDeviceGetStreamPriorityRange(nullptr, nullptr), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_device_get_stream_priority_range_both_null_forwards_error)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetStreamPriorityRange)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    EXPECT_EQ(cce::runtime::AclDeviceGetStreamPriorityRange(nullptr, nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_01_limit_validation)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetLimit).expects(never());
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSetLimit).expects(never());
    EXPECT_EQ(
        AclDeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, nullptr),
        ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(
        AclDeviceSetLimit(-1, ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 1U),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_01_limit_routes_execution_and_output)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t expected = 271U;
    uint32_t actual = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetLimit)
        .expects(once())
        .with(eq(RT_LIMIT_TYPE_SIMT_STACK_SIZE), outBoundP(&expected, sizeof(expected)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclDeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, &actual), ACL_SUCCESS);
    EXPECT_EQ(actual, expected);
}

TEST_F(ApiTest, acl_remaining_01_limit_propagates_backend_error)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t actual = 271U;
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetLimit).expects(once()).will(returnValue(RT_ERROR_CONTEXT_NULL));
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        AclDeviceGetLimit(ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, &actual),
        ACL_ERROR_RT_CONTEXT_NULL);
    EXPECT_EQ(actual, 271U);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(
        DlogRecordContains("limit=DEV_LIMIT_SIMT_STACK_SIZE(0), executionRtLimit=LIMIT_TYPE_SIMT_STACK_SIZE(1)."));
#else
    EXPECT_TRUE(DlogRecordContains("limit=0, executionRtLimit=1."));
#endif
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_remaining_01_config_capability_precedes_null_check)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    EXPECT_EQ(AclDeviceGetSuspendConfig(0, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_remaining_01_config_validation)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    EXPECT_EQ(AclDeviceGetSuspendConfig(0, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, nullptr), ACL_ERROR_RT_PARAM_INVALID);
    rtDeviceSuspendConfig execution{};
    execution.mode = static_cast<rtDeviceSuspendMode>(2);
    EXPECT_EQ(
        AclDeviceSetSuspendConfig(0, static_cast<aclrtDeviceSuspendMode>(2), &execution), ACL_ERROR_RT_PARAM_INVALID);
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &execution), ACL_ERROR_RT_PARAM_INVALID);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003",
        {"config->mode", RUNTIME_ENABLE_ENUM_LOG_NAMES ? "DEVICE_SUSPEND_MODE_DEVICE(1) (executionRtMode=UNKNOWN(2))" :
                                                         "1 (executionRtMode=2)"});
    execution.mode = RT_DEVICE_SUSPEND_MODE_DEVICE;
    execution.taskInterval = 1025U;
    ut::ClearErrMsgIfEnabled();
    EXPECT_EQ(AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &execution), ACL_ERROR_RT_PARAM_INVALID);
    ut::ExpectErrMsgFieldsIfEnabled(
        "EE1003", {"config->taskInterval", "1025 compute tasks", "[0, 1024] compute tasks"});
    execution.taskInterval = 1024U;
    execution.reserved[0] = 1U;
    EXPECT_EQ(AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &execution), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_01_config_routes_active_target)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    uint32_t realDeviceId = 7U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .stubs()
        .with(eq(0U), outBoundP(&realDeviceId, sizeof(realDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::CheckDeviceIdIsValid).stubs().will(returnValue(RT_ERROR_NONE));
    rtDeviceSuspendConfig expected{};
    expected.mode = RT_DEVICE_SUSPEND_MODE_DEVICE;
    expected.taskInterval = 19U;
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceGetSuspendConfig)
        .expects(once())
        .with(eq(7), outBoundP(&expected, sizeof(expected)))
        .will(returnValue(RT_ERROR_NONE));
    rtDeviceSuspendConfig actual{};
    EXPECT_EQ(AclDeviceGetSuspendConfig(0, &actual), ACL_SUCCESS);
    EXPECT_EQ(actual.taskInterval, 19U);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSetSuspendConfig)
        .expects(once())
        .with(eq(7), eq(static_cast<const rtDeviceSuspendConfig*>(&actual)))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclDeviceSetSuspendConfig(0, ACL_RT_DEVICE_SUSPEND_MODE_DEVICE, &actual), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_remaining_01_limit_set_converts_device_id)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t realDeviceId = 13U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .expects(once())
        .with(eq(0U), outBoundP(&realDeviceId, sizeof(realDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSetLimit)
        .expects(once())
        .with(eq(13), eq(RT_LIMIT_TYPE_SIMT_STACK_SIZE), eq(66U))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclDeviceSetLimit(0, ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 66U), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_remaining_01_limit_set_logs_backend_error)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    uint32_t realDeviceId = 13U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .expects(once())
        .with(eq(0U), outBoundP(&realDeviceId, sizeof(realDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSetLimit)
        .expects(once())
        .with(eq(13), eq(RT_LIMIT_TYPE_STACK_SIZE), eq(66U))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));
    ClearLastDlogRecordLine();
    EXPECT_EQ(
        AclDeviceSetLimit(0, ACL_RT_DEV_LIMIT_SIMD_STACK_SIZE, RT_LIMIT_TYPE_STACK_SIZE, 66U),
        ACL_ERROR_RT_CONTEXT_NULL);
#if RUNTIME_ENABLE_ENUM_LOG_NAMES
    EXPECT_TRUE(DlogRecordContains(
        "device_id=0, limit=DEV_LIMIT_SIMD_STACK_SIZE(2), executionRtLimit=LIMIT_TYPE_STACK_SIZE(3), value=66."));
#else
    EXPECT_TRUE(DlogRecordContains("device_id=0, limit=2, executionRtLimit=3, value=66."));
#endif
    ClearLastDlogRecordLine();
}

TEST_F(ApiTest, acl_remaining_01_limit_set_map_failure_skips_backend)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSetLimit).expects(never());
    EXPECT_EQ(
        AclDeviceSetLimit(0, ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE, RT_LIMIT_TYPE_SIMT_STACK_SIZE, 66U),
        ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_02_l2_cache_routes_active_target)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceL2CacheFlush)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(AclDeviceL2CacheFlush(nullptr), ACL_SUCCESS);
    EXPECT_EQ(AclDeviceL2CacheFlush(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_remaining_02_execution_capability_precedes_reserved_flag)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    EXPECT_EQ(AclDeviceSuspendExecution(0, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclDeviceResumeExecution(0, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_remaining_02_execution_flag_validation)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    EXPECT_EQ(AclDeviceSuspendExecution(0, 1U), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(AclDeviceResumeExecution(0, 1U), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_02_execution_device_mapping)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    uint32_t realDeviceId = 7U;
    MOCKER_CPP_VIRTUAL(Runtime::Instance(), &Runtime::ChgUserDevIdToDeviceId)
        .stubs()
        .with(eq(0U), outBoundP(&realDeviceId, sizeof(realDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Runtime::CheckDeviceIdIsValid).stubs().with(eq(7)).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceSuspendExecution)
        .expects(once())
        .with(eq(7), eq(0U))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceResumeExecution)
        .expects(once())
        .with(eq(7), eq(0U))
        .will(returnValue(RT_ERROR_NONE));
    EXPECT_EQ(AclDeviceSuspendExecution(0, 0U), ACL_SUCCESS);
    EXPECT_EQ(AclDeviceResumeExecution(0, 0U), ACL_SUCCESS);
}

TEST_F(ApiTest, acl_remaining_02_abort_timeout_validation)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    EXPECT_EQ(AclDeviceTaskAbort(0, UINT32_MAX), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_remaining_02_abort_maps_device_and_propagates_backend_error)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    Runtime* const runtime = Runtime::Instance();
    ASSERT_NE(runtime, nullptr);
    Driver* const driver = runtime->driverFactory_.GetDriver(runtime->GetDriverType());
    ASSERT_NE(driver, nullptr);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(true));
    uint32_t realDeviceId = 1U;
    int32_t deviceCount = 2;
    MOCKER_CPP_VIRTUAL(runtime, &Runtime::ChgUserDevIdToDeviceId)
        .expects(once())
        .with(eq(0U), outBoundP(&realDeviceId, sizeof(realDeviceId)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(driver, &Driver::GetDeviceCount)
        .expects(once())
        .with(outBoundP(&deviceCount, sizeof(deviceCount)))
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(target, &Api::DeviceTaskAbort)
        .expects(once())
        .with(eq(int32_t{1}), eq(uint32_t{19}))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));
    EXPECT_EQ(AclDeviceTaskAbort(0, 19U), ACL_ERROR_RT_CONTEXT_NULL);
}

TEST_F(ApiTest, acl_remaining_02_missing_frontend_instance)
{
    MOCKER_CPP(&AclApi::Instance).stubs().will(returnValue(static_cast<AclApi*>(nullptr)));
    EXPECT_EQ(AclDeviceL2CacheFlush(nullptr), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclDeviceResumeExecution(0, 0U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclDeviceSuspendExecution(0, 0U), ACL_ERROR_RT_INTERNAL_ERROR);
    EXPECT_EQ(AclDeviceTaskAbort(0, 1U), ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiTest, acl_remaining_02_abort_handles_both_unsupported_code_domains)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    MOCKER_CPP_VIRTUAL(aclApi, &AclApi::DeviceTaskAbort)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT))
        .then(returnValue(ACL_ERROR_RT_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(AclDeviceTaskAbort(0, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(AclDeviceTaskAbort(0, 1U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

namespace {
void ExpectFreeStreamNumSupport(bool supported, unsigned int queries = 1U)
{
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature)
        .expects(exactly(queries))
        .with(eq(CHIP_CLOUD), eq(RtOptionalFeatureType::RT_FEATURE_STREAM_GET_AVILIABLE_NUM))
        .will(returnValue(supported));
}
} // namespace

TEST_F(ApiTest, acl_get_free_stream_num_unsupported)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ExpectFreeStreamNumSupport(false, 2U);
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum).expects(never());

    uint32_t streamCount = 11U;
    EXPECT_EQ(cce::runtime::AclGetFreeStreamNum(&streamCount), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(streamCount, 11U);
    EXPECT_EQ(cce::runtime::AclGetFreeStreamNum(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiTest, acl_get_free_stream_num_validation)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ExpectFreeStreamNumSupport(true);
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum).expects(never());

    EXPECT_EQ(aclApi->GetFreeStreamNum(nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(cce::runtime::AclGetFreeStreamNum(nullptr), ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiTest, acl_get_free_stream_num_success)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ExpectFreeStreamNumSupport(true);
    uint32_t expected = 11U;
    uint32_t streamCount = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum)
        .expects(once())
        .with(outBoundP(&expected, sizeof(expected)))
        .will(returnValue(RT_ERROR_NONE));

    EXPECT_EQ(cce::runtime::AclGetFreeStreamNum(&streamCount), ACL_SUCCESS);
    EXPECT_EQ(streamCount, expected);
}

TEST_F(ApiTest, acl_get_free_stream_num_context_null)
{
    AclApi* const aclApi = AclApi::Instance();
    ASSERT_NE(aclApi, nullptr);
    Api* const target = aclApi->GetImpl();
    ASSERT_NE(target, nullptr);
    ExpectFreeStreamNumSupport(true);
    uint32_t streamCount = 0U;
    MOCKER_CPP_VIRTUAL(target, &Api::GetFreeStreamNum)
        .expects(once())
        .with(eq(&streamCount))
        .will(returnValue(RT_ERROR_CONTEXT_NULL));

    EXPECT_EQ(cce::runtime::AclGetFreeStreamNum(&streamCount), ACL_ERROR_RT_CONTEXT_NULL);
}
