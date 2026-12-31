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
#include "mockcpp/mockcpp.hpp"
#define protected public
#define private public
#include "runtime/rt.h"
#include "rt_external_mem.h"
#include "rt_inner_mem.h"
#include "rts/rts.h"
#include "rts_dqs.h"
#include "context.hpp"
#include "stream.hpp"
#include "stream_launch_manager.hpp"
#include "raw_device.hpp"
#include "api.hpp"
#include "api_host_memory.hpp"
#include "api_impl.hpp"
#include "api_impl_creator.hpp"
#include "api_impl_event.hpp"
#include "api_error.hpp"
#include "acl/acl_api_error.hpp"
#include "api_decorator.hpp"
#include "api_profile_decorator.hpp"
#include "api_profile_log_decorator.hpp"
#include "profiler.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "logger.hpp"
#include "rdma_task.h"
#include "task_info_v100.h"
#include "ffts_task.h"
#include "rt_unwrap.h"
#include "dqs/task_dqs.hpp"
#include "printf.hpp"
#include "parse_kernel_dfx_info.hpp"
#include "engine_factory.hpp"
#include "stars_engine.hpp"
#include "binary_loader.hpp"
#include "ipc_event.hpp"
#include "event_expanding.hpp"
#include "event_pool.hpp"
#include "stub_task.hpp"
#include "rt_inner_model.h"
#include "rt_inner_xpu.h"
#include "inner_kernel.h"
#include "xpu_aicpu_c.hpp"
#include "model.hpp"
#include "capture_model.hpp"
#include "capture_func.hpp"
#include "capture_adapt.hpp"
#include "capture_model_utils.hpp"
#include "aclgraph_cond_task.h"
#include "logic_sq.hpp"
#include "logic_sq_manage.hpp"
#include "jetty_manager.h"
#include "jetty_pool.h"
#include "stream_jetty_handler.h"
#include "stars_david.hpp"
#include "david_sqe_adapter.hpp"
#include "device_snapshot.hpp"
#include "snapshot_process_helper.hpp"
#include "snapshot_callback_manager.hpp"
#include "snapshot_socket.hpp"
#include "notify.hpp"
#include "event.hpp"
#include "funcsymbol_table.hpp"
#include "symbol_table.hpp"
#include "task_to_sqe.hpp"
#include "runtime_task_manager.h"
#include "program.hpp"
#include "memory_task.h"
#include "memset_common.h"
#include "stream_c.hpp"
#include "device_sq_cq_pool.hpp"
#include "device_error_proc.hpp"
#include "resource_id_allocator.hpp"
#undef protected
#undef private

#include "rt_error_codes.h"
#include "acl_rt_memory_dispatch.h"
#include "acl_rt_soc_dispatch.h"
#include "sq_exec_times_addr_task.h"
#include "stars_cond_isa_helper.hpp"
#include "stars_model_execute_cond_isa_define.hpp"
#include "inner_thread_local.hpp"

using namespace cce::runtime;

namespace {
void TinyErrorInfoUpdate(StarsDeviceErrorInfo* const errorInfo, const uint32_t streamId, const uint32_t pos)
{
    UNUSED(errorInfo);
    UNUSED(streamId);
    UNUSED(pos);
}
} // namespace

class TinyStubTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "TinyStubTest test start" << std::endl; }

    static void TearDownTestCase() { std::cout << "TinyStubTest test start end" << std::endl; }

    virtual void SetUp() {}

    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(TinyStubTest, launch_manager_stubs)
{
    uint32_t mode = UINT32_MAX;
    EXPECT_EQ(StreamLaunchManager::SetLaunchBlockingMode(nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(StreamLaunchManager::GetLaunchBlockingMode(nullptr, &mode), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(mode, UINT32_MAX);
    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchBegin(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(StreamLaunchManager::NonBlockingLaunchEnd(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(StreamLaunchManager::SynchronizeIfNeeded(nullptr), RT_ERROR_NONE);
    EXPECT_FALSE(StreamLaunchManager::ShouldLaunchBlock(nullptr));
    StreamLaunchManager::ReleaseLaunchManager(nullptr);
}

TEST_F(TinyStubTest, context_dfx_stubs_preserve_state_and_outputs)
{
    Context ctx(nullptr, false);
    const auto initialState = ctx.GetState();
    uint32_t count = 0x1234U;
    rtProfDataInfo_t data = {};
    data.totalcycle = 0x5678U;
    EXPECT_EQ(ctx.ModelGetNodes(nullptr, &count), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.ModelDebugDotPrint(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.ModelDebugJsonPrint(nullptr, nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.GetOnlineProfData(nullptr, &data, 1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.GetSatStatusForStars(sizeof(uint64_t), nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(count, 0x1234U);
    EXPECT_EQ(data.totalcycle, 0x5678U);
    EXPECT_EQ(ctx.GetState(), initialState);
}

TEST_F(TinyStubTest, device_flags_are_unsupported)
{
    for (const uint32_t mode : {0U, 1U, 2U, 4U, 3U, UINT32_MAX}) {
        EXPECT_EQ(rtSetDeviceFlags(mode), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    }
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(rtGetDeviceFlags(&flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
    EXPECT_EQ(rtGetDeviceFlags(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, soc_spec_stub_preserves_output)
{
    char value[] = "unchanged";
    EXPECT_EQ(AclGetSocSpec("aicore", "padding_size", value, sizeof(value)), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_STREQ(value, "unchanged");
    EXPECT_EQ(AclGetSocSpec(nullptr, nullptr, nullptr, 0U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, memory_dispatch_stubs_preserve_outputs)
{
    int32_t sentinel = 0;
    void* ptr = &sentinel;
    uint32_t count = 1U;
    EXPECT_EQ(
        AclMemAlloc(&ptr, 1U, ACL_MEM_MALLOC_HUGE_FIRST, RT_MEM_ADVISE_NONE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ptr, &sentinel);
    EXPECT_EQ(AclMallocHost(&ptr, 1U, DEFAULT_MODULEID), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ptr, &sentinel);
    EXPECT_EQ(AclHostGetDevicePointerAddrRange(nullptr, &count), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(count, 1U);
    const int32_t src = 1;
    const void* srcAddr = &src;
    EXPECT_EQ(
        AclMemcpyAsyncWithOffset(
            &ptr, sizeof(sentinel), 0U, &srcAddr, sizeof(src), 0U, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE,
            RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ptr, &sentinel);
    EXPECT_EQ(srcAddr, &src);
    EXPECT_EQ(sentinel, 0);
}

TEST_F(TinyStubTest, memory_entry_stubs_preserve_outputs)
{
    uint32_t sentinel = 0U;
    void* devPtr = &sentinel;
    void* hostPtr = &sentinel;
    rtPtrAttributes_t attributes = {};
    attributes.location.id = 3U;

    EXPECT_EQ(rtMalloc(&devPtr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMallocHost(&hostPtr, 64U, DEFAULT_MODULEID), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsPointerGetAttributes(devPtr, &attributes), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsFreeHost(hostPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtFlushCache(devPtr, 64U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtInvalidCache(devPtr, 64U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsMemFlushCache(devPtr, 64U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsMemInvalidCache(devPtr, 64U), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, static_cast<void*>(&sentinel));
    EXPECT_EQ(hostPtr, static_cast<void*>(&sentinel));
    EXPECT_EQ(attributes.location.id, 3U);
}

TEST_F(TinyStubTest, memory_error_stubs_skip_validation)
{
    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(api.DevMalloc(nullptr, 0U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.DevMallocCached(nullptr, 0U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.PtrGetAttributes(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.FlushCache(0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.InvalidCache(0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.MemGetInfoEx(RT_MEMORYINFO_HBM, nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.CheckMemType(nullptr, 0U, 0U, nullptr, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(api.GetMemUsageInfo(0U, nullptr, 0U, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, memory_allocation_error_stubs_preserve_output)
{
    ApiErrorDecorator api(nullptr);
    uint32_t storage = 0U;
    void* devPtr = &storage;

    EXPECT_EQ(api.DevMalloc(&devPtr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, static_cast<void*>(&storage));
    EXPECT_EQ(api.DevMallocCached(&devPtr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, static_cast<void*>(&storage));
    EXPECT_EQ(storage, 0U);
}

TEST_F(TinyStubTest, pointer_attributes_error_stub_preserves_output)
{
    ApiErrorDecorator api(nullptr);
    uint32_t storage = 0U;
    rtPtrAttributes_t attributes = {};
    attributes.location.id = 3U;
    attributes.location.type = RT_MEMORY_LOC_DEVICE;
    attributes.pageSize = 4096U;
    attributes.hostPtr = &storage;
    attributes.devicePtr = &attributes;

    EXPECT_EQ(api.PtrGetAttributes(&storage, &attributes), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(attributes.location.id, 3U);
    EXPECT_EQ(attributes.location.type, RT_MEMORY_LOC_DEVICE);
    EXPECT_EQ(attributes.pageSize, 4096U);
    EXPECT_EQ(attributes.hostPtr, static_cast<void*>(&storage));
    EXPECT_EQ(attributes.devicePtr, static_cast<void*>(&attributes));
}

TEST_F(TinyStubTest, memory_info_error_stub_preserves_outputs)
{
    ApiErrorDecorator api(nullptr);
    size_t freeSize = 17U;
    size_t totalSize = 23U;

    EXPECT_EQ(api.MemGetInfoEx(RT_MEMORYINFO_HBM, &freeSize, &totalSize), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(freeSize, 17U);
    EXPECT_EQ(totalSize, 23U);
}

TEST_F(TinyStubTest, memory_type_error_stub_preserves_outputs)
{
    ApiErrorDecorator api(nullptr);
    uint32_t storage = 0U;
    void* address = &storage;
    uint32_t checkResult = 17U;

    EXPECT_EQ(api.CheckMemType(&address, 1U, 0U, &checkResult, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(address, static_cast<void*>(&storage));
    EXPECT_EQ(checkResult, 17U);
    EXPECT_EQ(storage, 0U);
}

TEST_F(TinyStubTest, memory_usage_error_stub_preserves_outputs)
{
    ApiErrorDecorator api(nullptr);
    rtMemUsageInfo_t info = {};
    info.name[0] = 'x';
    info.curMemSize = 64U;
    info.memPeakSize = 128U;
    info.reserved[0] = 23U;
    size_t outputNum = 17U;

    EXPECT_EQ(api.GetMemUsageInfo(0U, &info, 1U, &outputNum), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(info.name[0], 'x');
    EXPECT_EQ(info.curMemSize, 64U);
    EXPECT_EQ(info.memPeakSize, 128U);
    EXPECT_EQ(info.reserved[0], 23U);
    EXPECT_EQ(outputNum, 17U);
}

TEST_F(TinyStubTest, acl_allocation_error_stub_preserves_output)
{
    AclApiErrorDecorator api(nullptr);
    uint32_t storage = 0U;
    void* devPtr = &storage;
    const aclrtMallocConfig cfg = {};

    EXPECT_EQ(
        api.DevMalloc(&devPtr, 64U, ACL_MEM_MALLOC_NORMAL_ONLY, RT_MEM_ADVISE_NONE, &cfg),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, static_cast<void*>(&storage));
    EXPECT_EQ(storage, 0U);
    EXPECT_EQ(
        api.DevMalloc(nullptr, 0U, ACL_MEM_MALLOC_NORMAL_ONLY, RT_MEM_ADVISE_NONE, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, acl_memcpy2d_error_stubs_preserve_destination)
{
    AclApiErrorDecorator api(nullptr);
    const uint32_t source = 17U;
    uint32_t destination = 23U;

    EXPECT_EQ(
        api.MemCopy2DSync(
            &destination, sizeof(destination), &source, sizeof(source), sizeof(source), 1U, ACL_MEMCPY_HOST_TO_HOST,
            RT_MEMCPY_HOST_TO_HOST),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(destination, 23U);
    EXPECT_EQ(
        api.MemCopy2DAsync(
            &destination, sizeof(destination), &source, sizeof(source), sizeof(source), 1U, ACL_MEMCPY_HOST_TO_HOST,
            RT_MEMCPY_HOST_TO_HOST, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(destination, 23U);
}

TEST_F(TinyStubTest, adc_profiling_is_unsupported_without_task_registration)
{
    ApiImpl impl;
    ApiDecorator decorator(nullptr);
    ApiErrorDecorator error(nullptr);
    for (Api* const api : {static_cast<Api*>(&impl), static_cast<Api*>(&decorator), static_cast<Api*>(&error)}) {
        EXPECT_EQ(api->AdcProfiler(0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(api->AdcProfiler(0x1000U, 64U), RT_ERROR_FEATURE_NOT_SUPPORT);
    }

    EXPECT_EQ(g_taskFuncArrays[CHIP_ASCEND_031].toCommandFunc[TS_TASK_TYPE_ADCPROF], nullptr);
    EXPECT_EQ(g_taskFuncArrays[CHIP_ASCEND_031].toSqeFunc[TS_TASK_TYPE_ADCPROF], nullptr);
}

TEST_F(TinyStubTest, hccl_model_stream_public_stubs_are_unsupported)
{
    uint32_t modelStorage = 0U;
    rtModel_t model = static_cast<void*>(&modelStorage);
    EXPECT_EQ(rtModelAddHcclStream(nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtGetModelByStream(nullptr, &model), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model, static_cast<void*>(&modelStorage));
}

TEST_F(TinyStubTest, hccl_model_get_stream_preserves_outputs_on_invalid_model)
{
    uint32_t count = 17U;
    rtStream_t stream = static_cast<void*>(&count);
    EXPECT_EQ(rtModelGetHcclStream(nullptr, &stream, &count), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(count, 17U);
    EXPECT_EQ(stream, static_cast<void*>(&count));
}

TEST_F(TinyStubTest, hccl_model_stream_internal_capture_providers)
{
    ApiImpl impl;
    EXPECT_EQ(impl.HcclStreamAddToModel(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    CaptureModel model;
    std::vector<Stream*> streams{nullptr};
    EXPECT_EQ(model.CollectHcclStreams(streams), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(streams, (std::vector<Stream*>{nullptr}));
}

TEST_F(TinyStubTest, model_task_get_enabled_not_support)
{
    ApiImpl impl;
    ApiErrorDecorator errorApi(&impl);
    ApiDecorator api(&errorApi);
    uint32_t isEnabled = 9U;
    rtTask_t task = &isEnabled;

    EXPECT_EQ(impl.ModelTaskGetEnabled(task, &isEnabled), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(isEnabled, 9U);
    EXPECT_EQ(errorApi.ModelTaskGetEnabled(task, &isEnabled), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(isEnabled, 9U);
    EXPECT_EQ(api.ModelTaskGetEnabled(task, &isEnabled), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(isEnabled, 9U);
    EXPECT_EQ(errorApi.ModelTaskGetEnabled(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, model_task_enable_not_support_preserves_task_state)
{
    ApiImpl impl;
    ApiErrorDecorator errorApi(&impl);
    ApiDecorator api(&impl);
    TaskInfo task{};
    task.isEnabled = 0U;
    for (Api* const provider : {static_cast<Api*>(&impl), static_cast<Api*>(&errorApi), static_cast<Api*>(&api)}) {
        EXPECT_EQ(provider->ModelTaskEnable(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(provider->ModelTaskEnable(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(task.isEnabled, 0U);
        EXPECT_EQ(task.updateInfo, nullptr);
    }
}

TEST_F(TinyStubTest, capture_model_state_update_not_support_preserves_task)
{
    CaptureModel model(RT_MODEL_NORMAL);
    TaskInfo task{};
    task.isEnabled = 1U;
    const auto status = model.GetCaptureModelStatus();
    EXPECT_FALSE(model.SupportsFixedTask(&task));
    EXPECT_FALSE(model.SupportsFixedTask(nullptr));
    EXPECT_EQ(model.RequestTaskEnabled(&task, false), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(model.RequestTaskEnabled(&task, true), RT_ERROR_FEATURE_NOT_SUPPORT);
    bool hasWork = true;
    EXPECT_EQ(model.PrepareCompactTaskUpdates(hasWork), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(hasWork);
    EXPECT_EQ(task.isEnabled, 1U);
    EXPECT_EQ(task.updateInfo, nullptr);
    EXPECT_EQ(model.GetCaptureModelStatus(), status);
}

TEST_F(TinyStubTest, capture_model_sqe_update_stubs_preserve_buffers)
{
    TaskInfo task{};
    auto buffer = std::make_shared<uint64_t>(0x1234U);
    std::shared_ptr<void> hostBuffer = buffer;
    EXPECT_EQ(AllocateTaskSqeBuffer(&task, hostBuffer), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(hostBuffer.get(), buffer.get());
    EXPECT_FALSE(NeedReadNormalTaskSqeFromDevice(&task));
    EXPECT_EQ(ConstructTaskDisabledSqes(&task, buffer.get()), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(*buffer, 0x1234U);
}

TEST_F(TinyStubTest, capture_model_update_completion_stubs_preserve_pending_item)
{
    TaskInfo task{};
    TaskUpdateInfo updateInfo{};
    task.updateInfo = &updateInfo;
    task.isEnabled = 1U;
    TaskUpdateItem item{};
    item.launchNo = 3U;
    item.enabledUpdate = TaskEnabledUpdate::DISABLE;
    item.hasParams = true;
    auto buffer = std::make_shared<uint64_t>(0x1234U);
    item.hostSqeBuffer = buffer;
    updateInfo.updateQueue.push(item);
    TaskUpdateItemPostProc(&task, item);
    PopCompletedTaskGroupUpdateItems(&task, item.launchNo);
    EXPECT_EQ(item.enabledUpdate, TaskEnabledUpdate::DISABLE);
    EXPECT_TRUE(item.hasParams);
    EXPECT_EQ(item.hostSqeBuffer.get(), buffer.get());
    EXPECT_EQ(task.isEnabled, 1U);
    ASSERT_EQ(updateInfo.updateQueue.size(), 1U);
    EXPECT_EQ(updateInfo.updateQueue.front().launchNo, 3U);
    EXPECT_EQ(updateInfo.updateQueue.front().hostSqeBuffer.get(), buffer.get());
}

TEST_F(TinyStubTest, SqExecTimesAddrTasksAreUnsupported)
{
    EXPECT_EQ(SendTaskToSetSqExecTimesAddr(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(SendTaskToUnsetSqExecTimesAddr(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ConditionalModelExecuteKeepsNopCounterInstructions)
{
    const rtChipType_t originalChipType = InnerThreadLocalContainer::GetCurrentChipType();
    // Tiny uses the common V100 instruction builders.
    InnerThreadLocalContainer::SetCurrentChipType(CHIP_ADC);
    rtStarsCaptureCondFcPara_t capturePara = {};
    rtStarsModelExeFuncCallPara_t modelPara = {};
    modelPara.modelExecTimesAddr = 0x12345678ULL;
    TransParaToModelExecuteFuncCallPara(capturePara, modelPara);
    RtStarsModelExeFuncCall funcCall = {};
    ConstrucModelExeFuncCall(modelPara, funcCall);

    EXPECT_EQ(modelPara.modelExecTimesAddr, 0ULL);
    EXPECT_EQ(modelPara.endInstrDistance, offsetof(RtStarsModelExeFuncCall, endInstr));
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop0.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop1.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop2.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop3.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop4.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop5.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.addModelExecTimes.u.nops.nop6.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    EXPECT_EQ(funcCall.endInstr.nop.opCode, RT_STARS_COND_ISA_OP_CODE_NOP);
    InnerThreadLocalContainer::SetCurrentChipType(originalChipType);
}

TEST_F(TinyStubTest, resource_id_allocator_tiny_stub) { EXPECT_EQ(CreateResourceIdAllocator(), nullptr); }

TEST_F(TinyStubTest, device_error_update_tiny_stub)
{
    constexpr uint64_t errorCode = 1U;
    std::map<uint64_t, DeviceErrorProc::ErrorInfoUpdateProc> funcMap = {{errorCode, TinyErrorInfoUpdate}};

    UpdateDeviceErrorInfoHookFunc(funcMap);

    ASSERT_EQ(funcMap.size(), 1U);
    ASSERT_NE(funcMap.find(errorCode), funcMap.end());
    EXPECT_EQ(funcMap.at(errorCode), TinyErrorInfoUpdate);
}

TEST_F(TinyStubTest, host_direct_interrepo_apis_not_support)
{
    void* const original = reinterpret_cast<void*>(0x12340000ULL);
    void* devPtr = original;
    EXPECT_EQ(rtHostRegisterByPciAtu(nullptr, 4096U, 0x2U, &devPtr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, original);
    EXPECT_EQ(rtHostUnRegisterByPciAtu(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDirectNotifyRecord(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_c_stub)
{
    rtError_t ret = RT_ERROR_NONE;
    ret = rtCntNotifyCreate(0, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCntNotifyCreateWithFlag(0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCntNotifyDestroy(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtGetCntNotifyAddress(nullptr, nullptr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtGetCntNotifyId(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtWriteValue(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCCULaunch(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtUbDevQueryInfo(QUERY_TYPE_BUFF, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtGetDevResAddress(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtReleaseDevResAddress(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtWriteValuePtr(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtUbDbSend(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtUbDirectSend(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtFusionLaunch(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtDeviceTaskAbort(0, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtStreamTaskClean(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtGetBinaryDeviceBaseAddr(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtBinaryEnumerateFunctions(nullptr, nullptr, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtFftsPlusTaskLaunch(0, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtFftsPlusTaskLaunchWithFlag(0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtRDMASend(0, 0, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtRDMADBSend(0, 0, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtLaunchSqeUpdateTask(0, 0, nullptr, 0, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtRegKernelLaunchFillFunc(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtUnRegKernelLaunchFillFunc(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    // ipc
    ret = rtIpcSetMemoryName(nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcSetMemoryAttr(nullptr, 0, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcDestroyMemoryName(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcOpenMemory(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcCloseMemory(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    int32_t pids[] = {1};
    ret = rtSetIpcMemorySuperPodPid("ipc_key", 0U, pids, 1);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcSetNotifyName(nullptr, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcOpenNotify(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcOpenNotifyWithFlag(nullptr, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsSetCmoDesc(nullptr, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsGetCmoDescSize(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsLaunchReduceAsyncTask(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsLaunchUpdateTask(nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsLaunchCmoAddrTask(nullptr, nullptr, RT_CMO_PREFETCH, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtModelTaskUpdate(nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCmoAddrTaskLaunch(nullptr, 0, RT_CMO_PREFETCH, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtReduceAsyncV2(nullptr, 0, nullptr, 0, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_FP32, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtStreamCreateWithFlagsExternal(nullptr, 0, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsDeviceGetInfo(0, RT_DEV_ATTR_AICORE_CORE_NUM, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_PARAM_INVALID);
    ret = rtSetXpuDevice(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtResetXpuDevice(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtGetXpuDevCount(RT_DEV_TYPE_DPU, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtEventWorkModeSet(0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtEventWorkModeGet(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtIpcEventHandle_t handle;
    rtEvent_t event;
    ret = rtIpcOpenEventHandle(handle, &event);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtIpcGetEventHandle(&event, &handle);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCacheLastTaskOpInfo(nullptr, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtFunctionGetAttribute(nullptr, RT_FUNCTION_ATTR_MAX, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtFuncGetSize(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsFuncGetAddr(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtsFuncGetName(nullptr, 0U, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtLaunchDqsTask(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtMemManagedLocation location;
    ret = rtMemManagedAdvise(nullptr, 0, 0, location);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtMemManagedGetAttr(rtMemRangeAttributeReadMostly, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtMemManagedGetAttrs(nullptr, 0, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtCacheLastTaskExtendInfo(nullptr, 0U);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtMemsetD32(nullptr, 0, 0, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtMemsetD32Async(nullptr, 0, 0, 0, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtStreamBatchMemOp(nullptr, 0U, 0U, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtDeviceL2CacheFlush(nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtHostGetDevicePointerAddrRange(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtDeviceGetPCIBusId(0, nullptr, 0);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtDeviceGetByPCIBusId(nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ModelTaskUpdateUnsupported)
{
    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(api.ModelTaskUpdate(nullptr, 0U, nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);

    rtMdlTaskUpdateInfo_t updateInfo = {};
    EXPECT_EQ(api.ModelTaskUpdate(nullptr, 0U, nullptr, &updateInfo), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, MemRangeHandleUnsupportedWithoutWritingOutput)
{
    void* const ptr = reinterpret_cast<void*>(0x1000U);
    int fd = -1;
    EXPECT_EQ(
        NpuDriver::MemGetHandleForAddressRange(ptr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
    MOCKER(NpuDriver::MemGetHandleForAddressRange).expects(never());
    ApiImpl impl;
    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(
        rtMemGetHandleForAddressRange(ptr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(
        api.MemGetHandleForAddressRange(ptr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(
        impl.MemGetHandleForAddressRange(ptr, 4096U, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0U, &fd),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(fd, -1);
}

TEST_F(TinyStubTest, api_error_stub)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    rtError_t ret = RT_ERROR_NONE;
    ret = api.WriteValuePtr(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyCreate(0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyDestroy(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetCntNotifyAddress(nullptr, nullptr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetCntNotifyId(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.WriteValue(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CCULaunch(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.UbDevQueryInfo(QUERY_TYPE_BUFF, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetDevResAddress(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.ReleaseDevResAddress(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.UbDbSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.UbDirectSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.FusionLaunch(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.StreamTaskAbort(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.StreamRecover(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.StreamTaskClean(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.DeviceResourceClean(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetBinaryDeviceBaseAddr(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.FftsPlusTaskLaunch(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.LaunchDqsTask(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.MemGetInfoByDeviceId(0, false, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetDeviceInfoFromPlatformInfo(0, "", "", nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetDeviceInfoByAttr(0, RT_DEV_ATTR_AICORE_CORE_NUM, nullptr);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    ret = api.EventWorkModeSet(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.EventWorkModeGet(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    rtMemManagedLocation location;
    ret = api.MemManagedAdvise(nullptr, 0, 0, location);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.MemManagedGetAttr(rtMemRangeAttributeReadMostly, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.MemManagedGetAttrs(nullptr, 0, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_impl_stub)
{
    ApiImpl impl;
    ApiImplEvent eventImpl;
    rtError_t ret = RT_ERROR_NONE;
    ret = impl.WriteValuePtr(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CntNotifyCreate(0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CntNotifyDestroy(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetCntNotifyAddress(nullptr, nullptr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetCntNotifyId(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetNotifyPhyInfo(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.NotifyGetAddrOffset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetNotifyAddress(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.NotifyReset(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.IpcSetNotifyName(nullptr, nullptr, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.IpcOpenNotify(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.WriteValue(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.CCULaunch(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.UbDevQueryInfo(QUERY_TYPE_BUFF, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetDevResAddress(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.ReleaseDevResAddress(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.UbDbSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.UbDirectSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.FusionLaunch(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.StreamTaskAbort(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.StreamRecover(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.StreamTaskClean(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.DeviceResourceClean(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetBinaryDeviceBaseAddr(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.FftsPlusTaskLaunch(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.RDMASend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.RdmaDbSend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.LaunchDqsTask(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.MemGetInfoByDeviceId(0, false, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.GetDeviceInfoFromPlatformInfo(0, "", "", nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.EventWorkModeSet(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.EventWorkModeGet(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.IpcGetEventHandle(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.IpcOpenEventHandle(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.GetEventID(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.EventQuery(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.EventQueryStatus(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.EventQueryWaitStatus(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.EventElapsedTime(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = eventImpl.EventGetTimeStamp(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    rtMemManagedLocation location;
    ret = impl.MemManagedAdvise(nullptr, 0, 0, location);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.MemManagedGetAttr(rtMemRangeAttributeReadMostly, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.MemManagedGetAttrs(nullptr, 0, nullptr, 0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.MemsetD32(nullptr, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = impl.MemsetD32Async(nullptr, 0, 0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ApiHostMemory* apiHostMemory = CreateImplHostMemoryAndGet();
    ASSERT_NE(apiHostMemory, nullptr);
    ret = apiHostMemory->HostGetDevicePointerAddrRange(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    DestroyImplHostMemory(apiHostMemory);
    EXPECT_EQ(apiHostMemory, nullptr);
}

TEST_F(TinyStubTest, api_impl_host_memory_supported)
{
    ApiHostMemory* apiHostMemory = CreateImplHostMemoryAndGet();
    EXPECT_NE(apiHostMemory, nullptr);

    DestroyImplHostMemory(apiHostMemory);
    EXPECT_EQ(apiHostMemory, nullptr);
}

TEST_F(TinyStubTest, api_profile_stub)
{
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileDecorator api(&impl, &profiler);
    rtError_t ret = RT_ERROR_NONE;
    ret = api.UbDbSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.UbDirectSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyCreate(0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyDestroy(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetCntNotifyAddress(nullptr, nullptr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetCntNotifyId(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.WriteValue(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CCULaunch(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.FusionLaunch(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.FftsPlusTaskLaunch(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.RDMASend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.RdmaDbSend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, xpu_public_apis_not_supported)
{
    uint32_t devCount = 123U;
    EXPECT_EQ(rtSetXpuDevice(RT_DEV_TYPE_DPU, 0), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtResetXpuDevice(RT_DEV_TYPE_DPU, 0), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtGetXpuDevCount(RT_DEV_TYPE_DPU, &devCount), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devCount, 123U);
    EXPECT_EQ(rtXpuSetTaskFailCallback(RT_DEV_TYPE_DPU, "regName", nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtXpuSetTaskFailCallback(RT_DEV_TYPE_DPU, nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_profile_log_stub)
{
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileLogDecorator api(&impl, &profiler);
    rtError_t ret = RT_ERROR_NONE;
    ret = api.UbDbSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.UbDirectSend(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyCreate(0, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyDestroy(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyWaitWithTimeout(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CntNotifyReset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.GetCntNotifyAddress(nullptr, nullptr, NOTIFY_TYPE_MAX);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.WriteValue(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.CCULaunch(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.FusionLaunch(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.RDMASend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = api.RdmaDbSend(0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, context_stub)
{
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    Context ctx(dev, 0);
    ctx.Init();
    ctx.TryRecycleModelResource(1, 1, nullptr);
    delete dev;
    dev = nullptr;
    ctx.device_ = nullptr;
}

TEST_F(TinyStubTest, npu_driver_stub)
{
    rtError_t ret = RT_ERROR_NONE;
    NpuDriver driver;
    uint32_t result = 0U;
    uint64_t addr = 0ULL;
    bool flag = false;
    AsyncDmaWqeInputInfo input = {};
    ret = driver.CreateAsyncDmaWqe(0, input, nullptr, true, false);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.DestroyAsyncDmaWqe(0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetStarsInfo(0, 0, addr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetTsfwVersion(0, 0, result);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.UnmapSqRegVirtualAddrBySqid(0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.WriteNotifyRecord(0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.QueryUbInfo(0, QUERY_TYPE_BUFF, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetDevResAddress(0, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.ReleaseDevResAddress(0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetSqAddrInfo(0, 0, 0, addr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.SqArgsCopyWithUb(0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.SetSqTail(0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.StopSqSend(0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.ResumeSqSend(0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.StreamTaskFill(0, 0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = driver.ResetSqCq(0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.ResetLogicCq(0, 0, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetSqRegVirtualAddrBySqidForDavid(0, 0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.GetTsegInfoByVa(0, 0, 0, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = driver.PutTsegInfo(0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = NpuDriver::HostGetDevicePointerAddrCount(0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = NpuDriver::HostGetDevicePointerAddrRange(0, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, rdma_task_stub)
{
    PrintDfxInfoForRdmaPiValueModifyTask(nullptr, 0);
    ConstructSqeRdmaPiValueModifyTask(nullptr, nullptr, TaskSqeInfo{0ULL, 0ULL});
    PrintErrorInfoForRDMAPiValueModifyTask(nullptr, 0);
    RdmaPiValueModifyTaskUnInit(nullptr);
    auto ret = SubmitRdmaPiValueModifyTask(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    uint32_t num = GetSendSqeNumForRdmaDbSendTask(nullptr);
    EXPECT_EQ(num, 1);
    ToCommandBodyForRdmaSendTask(nullptr, nullptr);
    ToCommandBodyForRdmaDbSendTask(nullptr, nullptr);
    ConstructSqeForRdmaDbSendTask(nullptr, nullptr, TaskSqeInfo{0ULL, 0ULL});
}

TEST_F(TinyStubTest, ffts_task_stub)
{
    uint32_t num = GetSendSqeNumForFftsPlusTask(nullptr);
    EXPECT_EQ(num, 1);
    PushBackErrInfoForFftsPlusTask(nullptr, nullptr, 0);
    FftsPlusTaskUnInit(nullptr);
    PrintErrorInfoForFftsPlusTask(nullptr, 0);
    rtCqReport_t logicCq;
    SetStarsResultForFftsPlusTask(nullptr, logicCq);
    ConstructSqeForFftsPlusTask(nullptr, nullptr, TaskSqeInfo{0ULL, 0ULL});
    ConstructSqeForRdmaDbSendTask(nullptr, nullptr, TaskSqeInfo{0ULL, 0ULL});
    DoCompleteSuccForFftsPlusTask(nullptr, 0);
    SqeTaskUpdateForFftsPlus(nullptr, nullptr);
}

TEST_F(TinyStubTest, task_stub)
{
    rtError_t ret = ConstructSqeByTaskInput(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = TaskReclaimByStream(nullptr, true, true);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = SetTimeoutConfigTaskSubmitDavid(nullptr, RT_TIMEOUT_TYPE_OP_WAIT, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = AicpuMdlDestroy(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = ModelSubmitExecuteTask(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = ModelLoadCompleteByStream(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = MdlBindTaskSubmit(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = ProcRingBufferTaskDavid(nullptr, nullptr, false, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    RtTimeoutConfig timeoutConfig;
    ret = UpdateTimeoutConfigTaskSubmitDavid(nullptr, timeoutConfig);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, D32HostBufferStubIsUnsupported)
{
    RawDevice device(0U);
    std::shared_ptr<void> hostBuffer;
    EXPECT_EQ(CreateMemsetD32HostBuffer(device, 4U, 0x12345678U, hostBuffer), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(hostBuffer, nullptr);
}

TEST_F(TinyStubTest, easy_model_stub)
{
    rtError_t ret = RT_ERROR_NONE;
    rtModel_t model;
    uint32_t num = 0;
    ret = rtModelGetNodes(model, &num);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ret = rtModelDebugDotPrint(model);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtStream_t stream;
    ret = rtStreamAddToModel(stream, model);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtStreamCaptureMode mode;
    ret = rtStreamBeginCapture(stream, mode);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ret = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtStreamCaptureStatus status;
    ret = rtStreamGetCaptureInfo(stream, &status, &model);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtTaskBuffType_t type;
    uint32_t bufferLen;
    ret = rtGetTaskBufferLen(type, &bufferLen);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtTaskInput_t taskInput;
    uint32_t taskLen;
    ret = rtTaskBuild(&taskInput, &taskLen);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    void* elfData = nullptr;
    uint32_t elfLen;
    uint32_t offset;
    ret = rtGetElfOffset(elfData, elfLen, &offset);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    char_t* binFileName = nullptr;
    char_t* buffer = nullptr;
    uint32_t length = 0;
    ret = rtGetKernelBin(binFileName, &buffer, &length);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ret = rtFreeKernelBin(buffer);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    void* srcAddrPtr = nullptr;
    size_t srcLen = 0;
    rtCmoOpCode_t cmoType;
    ret = rtCmoAsync(srcAddrPtr, srcLen, cmoType, stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtCmoTaskInfo_t* taskInfo = nullptr;
    uint32_t flag;
    ret = rtCmoTaskLaunch(taskInfo, stream, flag);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    void* dst = nullptr;
    uint64_t destMax;
    void* src = nullptr;
    uint64_t cnt;
    rtRecudeKind_t kind;
    rtDataType_t dataType;
    ret = rtReduceAsync(dst, destMax, src, cnt, kind, dataType, stream);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    uint32_t qosCfg;
    ret = rtReduceAsyncWithCfg(dst, destMax, src, cnt, kind, dataType, stream, qosCfg);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtTaskCfgInfo_t* cfgInfo = nullptr;
    ret = rtReduceAsyncWithCfgV2(dst, destMax, src, cnt, kind, dataType, stream, cfgInfo);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtModelCreate(&model, 0);

    rtCallback_t stub_func = (rtCallback_t)0x12345;
    ret = rtModelDestroyRegisterCallback(model, stub_func, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ret = rtModelDestroyUnregisterCallback(model, stub_func);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, npu_snapshot_stub)
{
    SnapshotService service;
    EXPECT_EQ(service.StartSnapshotService(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(service.GetSnapshotThreadId(), 0);
    service.StopSnapshotService();
    EXPECT_FALSE(service.started_);
    EXPECT_EQ(service.listenFd_, EN_ERROR);
    EXPECT_EQ(service.stopFd_, EN_ERROR);
    EXPECT_EQ(service.directoryFd_, EN_ERROR);
    uint32_t value = 123U;
    const rtSnapshotOp operations[] = {rtSnapshotOp::LOCK,      rtSnapshotOp::BACKUP,
                                       rtSnapshotOp::RESTORE,   rtSnapshotOp::UNLOCK,
                                       rtSnapshotOp::GET_STATE, rtSnapshotOp::GET_RESTORE_THREAD_ID};
    for (const auto op : operations) {
        EXPECT_EQ(SnapshotSocketCall(mmGetPid(), op, nullptr, value), RT_ERROR_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(value, 123U);
    }

    auto ret = rtSnapShotProcessLock();
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtSnapShotProcessUnlock();
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtSnapShotBackupArgs backupArgs = {};
    ret = rtSnapShotProcessBackup();
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtSnapShotProcessBackupWithArgs(&backupArgs);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtSnapShotRestoreArgs restoreArgs = {};
    ret = rtSnapShotProcessRestore();
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtSnapShotProcessRestoreWithArgs(&restoreArgs);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtProcessState state;
    ret = rtSnapShotProcessGetState(&state);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtSnapShotCallbackRegister(RT_SNAPSHOT_LOCK_PRE, nullptr, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    ret = rtSnapShotCallbackUnregister(RT_SNAPSHOT_LOCK_PRE, nullptr);
    EXPECT_EQ(ret, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, printf_stub)
{
    rtError_t ret = RT_ERROR_NONE;
    ret = ParsePrintf(nullptr, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = InitPrintf(nullptr, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, simt_printf_stub)
{
    rtError_t ret = RT_ERROR_NONE;
    ret = ParseSimtPrintf(nullptr, 0, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    ret = InitSimtPrintf(nullptr, 0, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, engine_stub)
{
    RawDevice* device = new RawDevice(0);
    StarsEngine* engine = nullptr;
    engine = static_cast<cce::runtime::StarsEngine*>(EngineFactory::CreateEngine(CHIP_ASCEND_031, device));
    EXPECT_NE(engine, nullptr);
    delete engine;
    delete device;
}

TEST_F(TinyStubTest, binary_stub)
{
    BinaryLoader binaryLoader(nullptr, nullptr);
    rtError_t ret = binaryLoader.Load(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    BinaryLoader binaryLoader1(nullptr, 0, nullptr);
    ret = binaryLoader1.Load(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ipc_event_stub)
{
    IpcEvent ipcEvent(nullptr, 0U, nullptr);
    rtError_t ret = ipcEvent.Setup();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ipcEvent.IpcEventRecord(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ipcEvent.IpcEventWait(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ipcEvent.IpcEventQuery(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ipcEvent.IpcEventSync(MAX_INT32_NUM);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = ipcEvent.TryFreeEventIdAndCheckCanBeDelete(MAX_INT32_NUM, true);
    EXPECT_EQ(ret, true);
    ret = ipcEvent.ReleaseDrvResource();
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TinyStubTest, event_pool_stub)
{
    EventPool eventPool(nullptr, 0U);
    rtError_t ret = eventPool.Init();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventPool.AllocEventIdFromDrv(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventPool.FreeEventId(0U);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventPool.FreeAllEvent();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventPool.AllocEventIdFromPool(nullptr);
    EXPECT_EQ(ret, false);
    ret = eventPool.EventIdReAlloc();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventPool.AllocEventId(nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TinyStubTest, event_expanding_stub)
{
    EventExpandingPool eventExpandingPool(nullptr);
    rtError_t ret = eventExpandingPool.AllocAndInsertEvent(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = eventExpandingPool.ResetBufferForEvent();
    EXPECT_EQ(ret, RT_ERROR_NONE);
    eventExpandingPool.FreeEventId(MAX_INT32_NUM);
}

TEST_F(TinyStubTest, xpu_launch_kernel_stub)
{
    rtError_t ret = XpuLaunchKernel(nullptr, 0, nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_adapt_stub)
{
    EXPECT_EQ(CreateCaptureSyncEvent(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(CreateExecutionSyncEvent(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(CaptureStreamRecordWait(nullptr, nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    const char_t* const unsupportedFlag = GetUnsupportedCaptureStreamFlag(RT_STREAM_AICPU);
    EXPECT_EQ(unsupportedFlag, nullptr);

    Event* event = nullptr;
    CaptureCntNotify cntInfo;
    rtError_t err = GetCaptureEventFromTask(nullptr, 0, 0, event, cntInfo);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    err = ResetCaptureEventsProc(nullptr, nullptr);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    err = SendNopTask(nullptr, nullptr);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    const bool ret = TaskTypeIsSupportTaskGroup(nullptr);
    EXPECT_EQ(ret, false);

    TaskInfo* task = GetStreamTaskInfo(nullptr, 0, 0);
    EXPECT_EQ(task, nullptr);

    EXPECT_EQ(NeedCascadeExpandStream(nullptr, 1U), false);

    rtError_t capErr = AllocCaptureTaskByTaskRes(nullptr, 0, &task);
    EXPECT_EQ(capErr, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_utils_stub)
{
    bool ret = IsEventCapturing(nullptr, nullptr);
    EXPECT_EQ(ret, false);

    TerminateCapture(nullptr, nullptr);

    ret = IsCrossCaptureModel(nullptr, nullptr);
    EXPECT_EQ(ret, false);

    ret = IsCapturedTask(nullptr, nullptr);
    EXPECT_EQ(ret, false);

    Stream* captureStm = nullptr;
    rtError_t err = GetCaptureStream(nullptr, nullptr, nullptr, &captureStm);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    err = CheckCaptureStreamThreadIsMatch(nullptr);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    err = CheckCaptureModelSupportSoftwareSq(nullptr);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    err = CheckCaptureModelForUpdate(nullptr);
    EXPECT_EQ(err, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = IsSoftwareSqCaptureModel(nullptr);
    EXPECT_EQ(ret, false);

    ret = CheckCaptureModeSupport(nullptr, nullptr);
    EXPECT_EQ(ret, true);

    ret = NeedReBuildSqe(nullptr);
    EXPECT_EQ(ret, false);

    ret = IsUseHardwareEvent(nullptr);
    EXPECT_EQ(ret, false);
}

TEST_F(TinyStubTest, snapshot_process_helper_stub)
{
    ContextDataManage ctxMan;
    rtError_t ret = SnapShotPreProcessBackup(ctxMan);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = SnapShotDeviceRestore(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = SnapShotResourceRestore(ctxMan);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = SnapShotAclGraphRestore(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtSnapShotBackupArgs backupArgs = {};
    ret = SnapShotProcessBackup(&backupArgs);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtSnapShotRestoreArgs restoreArgs = {};
    ret = SnapShotProcessRestore(&restoreArgs);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = ModelBackup(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = ModelRestore(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = SinkTaskMemoryBackup(0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_execute_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.Execute(nullptr, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.ExecuteAsync(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.TearDown(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.AddStreamToCaptureModel(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_notify_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.SetEventBeforeExecute(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.SetEventAfterExecute(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(RecordStreamSyncEvent(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(WaitStreamSyncEvent(nullptr, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_FALSE(captureModel.IsAddStream(nullptr));
    captureModel.EnterCaptureNotify(0, 0);
    captureModel.ExitCaptureNotify();
    EXPECT_EQ(captureModel.ResetCaptureEvents(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_info_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    captureModel.DebugDotPrintTaskGroups(0);
    captureModel.ReportedStreamInfoForProfiling();
    captureModel.EraseStreamInfoForProfiling();
    EXPECT_EQ(captureModel.SetShapeInfo(nullptr, 0, nullptr, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.ClearShapeInfo(0, 0);
    size_t infoSize = 0;
    EXPECT_EQ(captureModel.GetShapeInfo(0, 0, infoSize), nullptr);
    EXPECT_EQ(captureModel.CacheLastTaskOpInfo(nullptr, 0, nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.ReportShapeInfoForProfiling();
    captureModel.SetModelCacheOpInfoSwitch(0);
}

TEST_F(TinyStubTest, capture_model_task_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.GetTaskGroup(0, 0), nullptr);
    captureModel.ReleaseTaskArgHandle(0, 0);
    ASSERT_NE(GetCaptureFunc().releaseArgHandle, nullptr);
    GetCaptureFunc().releaseArgHandle(&captureModel, 0, 0);
    EXPECT_EQ(captureModel.Update(), RT_ERROR_FEATURE_NOT_SUPPORT);
    uint32_t notifyCount = 0;
    EXPECT_EQ(captureModel.ReleaseNotifyId(notifyCount), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.UpdateNotifyId(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_sqcq_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.BuildSqCq(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.DeconstructSqCq();
    uint32_t releaseSqNum = 0;
    uint32_t releaseNtyNum = 0;
    EXPECT_EQ(captureModel.ReleaseSqCqAndNotifyId(releaseSqNum, releaseNtyNum), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.CaptureModelExecuteFinish(RT_ERROR_NONE);
    EXPECT_EQ(captureModel.MarkStreamActiveTask(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.MarkLogicSqSqeRefreshTask(nullptr);
    captureModel.ClearLogicSqSqeRefreshTasks();
    EXPECT_EQ(captureModel.RefreshLogicSqTaskSqes(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.RefreshLogicSqTaskSqesAll(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.RestoreForSoftwareSq(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.RestoreForSoftwareSqForOneModels(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.RestoreJettyForSnapshot();
    Stream* stream = nullptr;
    EXPECT_EQ(captureModel.LoadComplete(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.LoadCompleteByStreamPrep(stream), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.LoadCompleteByStreamPostp(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.LoadCompleteByStream(), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_sqcq_bind_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.BindSqCqAndSendSqe(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.BindSqCq(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.BindStreamToModel(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_TRUE(captureModel.GetHeadLogicSqs().empty());
    EXPECT_EQ(captureModel.UnBindSqCq(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.AllocSqCqProc(0), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, capture_model_execute_common_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.UpdateStreamActiveTaskFuncCallMem(), RT_ERROR_FEATURE_NOT_SUPPORT);
    captureModel.ClearStreamActiveTask();
    EXPECT_EQ(captureModel.ExecuteCommon(nullptr, 0, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.GetOriginalCaptureStream(), nullptr);
    captureModel.ReportCacheTrackData();
}

TEST_F(TinyStubTest, logic_sq_stub)
{
    CaptureModel captureModel(RT_MODEL_NORMAL);
    EXPECT_EQ(captureModel.BuildLogicSqs(), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(captureModel.AllocAllLogicSqDeviceAddr(1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    LogicSq logicSq(nullptr);
    EXPECT_EQ(logicSq.GetExecutedTimesSvm(), nullptr);
    uint32_t streamId = 0U;
    uint32_t pos = 0U;
    EXPECT_FALSE(logicSq.GetStreamIdAndPosByHwPos(0U, streamId, pos));
    logicSq.SetHwPosMapping(0U, 0U, 0U);
    EXPECT_EQ(logicSq.SetUp(0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(logicSq.AllocDeviceSqeAddr(0U), RT_ERROR_FEATURE_NOT_SUPPORT);

    LogicSqManage manager(nullptr);
    LogicSq* managedSq = nullptr;
    EXPECT_EQ(manager.CreateLogicSq(managedSq), RT_ERROR_FEATURE_NOT_SUPPORT);
    manager.FreeLogicSq(0U);
    EXPECT_EQ(manager.BindRtsqToLogicSq(0U, 0U), RT_ERROR_NONE);
    manager.UnbindRtsqFromLogicSq(0U);
    EXPECT_FALSE(manager.IsRtsqBoundToLogicSq(0U));
    EXPECT_EQ(manager.GetStreamIdAndPosBySqIdAndHwPos(0U, 0U, streamId, pos), RT_ERROR_NOT_FOUND);
    EXPECT_EQ(manager.GetLogicSqById(0U, managedSq), RT_ERROR_STREAM_INVALID);
    uint32_t sqDepth = UINT32_MAX;
    uint32_t rtsqId = UINT32_MAX;
    EXPECT_EQ(manager.GetSqDepthByLogicSqId(0U, sqDepth), RT_ERROR_STREAM_INVALID);
    EXPECT_EQ(manager.GetRtsqIdByLogicSqId(0U, rtsqId), RT_ERROR_STREAM_INVALID);
    EXPECT_FALSE(manager.IsExistCqe(0U));

    uint32_t activeStreamSqId = 0U;
    EXPECT_EQ(GetActiveStreamSqId(nullptr, activeStreamSqId), RT_ERROR_FEATURE_NOT_SUPPORT);
    Notify* notify = nullptr;
    Context ctx(nullptr, false);
    EXPECT_EQ(ctx.GetCaptureModelEndGraphNotify(nullptr, nullptr, notify), RT_ERROR_MODEL_NULL);
}

TEST_F(TinyStubTest, capture_wait_refresh_stub)
{
    EXPECT_FALSE(NeedRefreshLogicSqWaitSqe(nullptr));
    EXPECT_EQ(PostProcCaptureConditionTask(nullptr, nullptr, 0U, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, stream_capture_callback_stub)
{
    Stream stream(static_cast<Device*>(nullptr), 0, 0);
    stream.taskResMang_ = reinterpret_cast<TaskResManage*>(0x1);

    TaskInfo* task = nullptr;
    rtError_t allocError = RT_ERROR_NONE;
    task = stream.AllocCaptureTask(TS_TASK_TYPE_KERNEL_AICORE, 0, nullptr, allocError);
    EXPECT_EQ(allocError, RT_ERROR_STREAM_CAPTURE_EXIT);

    stream.ResetCaptureInfo();
    EXPECT_EQ(stream.GetCaptureStatus(), RT_STREAM_CAPTURE_STATUS_NONE);
}

TEST_F(TinyStubTest, event_capture_stub)
{
    Event event(0, 0, nullptr);
    rtError_t ret = event.RecordSoftwareEvent(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = event.CaptureWaitProcess(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = event.ResetSoftwareEvent(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, device_snapshot_stub)
{
    DeviceSnapshot snapshot(nullptr);
    snapshot.RecordOpAddrAndSize(nullptr);
    snapshot.GetOpTotalMemoryInfo(nullptr);
    snapshot.RecordFuncCallAddrAndSize(nullptr);
    snapshot.RecordArgsAddrAndSize(nullptr);

    rtError_t ret = snapshot.OpMemoryBackup();
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = snapshot.OpMemoryRestore();
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = snapshot.ArgsPoolRestore();
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = snapshot.UbArgsPoolRestore();
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = snapshot.ArgsPoolConvertAddr(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    snapshot.OpMemoryInfoInit();

    const auto& handlerMap = snapshot.GetHandlerMap();
    EXPECT_EQ(handlerMap.size(), 0);

    TaskHandlers::HandleStreamSwitch(nullptr, nullptr);
    TaskHandlers::HandleStreamLabelSwitchByIndex(nullptr, nullptr);
    TaskHandlers::HandleMemWaitValue(nullptr, nullptr);
    TaskHandlers::HandleRdmaPiValueModify(nullptr, nullptr);
    TaskHandlers::HandleStreamActive(nullptr, nullptr);
    TaskHandlers::HandleModelTaskUpdate(nullptr, nullptr);
}

TEST_F(TinyStubTest, snapshot_callback_manager_stub)
{
    SnapshotCallbackManager manager;
    EXPECT_NE(&manager, nullptr);

    rtError_t ret = manager.RegisterCallback(RT_SNAPSHOT_LOCK_PRE, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = manager.UnregisterCallback(RT_SNAPSHOT_LOCK_PRE, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = manager.InvokeCallbacks(RT_SNAPSHOT_LOCK_PRE);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, model_aclgraph_stub)
{
    Model model(RT_MODEL_NORMAL);
    uint32_t nodes = model.ModelGetNodes();
    EXPECT_EQ(nodes, 0);

    rtError_t ret = model.ModelDebugDotPrint();
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = model.ModelDebugJsonPrint(nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_decorator_capture_stub)
{
    ApiImpl impl;
    ApiDecorator api(&impl);
    rtError_t ret = api.StreamBeginCapture(nullptr, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    Model* model = nullptr;
    ret = api.StreamEndCapture(nullptr, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureStatus status;
    ret = api.StreamGetCaptureInfo(nullptr, &status, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    TaskGroup* taskGrp = nullptr;
    ret = api.StreamBeginTaskUpdate(nullptr, taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamEndTaskUpdate(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    uint32_t num = 0;
    ret = api.ModelGetNodes(nullptr, &num);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.ModelDebugDotPrint(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.ModelDebugJsonPrint(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamAddToModel(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureMode mode;
    ret = api.ThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamBeginTaskGrp(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamEndTaskGrp(nullptr, &taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_impl_capture_stub)
{
    ApiImpl impl;
    rtError_t ret = impl.GetCaptureEvent(nullptr, nullptr, nullptr, false);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.CaptureEventRecord(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.CaptureEventWait(nullptr, nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.CaptureEventReset(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.StreamBeginCapture(nullptr, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    Model* model = nullptr;
    ret = impl.StreamEndCapture(nullptr, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureStatus status;
    ret = impl.StreamGetCaptureInfo(nullptr, &status, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureMode mode;
    ret = impl.ThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    TaskGroup* taskGrp = nullptr;
    ret = impl.StreamBeginTaskGrp(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.StreamEndTaskGrp(nullptr, &taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.StreamBeginTaskUpdate(nullptr, taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.StreamEndTaskUpdate(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    uint32_t num = 0;
    ret = impl.ModelGetNodes(nullptr, &num);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.ModelDebugDotPrint(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.ModelDebugJsonPrint(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = impl.StreamAddToModel(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, api_error_capture_stub)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    rtError_t ret = api.StreamBeginCapture(nullptr, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    Model* model = nullptr;
    ret = api.StreamEndCapture(nullptr, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureStatus status;
    ret = api.StreamGetCaptureInfo(nullptr, &status, &model);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    TaskGroup* taskGrp = nullptr;
    ret = api.StreamBeginTaskUpdate(nullptr, taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamEndTaskUpdate(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    uint32_t num = 0;
    ret = api.ModelGetNodes(nullptr, &num);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.ModelDebugDotPrint(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.ModelDebugJsonPrint(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamAddToModel(nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    rtStreamCaptureMode mode;
    ret = api.ThreadExchangeCaptureMode(&mode);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamBeginTaskGrp(nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);

    ret = api.StreamEndTaskGrp(nullptr, &taskGrp);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, context_capture_basic_stub)
{
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    Context ctx(dev, 0);
    ctx.Init();
    EXPECT_EQ(ctx.EnsureExtension(), nullptr);
    delete dev;
    dev = nullptr;
    ctx.device_ = nullptr;
}

TEST_F(TinyStubTest, context_capture_model_stub)
{
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    Context ctx(dev, 0);
    ctx.Init();
    uint32_t num = 0;
    EXPECT_EQ(ctx.ModelGetNodes(nullptr, &num), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.ModelDebugDotPrint(nullptr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(ctx.ModelDebugJsonPrint(nullptr, nullptr, 0), RT_ERROR_FEATURE_NOT_SUPPORT);
    delete dev;
    dev = nullptr;
    ctx.device_ = nullptr;
}

TEST_F(TinyStubTest, context_capture_notify_setup_failure_releases_resource)
{
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    Context ctx(dev, 0);
    ctx.Init();
    Notify* notify = nullptr;
    MOCKER_CPP(&Notify::Setup).stubs().will(returnValue(RT_ERROR_DRV_NO_RESOURCES));
    EXPECT_EQ(ctx.CreateNotify(&notify, 0), RT_ERROR_DRV_NO_RESOURCES);
    EXPECT_EQ(notify, nullptr);
    delete dev;
    dev = nullptr;
    ctx.device_ = nullptr;
}

TEST_F(TinyStubTest, context_capture_info_stub)
{
    RawDevice* dev = new RawDevice(0);
    dev->Init();
    Context ctx(dev, 0);
    ctx.Init();
    delete dev;
    dev = nullptr;
    ctx.device_ = nullptr;
}

TEST_F(TinyStubTest, jetty_stub)
{
    JettyManager mgr(0U);
    mgr.Clear();
    EXPECT_EQ(mgr.ResetJettyForSnapshotRestore(), RT_ERROR_NONE);
    EXPECT_EQ(mgr.CheckJettyResourcesForCaptureModel(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(mgr.GetStreamJettyContext(0, JettyType::JETTY_TYPE_H2D), nullptr);

    StreamJettyContext jettyContext;
    EXPECT_FALSE(jettyContext.HasBoundJetty());
    jettyContext.jettyHandleList.emplace_back(64U, 1ULL);
    EXPECT_FALSE(jettyContext.HasBoundJetty());
    ASSERT_EQ(jettyContext.jettyHandleList.size(), 1U);
    EXPECT_EQ(jettyContext.jettyHandleList[0].second, 1ULL);

    JettyPool* pool = new JettyPool(0);
    delete pool;

    EXPECT_EQ(StreamJettyHandler::PrepareJettyOnModelEnd(nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    EXPECT_EQ(StreamJettyHandler::GetJettyTypeFromTask(nullptr), JettyType::JETTY_TYPE_MAX);
    EXPECT_EQ(StreamJettyHandler::HandleUbDmaTask(nullptr, JettyType::JETTY_TYPE_H2D, nullptr, nullptr), RT_ERROR_NONE);
    EXPECT_EQ(StreamJettyHandler::BindJetty(nullptr, JettyType::JETTY_TYPE_H2D, nullptr), RT_ERROR_NONE);
    uint32_t releasedCount = 7U;
    EXPECT_EQ(StreamJettyHandler::RecycleJetty(nullptr, JettyType::JETTY_TYPE_H2D, releasedCount), RT_ERROR_NONE);
    EXPECT_EQ(releasedCount, 7U);
    EXPECT_EQ(StreamJettyHandler::RefreshModelJettyInfoList(nullptr), RT_ERROR_NONE);
    EXPECT_EQ(StreamJettyHandler::PrepareDwqeJetty(nullptr), RT_ERROR_NONE);
    StreamJettyHandler::RollbackDwqeJetty(nullptr);
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(nullptr, JettyType::JETTY_TYPE_H2D), RT_ERROR_NONE);
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(nullptr, JettyType::JETTY_TYPE_D2D_IN_BOARD, false), RT_ERROR_NONE);
    EXPECT_EQ(StreamJettyHandler::ReleaseJetty(nullptr, JettyType::JETTY_TYPE_D2D_CROSS_BOARD, false), RT_ERROR_NONE);
}

TEST_F(TinyStubTest, task_david_stub)
{
    EXPECT_EQ(GetHeadUpdateFlag(0), 1U);
    EXPECT_EQ(GetHeadUpdateFlag(1), 1U);
    EXPECT_EQ(GetHeadUpdateFlag(63), 1U);
    EXPECT_EQ(GetHeadUpdateFlag(64), 1U);
    EXPECT_EQ(GetHeadUpdateFlag(UINT64_MAX), 1U);

    ConstructDavidAsyncUbDbSqe(nullptr, nullptr);

    TaskInfo taskInfo = {};
    rtDavidSqe_t sqe = {};
    ConstructDavidAsyncUbDbSqe(&taskInfo, &sqe);
    const TaskSqeInfo sqeInfo = {};
    ConstructDavidPlaceHolderSqe(nullptr, nullptr, sqeInfo);
    sqe.commonSqe.sqeHeader.type = RT_DAVID_SQE_TYPE_UBDMA;
    ConstructDavidPlaceHolderSqe(&taskInfo, &sqe, sqeInfo);
    EXPECT_EQ(sqe.commonSqe.sqeHeader.type, RT_DAVID_SQE_TYPE_UBDMA);
}

TEST_F(TinyStubTest, rtMallocCached_Unsupported_PreservesOutput)
{
    uint32_t sentinel = 0U;
    void* devPtr = &sentinel;
    const rtError_t error = rtMallocCached(&devPtr, 1024, RT_MEMORY_POLICY_DEFAULT_PAGE_ONLY, DEFAULT_MODULEID);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(devPtr, static_cast<void*>(&sentinel));
}

TEST_F(TinyStubTest, AclCacheKeepsRealBackend)
{
    ApiImpl impl;
    AclApiErrorDecorator aclApi(&impl);
    EXPECT_EQ(aclApi.FlushCache(0U, 256U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(aclApi.FlushCache(0x1000U, 256U), RT_ERROR_CONTEXT_NULL);
    EXPECT_EQ(aclApi.InvalidCache(0U, 256U), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(aclApi.InvalidCache(0x1000U, 256U), RT_ERROR_CONTEXT_NULL);
}

TEST_F(TinyStubTest, FlushCache_BaseZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.FlushCache(0U, 256U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(TinyStubTest, FlushCache_NoContext_ContextNull)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.FlushCache(0x1000U, 256U);
    EXPECT_EQ(error, RT_ERROR_CONTEXT_NULL);
}

TEST_F(TinyStubTest, InvalidCache_BaseZero_InvalidValue)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0U, 256U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(TinyStubTest, InvalidCache_NoContext_ContextNull)
{
    ApiImpl apiImpl;
    rtError_t error = apiImpl.InvalidCache(0x1000U, 256U);
    EXPECT_EQ(error, RT_ERROR_CONTEXT_NULL);
}

TEST_F(TinyStubTest, funcsymbol_table_tiny_stub)
{
    FuncSymbolTable table;
    rtError_t ret = table.Register(nullptr, nullptr, nullptr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    Kernel* kernel = table.Lookup(nullptr);
    EXPECT_EQ(kernel, nullptr);
}

TEST_F(TinyStubTest, symbol_table_tiny_stub)
{
    SymbolTable table;
    rtError_t ret = table.Register(nullptr, nullptr, nullptr, 0, 0);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    SymbolEntry entry = {};
    ret = table.Lookup(nullptr, entry);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    void* devPtr = nullptr;
    ret = table.GetDeviceAddress(nullptr, 0, &devPtr);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    size_t size = 0;
    ret = table.GetSize(nullptr, &size);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, program_plat_stub)
{
    PlainProgram program;
    rtError_t ret = program.XpuSetKernelLiteralNameDevAddr(nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TinyStubTest, memory_task_v100_external_event_tiny_stub)
{
    TaskInfo taskInfo = {};
    RtStarsMemWaitValueInstrFcPara fcPara = {};
    uint64_t funcCallSize = 0;
    rtError_t ret = ConstructLastSqeForExternalWaitTask(&taskInfo, fcPara, funcCallSize);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, stream_ub_db_stub)
{
    rtError_t ret = StreamUbDbSend(nullptr, nullptr, 0);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(TinyStubTest, device_sq_cq_pool_tiny_stub)
{
    DeviceSqCqPool pool(nullptr);
    constexpr uint8_t aclGraphSqType = 0U;
    rtDeviceSqCqInfo_t sqCqInfo = {};
    std::list<rtDeviceSqCqInfo_t> sqCqList;

    EXPECT_EQ(pool.Init(), RT_ERROR_NONE);
    pool.PreAllocSqCq();
    EXPECT_EQ(pool.AllocSqCqFromDrv(&sqCqInfo, 0U, aclGraphSqType), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.SetSqRegVirtualAddrToDevice(0U, 0ULL), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.AllocSqRegVirtualAddr(0U, sqCqInfo.sqRegVirtualAddr), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.FreeSqCqToDrv(0U, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.BatchAllocSqCq(1U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.AllocSqCqForAutoSplit(&sqCqInfo, 0U), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.AllocSqCq(1U, &sqCqInfo), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.FreeSqCq(&sqCqInfo, 1U, FreePolicy::DEFAULT), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(pool.GetSqCqPoolFreeResNum(), 0U);
    EXPECT_EQ(pool.GetSqCqPoolTotalResNum(), 0U);
    EXPECT_EQ(pool.TryFreeSqCqToDrv(), RT_ERROR_NONE);
    pool.FreeOccupyList();
    pool.FreeReallocatedSqCqToDrv(sqCqList.begin(), sqCqList.end());
    EXPECT_EQ(pool.ReAllocSqCqForFreeList(), RT_ERROR_NONE);
}

TEST_F(TinyStubTest, ParsePrintfV2_ExpectFeatureNotSupport)
{
    rtError_t error = ParsePrintfV2(nullptr, 0U, nullptr, 0U);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ParseSimtPrintfV2_ExpectFeatureNotSupport)
{
    rtError_t error = ParseSimtPrintfV2(nullptr, 0U, nullptr, 0U);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ParseAicpuPrintfV2_ExpectFeatureNotSupport)
{
    rtError_t error = ParseAicpuPrintfV2(nullptr, 0U, nullptr, 0U);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, rtRegisterParseDfxInfoFunc_ExpectFeatureNotSupport)
{
    rtError_t error = rtRegisterParseDfxInfoFunc(nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ParseDfxInfoFunc_SetCallback_ExpectFeatureNotSupport)
{
    rtError_t error = SetParseDfxInfoFunc(nullptr);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(TinyStubTest, ParseDfxInfoFunc_GetCallback_ExpectNullptr)
{
    rtParseDfxInfoFunc cb = GetParseDfxInfoFunc();
    EXPECT_EQ(cb, nullptr);
}

TEST(RtVmmStubTest, FrontendsReturnNotSupportedWithoutChangingOutputs)
{
    uint32_t storage = 0x1234U;
    void* address = &storage;
    const rtDrvMemHandle inputHandle = &storage;
    rtDrvMemHandle handle = inputHandle;
    rtDrvMemProp_t prop = {};
    rtMemLocation location = {};
    rtMemAccessDesc access = {};
    rtDrvMemFabricHandle fabric = {};
    uint64_t shareable = 77U;
    uint64_t flags = 88U;
    size_t resultSize = 99U;
    int32_t pid = 123;
    constexpr rtError_t unsupported = ACL_ERROR_RT_FEATURE_NOT_SUPPORT;

    EXPECT_EQ(rtReserveMemAddress(&address, sizeof(storage), 0U, nullptr, 0U), unsupported);
    EXPECT_EQ(rtMemMapNoAccess(address, sizeof(storage), 0U, inputHandle, 0U), unsupported);
    EXPECT_EQ(rtMemExportToShareableHandle(inputHandle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareable), unsupported);
    EXPECT_EQ(rtsMemExportToShareableHandle(inputHandle, RT_MEM_HANDLE_TYPE_NONE, 0U, &shareable), unsupported);
    EXPECT_EQ(rtMemImportFromShareableHandle(shareable, 0, &handle), unsupported);
    EXPECT_EQ(rtsMemImportFromShareableHandle(shareable, 0, &handle), unsupported);
    EXPECT_EQ(rtMemSetPidToShareableHandle(shareable, &pid, 1U), unsupported);
    EXPECT_EQ(rtsMemSetPidToShareableHandle(shareable, &pid, 1U), unsupported);
    EXPECT_EQ(rtMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &resultSize), unsupported);
    EXPECT_EQ(rtsMemGetAllocationGranularity(&prop, RT_MEM_ALLOC_GRANULARITY_MINIMUM, &resultSize), unsupported);
    EXPECT_EQ(rtMemExportToShareableHandleV2(inputHandle, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, &fabric), unsupported);
    EXPECT_EQ(rtMemImportFromShareableHandleV2(&fabric, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, 0U, 0, &handle), unsupported);
    EXPECT_EQ(rtMemSetPidToShareableHandleV2(&fabric, RT_MEM_SHARE_HANDLE_TYPE_FABRIC, &pid, 1U), unsupported);
    EXPECT_EQ(rtMemSetAccess(address, sizeof(storage), &access, 1U), unsupported);
    EXPECT_EQ(rtMemGetAccess(address, &location, &flags), unsupported);
    EXPECT_EQ(rtMemRetainAllocationHandle(address, &handle), unsupported);
    EXPECT_EQ(rtMemGetAllocationPropertiesFromHandle(inputHandle, &prop), unsupported);
    EXPECT_EQ(rtMemGetAddressRange(address, &address, &resultSize), unsupported);
    EXPECT_EQ(rtMemMapSelectedLink(address, sizeof(storage), address, RT_MEM_LINK_IDX_1), unsupported);
    EXPECT_EQ(rtMemMapSetLink(inputHandle, RT_MEM_ACCESS_LINK_HCCS), unsupported);
    EXPECT_EQ(rtReserveMemAddress(nullptr, 0U, 0U, nullptr, 0U), unsupported);
    EXPECT_EQ(rtMemGetAccess(nullptr, nullptr, nullptr), unsupported);
    EXPECT_EQ(rtMemGetAddressRange(nullptr, nullptr, nullptr), unsupported);
    EXPECT_EQ(address, &storage);
    EXPECT_EQ(handle, inputHandle);
    EXPECT_EQ(shareable, 77U);
    EXPECT_EQ(flags, 88U);
    EXPECT_EQ(resultSize, 99U);
    EXPECT_EQ(storage, 0x1234U);
}

TEST_F(TinyStubTest, RtMemoryFrontendsAndDecoratorsAreUnsupported)
{
    uint32_t data = 17U;
    size_t size = sizeof(data);
    size_t zero = 0U;
    size_t attrsIndex = 0U;
    size_t failIndex = 23U;
    rtMemcpyBatchAttr attrs{};
    void* buffer = &data;
    int32_t fd = 31;
    alignas(64) uint32_t desc[16]{};
    rtReduceInfo_t reduceInfo{};
    rtTaskCfgInfo_t cfg{};

    EXPECT_EQ(rtsMemsetAsync(nullptr, 0, 0, 0, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemsetD32(&data, size, 0, 1), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemsetD32Async(nullptr, 0, 0, 0, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatch(&buffer, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatch(&buffer, &buffer, &zero, 1, &attrs, &attrsIndex, 1, &failIndex),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(&buffer, &size, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsMemcpyBatchAsync(&buffer, &size, &buffer, &zero, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtsSetMemcpyDesc(desc, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, &data, &data, size, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtMemRegisterUbSegment(&data, size), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtsLaunchReduceAsyncTask(&reduceInfo, nullptr, nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsync(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncWithCfg(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, 0),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncWithCfgV2(
            &data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &cfg),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtReduceAsyncV2(&data, size, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &data),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        rtMemGetHandleForAddressRange(&data, size, RT_MEM_RANGE_HANDLE_TYPE_DMA_BUF_FD, 0, &fd),
        ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    ApiErrorDecorator api(nullptr);
    EXPECT_EQ(
        api.SetMemcpyDesc(desc, &data, &data, size, RT_MEMCPY_KIND_INNER_DEVICE_TO_DEVICE, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.MemcpyBatch(&buffer, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex), RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.MemcpyBatchAsync(&buffer, &size, &buffer, &size, 1, &attrs, &attrsIndex, 1, &failIndex, nullptr),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.ReduceAsync(&data, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &cfg),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(
        api.ReduceAsyncV2(&data, &data, size, RT_MEMCPY_SDMA_AUTOMATIC_ADD, RT_DATA_TYPE_INT32, nullptr, &data),
        RT_ERROR_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(data, 17U);
    EXPECT_EQ(failIndex, 23U);
    EXPECT_EQ(fd, 31);
    EXPECT_EQ(desc[0], 0U);
}
