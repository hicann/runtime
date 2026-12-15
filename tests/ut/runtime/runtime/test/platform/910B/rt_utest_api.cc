/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "../../rt_utest_api.hpp"
#include "rt_external_event.h"
#include <thread>
#include "model_c.hpp"
#include "platform_manager_v2.h"
#include "rt_unwrap.h"
#include "../../data/elf.h"
#include "../../task_test_helper.h"
#include <cstring>
#include <vector>
#include "memory_c.hpp"
#include "dev_info_manage.h"

namespace {
Notify* g_ipcOpenNotifyRet = nullptr;

errno_t MemcpySSuccessStub(void* dest, size_t destMax, const void* src, size_t count)
{
    if ((dest == nullptr) || (src == nullptr) || (count > destMax)) {
        return EINVAL;
    }
    std::memcpy(dest, src, count);
    return EOK;
}

rtError_t IpcOpenNotifyStub(
    cce::runtime::ApiImpl* api, Notify** const retNotify, const char_t* const name, uint32_t flag)
{
    (void)api;
    (void)name;
    (void)flag;
    *retNotify = g_ipcOpenNotifyRet;
    return RT_ERROR_NONE;
}

void EnableValueWaitFeatureForTest()
{
    Runtime* const rtInstance = Runtime::Instance();
    GlobalContainer::SetRtChipType(CHIP_910_B_93);
    rtInstance->SetChipType(CHIP_910_B_93);
    rtInstance->UpdateDevProperties(CHIP_910_B_93, "Ascend910B1");
}

void MockMemValueSubmitSuccess(Stream* const stream)
{
    Device* const device = stream->Device_();
    MOCKER_CPP_VIRTUAL(device, &Device::SubmitTask).stubs().will(returnValue(RT_ERROR_NONE));
}

drvError_t halMemHostGetDevPointer_success_stub(void* srcPtr, UINT32 devid, void** dstPtr)
{
    *dstPtr = reinterpret_cast<void*>(0x12345678);
    return DRV_ERROR_NONE;
}

drvError_t drvMemGetAttribute_stub(DVdeviceptr vptr, struct DVattribute* attr)
{
    if (vptr == 0x10000000) {
        attr->memType = DV_MEM_LOCK_HOST;
        return DRV_ERROR_NONE;
    }
    attr->memType = DV_MEM_LOCK_DEV;
    return DRV_ERROR_NONE;
}
} // namespace

class CloudV2ApiTest : public testing::Test {
public:
    static rtStream_t stream_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
    static Driver* driver_;

protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        (void)rtSetDevice(0);
        (void)rtSetTSDevice(1);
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
        delete rawDevice;

        std::cout << "Cloudv2 api test start:" << error1 << ", " << error2 << ", " << error3 << ", " << error4
                  << std::endl;
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtError_t error1 = rtStreamDestroy(stream_);
        rtError_t error2 = rtEventDestroy(event_);
        rtError_t error3 = rtDevBinaryUnRegister(binHandle_);
        std::cout << "api test start end : " << error1 << ", " << error2 << ", " << error3 << std::endl;
        GlobalMockObject::verify();
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        GlobalContainer::SetRtChipType(CHIP_END);
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
    }

    virtual void SetUp()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown() { GlobalMockObject::verify(); }
};
rtStream_t CloudV2ApiTest::stream_ = NULL;
rtEvent_t CloudV2ApiTest::event_ = NULL;
void* CloudV2ApiTest::binHandle_ = nullptr;
char CloudV2ApiTest::function_ = 'a';
uint32_t CloudV2ApiTest::binary_[32] = {};
Driver* CloudV2ApiTest::driver_ = NULL;

TEST_F(CloudV2ApiTest, memcpyex_host_to_device)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t free;
    size_t total;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpyEx(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, memcpy_async_qos_cloud_v2)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&hostPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 64, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_01, set qos null
    rtTaskCfgInfo_t* taskCfgInfoPtr = nullptr;

    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, taskCfgInfoPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_02, config qos, but not config flag
    rtTaskCfgInfo_t taskCfgInfo = {};
    taskCfgInfo.qos = 2;
    taskCfgInfo.partId = 2;

    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_03, not config qos, config flag = 1
    rtTaskCfgInfo_t taskCfgInfo1 = {};
    taskCfgInfo1.d2dCrossFlag = 1;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_04, not config qos, config flag = 0
    taskCfgInfo1.d2dCrossFlag = 0;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_05, config qos, config flag = 0
    taskCfgInfo1.qos = 3;
    taskCfgInfo1.partId = 3;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_06, config qos, config flag = 1
    taskCfgInfo1.d2dCrossFlag = 1;
    taskCfgInfo1.qos = 4;
    taskCfgInfo1.partId = 4;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_07, config invalid qos
    taskCfgInfo1.qos = 1000;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    taskCfgInfo1.qos = -2;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_08, config invalid flag
    taskCfgInfo1.qos = 5;
    taskCfgInfo1.partId = 5;
    taskCfgInfo1.d2dCrossFlag = 10;

    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_ADDR_DEVICE_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // RTS_MEMCPYASYNC_QOS_CONFIG_09, config copy type != D2D
    taskCfgInfo1.d2dCrossFlag = 1;
    error = rtMemcpyAsyncWithCfgV2(devPtr, 64, hostPtr, 64, RT_MEMCPY_HOST_TO_DEVICE, stream_, &taskCfgInfo1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, memory_advise)
{
    rtError_t error;
    uint64_t size = 128;
    void* ptr = NULL;
    Api* oldApi_ = Runtime::runtime_->api_;
    Profiler* profiler = new Profiler(oldApi_);
    profiler->Init();

    MOCKER(halMemAdvise).stubs().will(returnValue(DRV_ERROR_NONE));

    error = rtMemAllocManaged(&ptr, size, 0, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemAdvise(ptr, 100, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtMemAdvise(ptr, 100, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileDecorator_->MemAdvise(ptr, 100, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = profiler->apiProfileLogDecorator_->MemAdvise(ptr, 100, 100);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemFreeManaged(ptr);
    delete profiler;
}

TEST_F(CloudV2ApiTest, ipc_memory_success)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    g_isAddrFlatDevice = true;

    error = rtIpcSetMemoryAttr("mem1", RT_ATTR_TYPE_MEM_MAP, 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(CloudV2ApiTest, LAUNCH_ALL_KERNEL_TEST_2)
{
    // bin register
    size_t MAX_LENGTH = 75776;
    FILE* objFile = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == objFile) {
        printf("master open error\n");
        return;
    }

    char data[MAX_LENGTH];
    size_t len = 0;
    len = fread(data, sizeof(char), MAX_LENGTH, objFile);
    fclose(objFile);

    rtError_t error;
    void* handle;
    Program* prog;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    bin.version = 2;
    bin.data = data;
    bin.length = len;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtDevBinaryRegister(&bin, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // constructing dynamic shape kernel
    prog = rt_ut::UnwrapOrNull<Program>(handle);
    ASSERT_NE(prog, nullptr);
    Kernel* kernelPtr = new (std::nothrow) Kernel("", 355ULL, prog, RT_KERNEL_ATTR_TYPE_AICORE, 10);
    if (NULL == kernelPtr) {
        error = rtStreamSynchronize(NULL);
        EXPECT_EQ(error, RT_ERROR_NONE);

        error = rtDevBinaryUnRegister(handle);
        EXPECT_EQ(error, RT_ERROR_NONE);

        printf("kernelPtr is null\n");
        return;
    }

    const uint32_t nameOffset = prog->AppendKernelName("355");
    kernelPtr->SetNameOffset(nameOffset);

    prog->kernelCount_ = 1;
    if (prog->KernelTable_ == nullptr) {
        prog->KernelTable_ = new rtKernelArray_t[1];
    }
    bool addKernelFlag = true;
    error = prog->AllKernelAdd(kernelPtr, addKernelFlag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // api test
    void* addr = NULL;
    uint32_t cnt = 0U;
    error = rtKernelGetAddrAndPrefCnt(handle, 355, NULL, RT_DYNAMIC_SHAPE_KERNEL, &addr, &cnt);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, event_work_Normal)
{
    rtError_t error;
    error = rtEventWorkModeSet(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, cm0_task_normal)
{
    rtError_t error;
    rtCmoTaskCfg_t cmoTaskCfg = {};
    cmoTaskCfg.cmoType = RT_CMO_PREFETCH;
    error = rtsLaunchCmoTask(&cmoTaskCfg, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    cmoTaskCfg.cmoType = RT_CMO_WRITEBACK;
    error = rtsLaunchCmoTask(&cmoTaskCfg, nullptr, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, LAUNCH_ALL_KERNEL_TEST_2_V2)
{
    // bin register
    size_t MAX_LENGTH = 75776;
    FILE* objFile = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == objFile) {
        printf("master open error\n");
        return;
    }

    char data[MAX_LENGTH];
    size_t len = 0;
    len = fread(data, sizeof(char), MAX_LENGTH, objFile);
    fclose(objFile);

    rtError_t error;
    void* handle;
    Program* prog;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    bin.version = 2;
    bin.data = data;
    bin.length = len;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtDevBinaryRegister(&bin, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // constructing dynamic shape kernel
    prog = rt_ut::UnwrapOrNull<Program>(handle);
    ASSERT_NE(prog, nullptr);
    Kernel* kernelPtr = new (std::nothrow) Kernel("", 355ULL, prog, RT_KERNEL_ATTR_TYPE_AICORE, 10);
    if (NULL == kernelPtr) {
        error = rtStreamSynchronize(NULL);
        EXPECT_EQ(error, RT_ERROR_NONE);

        error = rtDevBinaryUnRegister(handle);
        EXPECT_EQ(error, RT_ERROR_NONE);

        printf("kernelPtr is null\n");
        return;
    }

    const uint32_t nameOffset = prog->AppendKernelName("355");
    kernelPtr->SetNameOffset(nameOffset);

    prog->kernelCount_ = 1;
    if (prog->KernelTable_ == nullptr) {
        prog->KernelTable_ = new rtKernelArray_t[1];
    }
    bool addKernelFlag = true;
    error = prog->AllKernelAdd(kernelPtr, addKernelFlag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // api test
    rtKernelDetailInfo_t kernelInfo;
    rtFunctionInfo_t* functionInfo = kernelInfo.functionInfo;
    functionInfo[0].pcAddr = NULL;
    functionInfo[1].pcAddr = NULL;
    functionInfo[0].prefetchCnt = 0U;
    functionInfo[1].prefetchCnt = 0U;
    error = rtKernelGetAddrAndPrefCntV2(handle, DEFAULT_TILING_KEY, NULL, RT_DYNAMIC_SHAPE_KERNEL, &kernelInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtKernelGetAddrAndPrefCntV2(handle, 355, NULL, RT_DYNAMIC_SHAPE_KERNEL, &kernelInfo);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
TEST_F(CloudV2ApiTest, LAUNCH_ALL_KERNEL_TEST_2_V2_error1)
{
    // bin register
    size_t MAX_LENGTH = 75776;
    FILE* objFile = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == objFile) {
        printf("master open error\n");
        return;
    }

    char data[MAX_LENGTH];
    size_t len = 0;
    len = fread(data, sizeof(char), MAX_LENGTH, objFile);
    fclose(objFile);

    rtError_t error;
    void* handle;
    Program* prog;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    bin.version = 2;
    bin.data = data;
    bin.length = len;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtDevBinaryRegister(&bin, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // constructing dynamic shape kernel
    prog = rt_ut::UnwrapOrNull<Program>(handle);
    ASSERT_NE(prog, nullptr);
    Kernel* kernelPtr = new (std::nothrow) Kernel("", 355ULL, prog, RT_KERNEL_ATTR_TYPE_AICORE, 10);
    if (NULL == kernelPtr) {
        error = rtStreamSynchronize(NULL);
        EXPECT_EQ(error, RT_ERROR_NONE);

        error = rtDevBinaryUnRegister(handle);
        EXPECT_EQ(error, RT_ERROR_NONE);

        printf("kernelPtr is null\n");
        return;
    }

    const uint32_t nameOffset = prog->AppendKernelName("355");
    kernelPtr->SetNameOffset(nameOffset);

    prog->kernelCount_ = 1;
    if (prog->KernelTable_ == nullptr) {
        prog->KernelTable_ = new rtKernelArray_t[1];
    }
    bool addKernelFlag = true;
    error = prog->AllKernelAdd(kernelPtr, addKernelFlag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // api test
    rtKernelDetailInfo_t kernelInfo;
    rtFunctionInfo_t* functionInfo = kernelInfo.functionInfo;
    functionInfo[0].pcAddr = NULL;
    functionInfo[1].pcAddr = NULL;
    functionInfo[0].prefetchCnt = 0U;
    functionInfo[1].prefetchCnt = 0U;

    MOCKER_CPP(&Runtime::KernelLookup).stubs().will(returnValue(nullptr));
    error = rtKernelGetAddrAndPrefCntV2(handle, NULL, NULL, RT_DYNAMIC_SHAPE_KERNEL, &kernelInfo);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
TEST_F(CloudV2ApiTest, LAUNCH_ALL_KERNEL_TEST_2_V2_error2)
{
    // bin register
    size_t MAX_LENGTH = 75776;
    FILE* objFile = fopen("llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o", "rb");
    if (NULL == objFile) {
        printf("master open error\n");
        return;
    }

    char data[MAX_LENGTH];
    size_t len = 0;
    len = fread(data, sizeof(char), MAX_LENGTH, objFile);
    fclose(objFile);

    rtError_t error;
    void* handle;
    Program* prog;
    rtDevBinary_t bin;
    bin.magic = RT_DEV_BINARY_MAGIC_ELF;
    bin.version = 2;
    bin.data = data;
    bin.length = len;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtDevBinaryRegister(&bin, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // constructing dynamic shape kernel
    prog = rt_ut::UnwrapOrNull<Program>(handle);
    ASSERT_NE(prog, nullptr);
    Kernel* kernelPtr = new (std::nothrow) Kernel("", 355ULL, prog, RT_KERNEL_ATTR_TYPE_AICORE, 10);
    if (NULL == kernelPtr) {
        error = rtStreamSynchronize(NULL);
        EXPECT_EQ(error, RT_ERROR_NONE);

        error = rtDevBinaryUnRegister(handle);
        EXPECT_EQ(error, RT_ERROR_NONE);

        printf("kernelPtr is null\n");
        return;
    }

    const uint32_t nameOffset = prog->AppendKernelName("355");
    kernelPtr->SetNameOffset(nameOffset);

    prog->kernelCount_ = 1;
    if (prog->KernelTable_ == nullptr) {
        prog->KernelTable_ = new rtKernelArray_t[1];
    }
    bool addKernelFlag = true;
    error = prog->AllKernelAdd(kernelPtr, addKernelFlag);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // api test
    rtKernelDetailInfo_t kernelInfo;
    rtFunctionInfo_t* functionInfo = kernelInfo.functionInfo;
    functionInfo[0].pcAddr = NULL;
    functionInfo[1].pcAddr = NULL;
    functionInfo[0].prefetchCnt = 0U;
    functionInfo[1].prefetchCnt = 0U;

    error = rtKernelGetAddrAndPrefCntV2(handle, NULL, NULL, RT_STATIC_SHAPE_KERNEL, &kernelInfo);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, KERNEL_LAUNCH_EX_1)
{
    rtError_t error;
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    void* devPtr;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = api.KernelLaunchEx("", (void*)1, 1, 0, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.ManagedMemFree(NULL);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    uint64_t size = 128;
    uint32_t device = 1;
    void* ptr = NULL;

    MOCKER(halShmemCloseHandle).stubs().will(returnValue(DRV_ERROR_RESERVED));

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.MemSetSync(devPtr, 60, 0, 60);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.MemPrefetchToDevice(ptr, size, device);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = api.IpcSetMemoryAttr("mem1", RT_ATTR_TYPE_MAX, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    GlobalMockObject::verify();

    void* dst = NULL;
    const void* src = NULL;
    uint64_t count = 0;
    rtRecudeKind_t kind;
    rtDataType_t type;
    Stream* stream = NULL;
    error = api.ReduceAsync(dst, src, count, kind, type, stream, 0);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    g_isAddrFlatDevice = true;
    error = api.IpcSetMemoryAttr("mem1", RT_ATTR_TYPE_MEM_MAP, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, label_api)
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
    error = rtLabelGoto(label, nullptr);
    EXPECT_NE(error, RT_ERROR_NONE);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtLabelGoto(label, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtLabelDestroy(label);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}
// changed
TEST_F(CloudV2ApiTest, memcpy_async_host_to_device_910_93)
{
    rtError_t error;
    void* hostPtr;
    void* devPtr;
    size_t size = 128;

    hostPtr = malloc(size); /* malloc host pageable memory */
    EXPECT_EQ(true, hostPtr != nullptr);

    error = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(RT_ERROR_NONE, error);

    struct DVattribute dvAttributesSrc, dvAttributesDst;
    dvAttributesSrc.memType = DV_MEM_USER_MALLOC;
    dvAttributesDst.memType = DV_MEM_LOCK_DEV;

    MOCKER(drvMemGetAttribute)
        .stubs()
        .with(eq(RtPtrToPtr<DVdeviceptr>(hostPtr)), outBoundP(&dvAttributesSrc))
        .will(returnValue(DRV_ERROR_NONE));

    MOCKER(drvMemGetAttribute)
        .stubs()
        .with(eq(RtPtrToPtr<DVdeviceptr>(devPtr)), outBoundP(&dvAttributesDst))
        .will(returnValue(DRV_ERROR_NONE));

    error = rtMemcpyAsync(devPtr, size, hostPtr, size, RT_MEMCPY_HOST_TO_DEVICE, NULL);
    EXPECT_EQ(RT_ERROR_NONE, error);

    error = rtStreamSynchronize(NULL);
    EXPECT_EQ(RT_ERROR_NONE, error);

    error = rtFree(devPtr);
    EXPECT_EQ(RT_ERROR_NONE, error);

    free(hostPtr);
}

TEST_F(CloudV2ApiTest, LAUNCH_KERNEL_WITH_TYPE)
{
    rtError_t error;
    rtDevBinary_t devBin;
    void* binHandle_;
    uint32_t binary_[32];

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    void* args[] = {&error, NULL};
    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;
    error = rtDevBinaryRegister(&devBin, &binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* stub_func = (void*)0x123;
    error = rtFunctionRegister(binHandle_, stub_func, "stub_func1", "foo", (1 << 16)); // mix aic

    stub_func = (void*)0x1234;
    error = rtFunctionRegister(binHandle_, stub_func, "stub_func1", "foo", (2 << 16)); // mix aiv

    stub_func = (void*)0x12345;
    error = rtFunctionRegister(binHandle_, stub_func, "stub_func1", "foo", (3 << 16)); // mix aic && aiv

    error = rtDevBinaryUnRegister(binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, GetDevArgsAddr)
{
    rtStream_t stm;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    rtError_t error = rtStreamCreate(&stm, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint64_t arg = 0x1234567890;
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &arg;
    argsInfo.argsSize = sizeof(arg);
    void *devArgsAddr = nullptr, *argsHandle = nullptr;
    error = rtGetDevArgsAddr(stm, &argsInfo, &devArgsAddr, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stm);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, mem_wait_record_task_01)
{
    rtError_t error;
    rtStream_t stream;
    void* devPtr;

    MOCKER(memcpy_s).stubs().will(invoke(MemcpySSuccessStub));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();

    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EnableValueWaitFeatureForTest();
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream_));
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream));

    error = rtsValueWrite(devPtr, 0, 0, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWait(devPtr, 0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    error = rtStreamDestroyForce(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(CloudV2ApiTest, mem_wait_record_task_03)
{
    rtError_t error;
    rtStream_t stream;
    void* devPtr;
    rtContext_t ctx;
    Context* context = NULL;

    MOCKER(memcpy_s).stubs().will(invoke(MemcpySSuccessStub));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtCtxGetCurrent(&ctx);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();

    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EnableValueWaitFeatureForTest();
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream_));
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream));

    context = (Context*)ctx;

    error = rtsValueWrite(devPtr, 0, 0, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWait(devPtr, 0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    error = rtStreamDestroyForce(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(CloudV2ApiTest, mem_wait_record_task_04)
{
    rtError_t error;
    rtStream_t stream;
    void* devPtr;
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileLogDecorator api(&impl, &profiler);
    ApiProfileDecorator api_2(&impl, &profiler);
    ApiDecorator api_3(&impl);

    MOCKER(memcpy_s).stubs().will(invoke(MemcpySSuccessStub));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();

    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EnableValueWaitFeatureForTest();
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream_));
    MockMemValueSubmitSuccess(rt_ut::UnwrapOrNull<Stream>(stream));

    error = rtsValueWrite(devPtr, 0, 0, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWait(devPtr, 0, 0, stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.MemWriteValue(devPtr, 0, 0, rt_ut::UnwrapOrNull<Stream>(stream_));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.MemWaitValue(devPtr, 0, 1, rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api_2.MemWriteValue(devPtr, 0, 0, rt_ut::UnwrapOrNull<Stream>(stream_));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api_2.MemWaitValue(devPtr, 0, 1, rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api_3.MemWriteValue(devPtr, 0, 0, rt_ut::UnwrapOrNull<Stream>(stream_));
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api_3.MemWaitValue(devPtr, 0, 1, rt_ut::UnwrapOrNull<Stream>(stream));
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    error = rtStreamDestroyForce(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

TEST_F(CloudV2ApiTest, mem_wait_record_task_05)
{
    rtError_t error;
    void* devPtr;

    MOCKER(memcpy_s).stubs().will(invoke(MemcpySSuccessStub));

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&devPtr, 60, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    NpuDriver* rawDrv = new NpuDriver();

    rtPointerAttributes_t rtAttributes;
    rtAttributes.deviceID = 0;
    rtAttributes.memoryType = RT_MEMORY_TYPE_DEVICE;
    rtAttributes.locationType = RT_MEMORY_LOC_DEVICE;
    MOCKER_CPP_VIRTUAL(rawDrv, &NpuDriver::PointerGetAttributes)
        .stubs()
        .with(outBoundP(&rtAttributes, sizeof(rtAttributes)), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    EnableValueWaitFeatureForTest();
    MockMemValueSubmitSuccess(Runtime::Instance()->CurrentContext()->DefaultStream_());

    error = rtsValueWrite(devPtr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsValueWait(devPtr, 0, 0, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete rawDrv;
}

namespace {
namespace batch_test = cce::runtime::ut::stream_mem_op;

void SetupBatchMocks(ApiImpl& impl)
{
    batch_test::State() = batch_test::StateData{};
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes).stubs().will(invoke(batch_test::DeviceAttributes));
    MOCKER(cce::runtime::MemWriteValue).stubs().will(invoke(batch_test::Write));
    MOCKER(cce::runtime::MemWaitValue).stubs().will(invoke(batch_test::Wait));
}
} // namespace

TEST_F(CloudV2ApiTest, StreamBatchMemOpOrderedSubmission)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    rtStreamBatchMemOpParams_t params[] = {
        batch_test::Param(true, 11U), batch_test::Param(false, 22U, 3U), batch_test::Param(true, 33U)};
    params[1].valueWait.devAddr = reinterpret_cast<void*>(0x20000008ULL);
    params[2].valueWrite.devAddr = reinterpret_cast<void*>(0x20000010ULL);
    EXPECT_EQ(rtStreamBatchMemOp(params, 3U, 0U, stream_), RT_ERROR_NONE);
    const auto& calls = batch_test::State().launches;
    ASSERT_EQ(calls.size(), 3U);
    EXPECT_EQ(calls[0].operation, RT_STREAM_MEM_OP_VALUE_WRITE);
    EXPECT_EQ(calls[1].operation, RT_STREAM_MEM_OP_VALUE_WAIT);
    EXPECT_EQ(calls[2].operation, RT_STREAM_MEM_OP_VALUE_WRITE);
    for (size_t i = 0U; i < calls.size(); ++i) {
        EXPECT_EQ(calls[i].value, (i + 1U) * 11U);
        EXPECT_EQ(calls[i].address, reinterpret_cast<void*>(0x20000000ULL + i * sizeof(uint64_t)));
        EXPECT_EQ(calls[i].flag, i == 1U ? 3U : 0U);
        EXPECT_EQ(calls[i].stream, rt_ut::UnwrapOrNull<Stream>(stream_));
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpDecoratorsPreserveSubmissionAndErrors)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    Profiler profiler(nullptr);
    ApiDecorator decorator(&impl);
    ApiProfileDecorator profile(&impl, &profiler);
    ApiProfileLogDecorator profileLog(&impl, &profiler);
    MOCKER_CPP(&ApiProfileDecorator::CallApiBegin).expects(never());
    MOCKER_CPP(&ApiProfileDecorator::CallApiEnd).expects(never());
    Api* decorators[] = {&decorator, &profile, &profileLog};
    Stream* stream = rt_ut::UnwrapOrNull<Stream>(stream_);
    rtStreamBatchMemOpParams_t params[] = {batch_test::Param(true, 11U), batch_test::Param(false, 22U, 3U)};
    params[1].valueWait.devAddr = reinterpret_cast<void*>(0x20000008ULL);
    for (Api* api : decorators) {
        for (size_t failAt : {SIZE_MAX, size_t{1U}}) {
            batch_test::State() = batch_test::StateData{};
            batch_test::State().failAt = failAt;
            const rtError_t expected = failAt == SIZE_MAX ? RT_ERROR_NONE : RT_ERROR_DRV_ERR;
            EXPECT_EQ(api->StreamBatchMemOp(params, 2U, 0U, stream), expected);
            const auto& calls = batch_test::State().launches;
            ASSERT_EQ(calls.size(), 2U);
            EXPECT_EQ(calls[0].operation, RT_STREAM_MEM_OP_VALUE_WRITE);
            EXPECT_EQ(calls[0].address, params[0].valueWrite.devAddr);
            EXPECT_EQ(calls[0].value, 11U);
            EXPECT_EQ(calls[0].flag, 0U);
            EXPECT_EQ(calls[0].stream, stream);
            EXPECT_EQ(calls[1].operation, RT_STREAM_MEM_OP_VALUE_WAIT);
            EXPECT_EQ(calls[1].address, params[1].valueWait.devAddr);
            EXPECT_EQ(calls[1].value, 22U);
            EXPECT_EQ(calls[1].flag, 3U);
            EXPECT_EQ(calls[1].stream, stream);
        }
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpCountAndTopLevelFlags)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    auto param = batch_test::Param(true);
    EXPECT_EQ(error.StreamBatchMemOp(&param, 0U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(error.StreamBatchMemOp(&param, 256U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(error.StreamBatchMemOp(nullptr, 1U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(error.StreamBatchMemOp(&param, 1U, 1U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(batch_test::State().launches.empty());
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpInvalidItemPublishesNothing)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    rtStreamBatchMemOpParams_t invalidParams[] = {
        batch_test::Param(true), batch_test::Param(true, 0U, 1U), batch_test::Param(false, 0U, 4U),
        batch_test::Param(true), batch_test::Param(true)};
    const uint32_t invalidTag = UINT32_MAX;
    (void)std::memcpy(&invalidParams[0], &invalidTag, sizeof(invalidTag));
    invalidParams[3].valueWrite.devAddr = nullptr;
    invalidParams[4].valueWrite.devAddr = reinterpret_cast<void*>(0x20000001ULL);
    for (const auto& invalid : invalidParams) {
        rtStreamBatchMemOpParams_t params[] = {batch_test::Param(true), invalid};
        EXPECT_EQ(error.StreamBatchMemOp(params, 2U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
        EXPECT_TRUE(batch_test::State().launches.empty());
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpReservedTailPublishesNothing)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    for (bool write : {true, false}) {
        for (size_t offset = sizeof(rtValueWaitParams_t); offset < sizeof(rtStreamBatchMemOpParams_t); ++offset) {
            rtStreamBatchMemOpParams_t params[] = {batch_test::Param(true), batch_test::Param(write)};
            reinterpret_cast<uint8_t*>(&params[1])[offset] = 1U;
            EXPECT_EQ(error.StreamBatchMemOp(params, 2U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
            EXPECT_TRUE(batch_test::State().launches.empty());
        }
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpIgnoresImplicitPadding)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    rtStreamBatchMemOpParams_t params[] = {batch_test::Param(true, 11U), batch_test::Param(false, 22U, 3U)};
    for (auto& param : params) {
        auto* bytes = reinterpret_cast<uint8_t*>(&param);
        const size_t tagEnd = sizeof(rtStreamMemOpType_t);
        const size_t addressOffset = offsetof(rtValueWaitParams_t, devAddr);
        (void)std::memset(bytes + tagEnd, 0xA5, addressOffset - tagEnd);
        const size_t flagEnd = offsetof(rtValueWaitParams_t, flag) + sizeof(unsigned int);
        (void)std::memset(bytes + flagEnd, 0xA5, sizeof(rtValueWaitParams_t) - flagEnd);
    }
    EXPECT_EQ(error.StreamBatchMemOp(params, 2U, 0U, nullptr), RT_ERROR_NONE);
    const auto& calls = batch_test::State().launches;
    ASSERT_EQ(calls.size(), 2U);
    EXPECT_EQ(calls[0].operation, RT_STREAM_MEM_OP_VALUE_WRITE);
    EXPECT_EQ(calls[0].value, 11U);
    EXPECT_EQ(calls[1].operation, RT_STREAM_MEM_OP_VALUE_WAIT);
    EXPECT_EQ(calls[1].value, 22U);
    EXPECT_EQ(calls[1].flag, 3U);
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpAttributeFailurePublishesNothing)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes).reset();
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes)
        .stubs()
        .will(invoke(+[](ApiImpl*, const void* address, rtPtrAttributes_t* attributes) -> rtError_t {
            attributes->location.type = RT_MEMORY_LOC_DEVICE;
            return address == reinterpret_cast<void*>(UINTPTR_MAX) ? RT_ERROR_DRV_ERR : RT_ERROR_NONE;
        }));
    ApiErrorDecorator error(&impl);
    rtStreamBatchMemOpParams_t params[] = {batch_test::Param(true), batch_test::Param(false)};
    params[1].valueWait.devAddr = reinterpret_cast<void*>(UINTPTR_MAX);
    EXPECT_EQ(error.StreamBatchMemOp(params, 2U, 0U, nullptr), RT_ERROR_DRV_ERR);
    EXPECT_TRUE(batch_test::State().launches.empty());
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpHostMemoryPublishesNothing)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes).reset();
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes)
        .stubs()
        .will(invoke(+[](ApiImpl*, const void*, rtPtrAttributes_t* attributes) -> rtError_t {
            attributes->location.type = RT_MEMORY_LOC_HOST;
            return RT_ERROR_NONE;
        }));
    ApiErrorDecorator error(&impl);
    auto param = batch_test::Param(true);
    EXPECT_EQ(error.StreamBatchMemOp(&param, 1U, 0U, nullptr), RT_ERROR_INVALID_VALUE);
    EXPECT_TRUE(batch_test::State().launches.empty());
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpLegalCountBoundaries)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    for (size_t count : {size_t{1U}, size_t{255U}}) {
        std::vector<rtStreamBatchMemOpParams_t> params;
        for (size_t i = 0U; i < count; ++i) {
            params.push_back(batch_test::Param(i % 2U == 0U, i));
        }
        batch_test::State().launches.clear();
        EXPECT_EQ(error.StreamBatchMemOp(params.data(), count, 0U, nullptr), RT_ERROR_NONE);
        const auto& calls = batch_test::State().launches;
        ASSERT_EQ(calls.size(), count);
        for (size_t i = 0U; i < count; ++i) {
            EXPECT_EQ(calls[i].operation, i % 2U == 0U ? RT_STREAM_MEM_OP_VALUE_WRITE : RT_STREAM_MEM_OP_VALUE_WAIT);
            EXPECT_EQ(calls[i].value, i);
            EXPECT_EQ(calls[i].stream, Runtime::Instance()->CurrentContext()->DefaultStream_());
        }
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpSubmissionFailureStopsWithoutRetry)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    ApiErrorDecorator error(&impl);
    rtStreamBatchMemOpParams_t params[] = {
        batch_test::Param(true, 1U), batch_test::Param(false, 2U), batch_test::Param(true, 3U)};
    // Fail both native operation types; the unsubmitted suffix must remain untouched.
    for (size_t index : {size_t{0U}, size_t{1U}}) {
        batch_test::State().launches.clear();
        batch_test::State().failAt = index;
        EXPECT_EQ(error.StreamBatchMemOp(params, 3U, 0U, nullptr), RT_ERROR_DRV_ERR);
        ASSERT_EQ(batch_test::State().launches.size(), index + 1U);
        EXPECT_EQ(batch_test::State().launches.front().value, 1U);
        EXPECT_EQ(batch_test::State().launches.back().value, index + 1U);
    }
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpCaptureTasks)
{
    ApiImpl impl;
    batch_test::State() = batch_test::StateData{};
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::PtrGetAttributes).stubs().will(invoke(batch_test::DeviceAttributes));
    rtStream_t captureStream = nullptr;
    rtModel_t model = nullptr;
    void* devAddr = nullptr;
    ASSERT_EQ(rtMalloc(&devAddr, 64U, RT_MEMORY_HBM, DEFAULT_MODULEID), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamCreate(&captureStream, 0), RT_ERROR_NONE);
    ASSERT_EQ(rtStreamBeginCapture(captureStream, RT_STREAM_CAPTURE_MODE_GLOBAL), RT_ERROR_NONE);

    rtStreamBatchMemOpParams_t params[] = {
        batch_test::Param(true, 11U), batch_test::Param(false, 11U, 1U), batch_test::Param(true, 33U)};
    params[0].valueWrite.devAddr = devAddr;
    params[1].valueWait.devAddr = devAddr;
    params[2].valueWrite.devAddr = devAddr;
    // A rejected batch must not append its otherwise valid prefix to the graph.
    params[2].valueWrite.flag = 1U;
    EXPECT_EQ(rtStreamBatchMemOp(params, 3U, 0U, captureStream), ACL_ERROR_RT_PARAM_INVALID);
    params[2].valueWrite.flag = 0U;
    ASSERT_EQ(rtStreamBatchMemOp(params, 3U, 0U, captureStream), RT_ERROR_NONE);
    (void)std::memset(params, 0, sizeof(params));
    ASSERT_EQ(rtStreamEndCapture(captureStream, &model), RT_ERROR_NONE);

    uint32_t count = 0U;
    ASSERT_EQ(rtModelGetTasks(model, nullptr, &count), RT_ERROR_NONE);
    std::vector<void*> tasks(count);
    ASSERT_EQ(rtModelGetTasks(model, tasks.data(), &count), RT_ERROR_NONE);
    size_t index = 0U;
    const uint64_t values[] = {11U, 11U, 33U};
    for (void* rawTask : tasks) {
        const TaskInfo* task = static_cast<const TaskInfo*>(rawTask);
        if ((task->type != TS_TASK_TYPE_MEM_WRITE_VALUE) && (task->type != TS_TASK_TYPE_MEM_WAIT_VALUE)) {
            continue;
        }
        ASSERT_LT(index, 3U);
        if (index == 1U) {
            EXPECT_EQ(task->type, TS_TASK_TYPE_MEM_WAIT_VALUE);
            EXPECT_EQ(task->u.memWaitValueTask.devAddr, reinterpret_cast<uintptr_t>(devAddr));
            EXPECT_EQ(task->u.memWaitValueTask.value, values[index]);
            EXPECT_EQ(task->u.memWaitValueTask.flag, 1U);
        } else {
            EXPECT_EQ(task->type, TS_TASK_TYPE_MEM_WRITE_VALUE);
            EXPECT_EQ(task->u.memWriteValueTask.devAddr, reinterpret_cast<uintptr_t>(devAddr));
            EXPECT_EQ(task->u.memWriteValueTask.value, values[index]);
        }
        ++index;
    }
    EXPECT_EQ(index, 3U);
    EXPECT_EQ(rtModelDestroy(model), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(captureStream), RT_ERROR_NONE);
    EXPECT_EQ(rtFree(devAddr), RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, StreamBatchMemOpFeatureDisabled)
{
    ApiImpl impl;
    SetupBatchMocks(impl);
    auto param = batch_test::Param(true);
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature)
        .expects(once())
        .with(mockcpp::any(), eq(RtOptionalFeatureType::RT_FEATURE_TASK_VALUE_WAIT))
        .will(returnValue(false));
    EXPECT_EQ(rtStreamBatchMemOp(&param, 1U, 0U, stream_), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_TRUE(batch_test::State().launches.empty());
}

class CloudV2ApiTest2 : public testing::Test {
public:
    static rtError_t GetNotifyPhyInfo_stub_succ(
        cce::runtime::ApiImpl* api, Notify* const inNotify, rtNotifyPhyInfo* notifyInfo)
    {
        notifyInfo->phyId = 1;
        notifyInfo->tsId = 2;
        return RT_ERROR_NONE;
    }

    static int32_t stubRtsDeviceTaskAbortCallback(
        uint32_t devId, rtDeviceTaskAbortStage stage, uint32_t timeout, void* args)
    {
        return 0;
    }

protected:
    static void SetUpTestCase()
    {
        Runtime* const runtime = Runtime::Instance();
        savedChip_ = runtime->chipType_;
        savedGlobalChip_ = GlobalContainer::GetRtChipType();
        savedSoc_ = GlobalContainer::GetSocVersion();
        savedUserSoc_ = GlobalContainer::GetUserSocVersion();
        savedHardwareSoc_ = GlobalContainer::GetHardwareSocVersion();
        savedUserSetSoc_ = runtime->GetIsUserSetSocVersion();
        savedDisableThread_ = runtime->GetDisableThread();
        savedChipProperties_ = runtime->GetCurChipProperties();
        savedRawSoc_ = runtime->GetRawSocVersion();
        savedStarsPendingMax_ = runtime->starsPendingMax_;
        savedPlatformPropertiesValid_ = (GET_DEV_PROPERTIES(CHIP_910_B_93, savedPlatformProperties_) == RT_ERROR_NONE);
        const auto properties = runtime->propertiesMap_.find(CHIP_910_B_93);
        savedRuntimePropertiesPresent_ = (properties != runtime->propertiesMap_.end());
        if (savedRuntimePropertiesPresent_) {
            savedRuntimeProperties_ = properties->second;
        }
        savedDriver_ = runtime->driverFactory_.GetDriverIfCreated(NPU_DRIVER);
        if (savedDriver_ != nullptr) {
            savedDriverProperties_ = savedDriver_->GetDevProperties();
        }
        savedTimeoutInitialized_ = runtime->timeoutConfig_.isInit;
        savedTimeoutInterval_ = runtime->timeoutConfig_.interval;
        GlobalContainer::SetHardwareSocVersion("Ascend910B");
        ASSERT_EQ(rtSetSocVersion("Ascend910B"), ACL_RT_SUCCESS);
        runtime->SetIsUserSetSocVersion(false);
        ASSERT_EQ(rtSetDevice(0), ACL_RT_SUCCESS);
        (void)rtSetTSDevice(1);
    }

    static void TearDownTestCase()
    {
        Runtime* const runtime = Runtime::Instance();
        if (runtime->CurrentContext() != nullptr) {
            (void)rtDeviceReset(0);
        }
        runtime->SetChipType(savedChip_);
        GlobalContainer::SetRtChipType(savedGlobalChip_);
        GlobalContainer::SetSocVersion(savedSoc_);
        GlobalContainer::SetUserSocVersion(savedUserSoc_);
        GlobalContainer::SetHardwareSocVersion(savedHardwareSoc_);
        runtime->SetIsUserSetSocVersion(savedUserSetSoc_);
        runtime->SetDisableThread(savedDisableThread_);
        runtime->curChipProperties_ = savedChipProperties_;
        runtime->SetSocVersion(savedRawSoc_);
        runtime->starsPendingMax_ = savedStarsPendingMax_;
        if (savedPlatformPropertiesValid_) {
            SET_DEV_PROPERTIES(CHIP_910_B_93, savedPlatformProperties_);
        }
        if (savedRuntimePropertiesPresent_) {
            runtime->propertiesMap_[CHIP_910_B_93] = savedRuntimeProperties_;
        } else {
            runtime->propertiesMap_.erase(CHIP_910_B_93);
        }
        if (savedDriver_ != nullptr) {
            savedDriver_->RefreshDevProperties(savedDriverProperties_);
        }
        runtime->timeoutConfig_.interval = savedTimeoutInterval_;
        runtime->timeoutConfig_.isInit = savedTimeoutInitialized_;
    }

    virtual void SetUp()
    {
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown() { GlobalMockObject::verify(); }

private:
    inline static rtChipType_t savedChip_{CHIP_BEGIN};
    inline static rtChipType_t savedGlobalChip_{CHIP_BEGIN};
    inline static std::string savedSoc_;
    inline static std::string savedUserSoc_;
    inline static std::string savedHardwareSoc_;
    inline static bool savedUserSetSoc_{false};
    inline static bool savedDisableThread_{false};
    inline static DevProperties savedChipProperties_{};
    inline static std::string savedRawSoc_;
    inline static uint32_t savedStarsPendingMax_{0U};
    inline static bool savedPlatformPropertiesValid_{false};
    inline static DevProperties savedPlatformProperties_{};
    inline static bool savedRuntimePropertiesPresent_{false};
    inline static DevProperties savedRuntimeProperties_{};
    inline static Driver* savedDriver_ = nullptr;
    inline static DevProperties savedDriverProperties_{};
    inline static bool savedTimeoutInitialized_{false};
    inline static float64_t savedTimeoutInterval_{0.0};
};

TEST_F(CloudV2ApiTest2, ipc_open_with_flag_succ)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t phyDevId;
    uint32_t tsId;
    uint32_t notifyId;
    rtNotifyPhyInfo notifyInfo;
    rtNotify_t notify = nullptr;
    Notify* notifyObj = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notifyObj, nullptr);
    InitEmbeddedInnerHandle<Notify>(notifyObj);
    g_ipcOpenNotifyRet = notifyObj;

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::IpcOpenNotify).stubs().will(invoke(IpcOpenNotifyStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetNotifyPhyInfo).stubs().will(invoke(GetNotifyPhyInfo_stub_succ));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::NotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtIpcOpenNotifyWithFlag(&notify, "abc", 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtNotifyGetPhyInfo(notify, &phyDevId, &tsId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(phyDevId, 1);
    EXPECT_EQ(tsId, 2);
    error = rtNotifyGetPhyInfoExt(notify, &notifyInfo);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    rtNotifyDestroy(notify);
    g_ipcOpenNotifyRet = nullptr;
    delete notifyObj;
}

TEST_F(CloudV2ApiTest2, notify_get_phyinfo_invalid_1)
{
    ApiImpl apiImpl;
    rtNotify_t notify = nullptr;
    rtError_t error;
    uint32_t phyDevId;
    uint32_t tsId;
    uint32_t notifyId;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    Notify* notifyObj = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notifyObj, nullptr);
    InitEmbeddedInnerHandle<Notify>(notifyObj);
    g_ipcOpenNotifyRet = notifyObj;

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::IpcOpenNotify).stubs().will(invoke(IpcOpenNotifyStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetNotifyPhyInfo).stubs().then(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::NotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtIpcOpenNotifyWithFlag(&notify, "abc", 0);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtNotifyGetPhyInfo(notify, &phyDevId, &tsId);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    rtNotifyDestroy(notify);
    g_ipcOpenNotifyRet = nullptr;
    delete notifyObj;
}

TEST_F(CloudV2ApiTest2, rtGetP2PStatus)
{
    rtError_t error;
    uint32_t status = 0;

    error = rtGetP2PStatus(0, 0, &status);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtGetP2PStatus(0, 0, NULL);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    MOCKER(drvGetP2PStatus).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));
    error = rtGetP2PStatus(0, 0, &status);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest2, ipc_open_with_flag_error)
{
    ApiImpl apiImpl;
    rtNotify_t notify;
    rtError_t error;
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::IpcOpenNotify).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    error = rtIpcOpenNotifyWithFlag(&notify, "abc", 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest2, notify_record)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;

    error = rtNotifyCreate(device_id, &notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyRecord(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyWait(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest2, notify_record1)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;
    int32_t time_out = 70;

    error = rtNotifyCreate(device_id, &notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyRecord(notify, NULL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyWaitWithTimeOut(notify, NULL, time_out);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest2, rtStreamSetModeTest_normal)
{
    Runtime* const rt = Runtime::Instance();
    Device* const device = rt->DeviceRetain(0, 0);
    ASSERT_NE(device, nullptr);
    const uint32_t version = device->GetTschVersion();
    const ScopeGuard restoreDevice([&]() {
        device->SetTschVersion(version);
        rt->DeviceRelease(device);
    });
    device->SetTschVersion(TS_VERSION_SET_STREAM_MODE);

    rtStream_t stm = nullptr;
    ASSERT_EQ(rtStreamCreate(&stm, 0), ACL_RT_SUCCESS);
    const ScopeGuard destroyStream([&]() { EXPECT_EQ(rtStreamDestroy(stm), ACL_RT_SUCCESS); });
    Stream* const stream = rt_ut::UnwrapOrNull<Stream>(stm);
    ASSERT_NE(stream, nullptr);
    Context* const context = stream->Context_();
    ASSERT_NE(context, nullptr);
    const rtError_t contextStatus = context->GetFailureError();
    const TsStreamFailureMode ctxMode = context->GetCtxMode();
    const ScopeGuard restoreContext([&]() {
        context->SetFailureError(contextStatus);
        context->SetCtxMode(ctxMode);
    });
    context->SetCtxMode(STOP_ON_FAILURE);

    stream->EnterFailureAbort();
    EXPECT_EQ(stream->GetFailureMode(), 2);
}

TEST_F(CloudV2ApiTest2, reset_device_force)
{
    rtStream_t* stream = nullptr;
    (void)rtSetDevice(0);
    (void)rtSetDevice(0);
    (void)rtSetDevice(0);
    (void)rtSetDevice(0);

    rtError_t error;
    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    int32_t devId;
    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceResetForce(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtDeviceResetForce(0);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtGetDevice(0);
    EXPECT_NE(error, RT_ERROR_NONE);
    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest2, set_device_by_default_device_id)
{
    Runtime* const runtime = Runtime::Instance();
    const int32_t previousDefaultDevice = static_cast<int32_t>(runtime->GetDefaultDeviceId());
    const ScopeGuard restoreDefaultDevice([&]() { runtime->SetDefaultDeviceId(previousDefaultDevice); });

    rtError_t error;
    error = rtSetDevice(0);
    ASSERT_EQ(error, RT_ERROR_NONE);
    const ScopeGuard resetDevice([]() { EXPECT_EQ(rtDeviceReset(0), RT_ERROR_NONE); });
    error = rtSetDefaultDeviceId(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    int32_t devId;
    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest2, set_device_by_default_device_id_02)
{
    Runtime* const rtInstance = Runtime::Instance();
    const int32_t previousDefaultDevice = static_cast<int32_t>(rtInstance->GetDefaultDeviceId());
    const ScopeGuard restoreDefaultDevice([&]() { rtInstance->SetDefaultDeviceId(previousDefaultDevice); });

    rtError_t error = rtDeviceResetForce(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetDefaultDeviceId(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(rtInstance->defaultDeviceId_, 0);
    EXPECT_EQ(rtInstance->hasSetDefaultDevId_, true);
    // 隐式setdevice
    rtStream_t stream;
    EXPECT_EQ(rtStreamCreate(&stream, 0), RT_ERROR_NONE);
    EXPECT_EQ(rtStreamDestroy(stream), RT_ERROR_NONE);

    error = rtDeviceResetForce(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetDefaultDeviceId(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    int32_t devId;
    error = rtCtxGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtSetDefaultDeviceId(0xFFFFFFFF);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

class CloudV2ApiTest3 : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        (void)rtSetSocVersion("Ascend910B1");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        (void)rtSetDevice(0);
        (void)rtSetTSDevice(1);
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
        delete rawDevice;

        std::cout << "api test start:" << error1 << ", " << error2 << ", " << error3 << ", " << error4 << std::endl;
    }

    static void TearDownTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        rtError_t error1 = rtStreamDestroy(stream_);
        rtError_t error2 = rtEventDestroy(event_);
        rtError_t error3 = rtDevBinaryUnRegister(binHandle_);
        std::cout << "api test start end : " << error1 << ", " << error2 << ", " << error3 << std::endl;
        GlobalMockObject::verify();
        rtDeviceReset(0);
        (void)rtSetSocVersion("");
        ((Runtime*)Runtime::Instance())->SetIsUserSetSocVersion(false);
    }

    virtual void SetUp()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
        RawDevice* rawDevice = new RawDevice(0);
        MOCKER_CPP_VIRTUAL(rawDevice, &RawDevice::SetTschVersionForCmodel).stubs().will(ignoreReturnValue());
        delete rawDevice;
    }

    virtual void TearDown() { GlobalMockObject::verify(); }

public:
    static int32_t StubTaskAbortCallBack(uint32_t devId, rtTaskAbortStage_t stage, uint32_t timeout, void* args)
    {
        g_taskAbortCallBack = true;
        return 0;
    }

    static int32_t stubRtsDeviceTaskAbortCallback(
        uint32_t devId, rtDeviceTaskAbortStage stage, uint32_t timeout, void* args)
    {
        return 0;
    }

    static rtStream_t stream_;
    static rtEvent_t event_;
    static void* binHandle_;
    static char function_;
    static uint32_t binary_[32];
    static Driver* driver_;
    static bool g_taskAbortCallBack;
};
rtStream_t CloudV2ApiTest3::stream_ = nullptr;
rtEvent_t CloudV2ApiTest3::event_ = nullptr;
void* CloudV2ApiTest3::binHandle_ = nullptr;
char CloudV2ApiTest3::function_ = 'a';
uint32_t CloudV2ApiTest3::binary_[32] = {};
Driver* CloudV2ApiTest3::driver_ = nullptr;
bool CloudV2ApiTest3::g_taskAbortCallBack = false;

TEST_F(CloudV2ApiTest3, TEST_Stars_Launch)
{
    cce::runtime::rtStarsCommonSqe_t commonSqe = {{0}, {0}};
    commonSqe.sqeHeader.type = RT_STARS_SQE_TYPE_VPC;

    rtStream_t stream;
    rtError_t error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStarsTaskLaunch(&commonSqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStarsTaskLaunch(&commonSqe, sizeof(cce::runtime::rtStarsCommonSqe_t) - 1, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStarsTaskLaunch(NULL, 0, stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    commonSqe.sqeHeader.type = RT_STARS_SQE_TYPE_END;
    error = rtStarsTaskLaunch(&commonSqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, test_get_fault_event)
{
    rtError_t error;
    uint32_t eventCount = 0U;
    rtDmsEventFilter filter = {};
    rtDmsFaultEvent dmsEvent = {};
    MOCKER(halGetFaultEvent).expects(once()).will(returnValue(DRV_ERROR_NONE));
    error = rtGetFaultEvent(0, nullptr, nullptr, 10, &eventCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetFaultEvent(0, &filter, nullptr, sizeof(rtDmsFaultEvent), &eventCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetFaultEvent(0, &filter, &dmsEvent, sizeof(rtDmsFaultEvent), nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtGetFaultEvent(0, &filter, &dmsEvent, sizeof(rtDmsFaultEvent), &eventCount);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, TaskAbortCallBack)
{
    char moduleName[] = "HCCL";
    rtError_t error;
    char args[] = "0x100";

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtSetTaskAbortCallBack(moduleName, StubTaskAbortCallBack, args);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtInstance->taskAbortCallbackMap_.count("HCCL");
    EXPECT_EQ(error, 1);
}

TEST_F(CloudV2ApiTest3, SetWaitTimeOutMilan)
{
    Runtime* const runtime = Runtime::Instance();
    const uint32_t previousWaitTimeout = runtime->GetWaitTimeout();
    const bool previousConfigured = runtime->timeoutConfig_.isCfgOpWaitTaskTimeout;
    const uint64_t previousTimeout = runtime->timeoutConfig_.opWaitTaskTimeout;
    const ScopeGuard restoreTimeout([&]() {
        runtime->SetWaitTimeout(previousWaitTimeout);
        runtime->timeoutConfig_.isCfgOpWaitTaskTimeout = previousConfigured;
        runtime->timeoutConfig_.opWaitTaskTimeout = previousTimeout;
    });
    EXPECT_EQ(rtSetOpWaitTimeOut(1), RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, set_device_repeat)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtSetDevice(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtSetDevice(-1);
    EXPECT_NE(error, RT_ERROR_NONE);

    error = rtDeviceReset(0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, rtStreamWaitEventWithTimeoutStars)
{
    rtError_t error;
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest3, rtStreamWaitEventWithTimeout)
{
    rtError_t error;
    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamWaitEventWithTimeout(nullptr, nullptr, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest3, rtStreamWaitEventStars)
{
    rtError_t error;
    error = rtStreamWaitEvent(nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    error = rtStreamWaitEvent(nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest3, rtsSetDeviceTaskAbortCallback_002)
{
    char moduleName[] = "HCCL";
    rtError_t error;
    char args[] = "0x100";

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    auto& registrations = rtInstance->taskAbortCallbackMap_;
    auto savedRegistration = [&]() {
        const std::lock_guard<std::mutex> lock(rtInstance->taskAbortMutex_);
        return registrations.extract(moduleName);
    }();
    const ScopeGuard restoreRegistration([&]() {
        const std::lock_guard<std::mutex> lock(rtInstance->taskAbortMutex_);
        registrations.erase(moduleName);
        if (!savedRegistration.empty()) {
            registrations.insert(std::move(savedRegistration));
        }
    });
    ASSERT_EQ(rtSetTaskAbortCallBack(moduleName, StubTaskAbortCallBack, args), RT_ERROR_NONE);
    error = rtsSetDeviceTaskAbortCallback(moduleName, &stubRtsDeviceTaskAbortCallback, args);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    error = rtInstance->taskAbortCallbackMap_.count("HCCL");
    EXPECT_EQ(error, 1);
}

TEST_F(CloudV2ApiTest3, rtsProfTrace_001)
{
    rtError_t error;
    int32_t length = 18;
    error = rtsProfTrace(nullptr, length, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest3, rtsProfTrace_002)
{
    rtError_t error;
    int32_t length = 20;
    uint8_t data1[length] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x11, 0x22, 0x33, 0x44, 0x55,
                             0x11, 0x22, 0x33, 0x44, 0x55, 0x11, 0x22, 0x33, 0x44, 0x55};
    error = rtsProfTrace(&data1, length, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest3, rtsProfTrace_003)
{
    rtError_t error;
    int32_t length = 15;
    uint8_t data2[length] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    error = rtsProfTrace(&data2, length, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, rtsProfTrace_004)
{
    rtError_t error;
    int32_t length = 18;
    uint8_t data3[length] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
                             0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01};
    error = rtsProfTrace(&data3, length, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, rtsNpuGetFloatOverFlowStatus)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    rtError_t error = rtsNpuGetFloatOverFlowStatus(descBuf, descBufLen, checkmode, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    free(descBuf);
}

TEST_F(CloudV2ApiTest3, rtsNpuGetFloatOverFlowDebugStatus)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    FeatureToTsVersionInit();
    Device* dev = rtInstance->GetDevice(0, 0);
    int32_t version = dev->GetTschVersion();
    dev->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_OVER_FLOW_DEBUG);
    rtError_t error = rtsNpuGetFloatOverFlowDebugStatus(descBuf, descBufLen, checkmode, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    dev->SetTschVersion(version);
    free(descBuf);
}

TEST_F(CloudV2ApiTest3, rtsNpuClearFloatOverFlowStatus)
{
    uint32_t checkmode = 0;
    rtError_t error = rtsNpuClearFloatOverFlowStatus(checkmode, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest3, rtsNpuClearFloatDebugStatus)
{
    uint32_t checkmode = 0;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    FeatureToTsVersionInit();
    rtChipType_t chipType = rtInstance->GetChipType();

    Device* dev = rtInstance->GetDevice(0, 0);
    int32_t version = dev->GetTschVersion();
    dev->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_OVER_FLOW_DEBUG);
    rtError_t error = rtsNpuClearFloatOverFlowDebugStatus(checkmode, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);
    dev->SetTschVersion(version);
}

TEST_F(CloudV2ApiTest, rtMallocPysical)
{
    rtError_t error;
    rtDrvMemHandle handVal;
    rtDrvMemProp_t prop = {};
    prop.mem_type = 1;
    prop.pg_type = 2;
    rtDrvMemHandle* handle = &handVal;
    error = rtMallocPhysical(handle, 0, &prop, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rts_ipc_open_with_flag_succ)
{
    ApiImpl apiImpl;
    rtError_t error;
    uint32_t phyDevId;
    uint32_t tsId;
    uint32_t notifyId;
    rtNotifyPhyInfo notifyInfo;
    Notify* notifyObj = new (std::nothrow) Notify(0, 0);
    ASSERT_NE(notifyObj, nullptr);
    InitEmbeddedInnerHandle<Notify>(notifyObj);
    g_ipcOpenNotifyRet = notifyObj;
    rtNotify_t notify = nullptr;

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::IpcOpenNotify).stubs().will(invoke(IpcOpenNotifyStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetNotifyPhyInfo).stubs().will(invoke(GetNotifyPhyInfoStub));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::NotifyDestroy).stubs().will(returnValue(RT_ERROR_NONE));
    error = rtsNotifyImportByKey(&notify, "aaaa", 0);
    if (error == ACL_ERROR_RT_FEATURE_NOT_SUPPORT) {
        g_ipcOpenNotifyRet = nullptr;
        delete notifyObj;
        return;
    }
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtNotifyGetPhyInfo(notify, &phyDevId, &tsId);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(phyDevId, 1);
    EXPECT_EQ(tsId, 2);
    error = rtNotifyGetPhyInfoExt(notify, &notifyInfo);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    rtNotifyDestroy(notify);
    g_ipcOpenNotifyRet = nullptr;
    delete notifyObj;
}

TEST_F(CloudV2ApiTest, rtGetOpTimeOutV2_notset)
{
    rtError_t error;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = rtInstance->GetSocVersion();

    // not set timeout
    uint32_t timeout = 0;
    RtTimeoutConfig originTimeout;
    originTimeout.isCfgOpExcTaskTimeout = Runtime::Instance()->timeoutConfig_.isCfgOpExcTaskTimeout;
    originTimeout.opExcTaskTimeout = Runtime::Instance()->timeoutConfig_.opExcTaskTimeout;
    originTimeout.isOpTimeoutMs = Runtime::Instance()->timeoutConfig_.isOpTimeoutMs;

    Runtime::Instance()->timeoutConfig_.isInit = false;
    rtInstance->SetSocVersion("Ascend910B1");
    error = rtGetOpExecuteTimeoutV2(&timeout);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(timeout, 1090922);

    Runtime::Instance()->timeoutConfig_.isOpTimeoutMs = false;
    Runtime::Instance()->timeoutConfig_.isCfgOpExcTaskTimeout = true;
    Runtime::Instance()->timeoutConfig_.opExcTaskTimeout = 0UL;
    error = rtGetOpExecuteTimeoutV2(&timeout);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(timeout, 1090922);

    Runtime::Instance()->timeoutConfig_.isOpTimeoutMs = true;
    error = rtGetOpExecuteTimeoutV2(&timeout);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(timeout, UINT32_MAX); // never timeout

    rtInstance->SetSocVersion(socVersion);
    Runtime::Instance()->timeoutConfig_.isCfgOpExcTaskTimeout = originTimeout.isCfgOpExcTaskTimeout;
    Runtime::Instance()->timeoutConfig_.opExcTaskTimeout = originTimeout.opExcTaskTimeout;
    Runtime::Instance()->timeoutConfig_.isOpTimeoutMs = originTimeout.isOpTimeoutMs;
}

TEST_F(CloudV2ApiTest, rtGetOpTimeOutV2_set)
{
    rtError_t error;
    rtStream_t stream;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    std::string socVersion = rtInstance->GetSocVersion();
    bool oriisCfgOpExcTaskTimeout = rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout;
    int32_t oriopExcTaskTimeout = rtInstance->timeoutConfig_.opExcTaskTimeout;
    rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = true;

    uint32_t timeout = 0;
    Runtime::Instance()->timeoutConfig_.isInit = false;
    rtInstance->timeoutConfig_.opExcTaskTimeout = 10;
    // change soctype
    rtInstance->SetSocVersion("Ascend910B1");
    error = rtGetOpExecuteTimeoutV2(&timeout);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(timeout, 4295);

    rtInstance->SetSocVersion(socVersion);
    rtInstance->timeoutConfig_.isCfgOpExcTaskTimeout = oriisCfgOpExcTaskTimeout;
    rtInstance->timeoutConfig_.opExcTaskTimeout = oriopExcTaskTimeout;
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_USE_AICPUTASK_TEST)
{
    rtStarsDsaSqe_t sqe = {};
    rtRandomNumTaskInfo_t task_info = {};

    task_info.randomNumFuncParaInfo.funcType = RT_RANDOM_NUM_FUNC_TYPE_NORMAL_DIS;
    uint32_t mean = 100;
    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.mean.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.mean.valueOrAddr), &mean, 2);
    task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.mean.size = 2;
    task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.mean.isAddr = false;
    uint32_t stddev = 100;
    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.stddev.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.stddev.valueOrAddr), &stddev, 2);
    task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.stddev.size = 2;
    task_info.randomNumFuncParaInfo.paramInfo.normalDisInfo.stddev.isAddr = false;

    task_info.randomParaAddr = nullptr;
    uint32_t addr = 0;
    task_info.randomResultAddr = &addr;
    task_info.randomCounterAddr = &addr;
    uint32_t seed = 0;
    memcpy_s(task_info.randomSeed.valueOrAddr, sizeof(task_info.randomSeed.valueOrAddr), &seed, sizeof(uint32_t));
    task_info.randomSeed.size = sizeof(uint32_t);
    task_info.randomSeed.isAddr = false;
    uint32_t num = 128;
    memcpy_s(task_info.randomNum.valueOrAddr, sizeof(task_info.randomNum.valueOrAddr), &num, sizeof(uint32_t));
    task_info.randomNum.size = sizeof(uint32_t);
    task_info.randomNum.isAddr = false;
    task_info.dataType = RT_RANDOM_NUM_DATATYPE_FP32;

    // uint32_t *hostPtr;
    uint32_t* devPtr;

    rtError_t error;
    rtStream_t sinkStream;
    rtStream_t execStream;
    rtModel_t model;
    uint32_t dsa_taskid = 0;
    uint32_t dsa_streamId = 0;

    uint64_t dsa_update_size = sizeof(rtRandomNumTaskInfo_t);

    error = rtStreamCreateWithFlags(&sinkStream, 5, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&execStream, 5, RT_STREAM_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, sinkStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchRandomNumTask(&task_info, sinkStream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelGetTaskId(model, &dsa_taskid, &dsa_streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr, dsa_update_size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, dsa_update_size, &task_info, dsa_update_size, RT_MEMCPY_HOST_TO_DEVICE);

    rtDsaTaskUpdateAttr_t attr = {};
    attr.srcAddr = (void*)devPtr;
    attr.size = dsa_update_size;

    rtTaskUpdateCfg_t cfg = {};
    cfg.id = RT_UPDATE_DSA_TASK;
    cfg.val.dsaTaskAttr = attr;

    // normal test
    error = rtsLaunchUpdateTask(sinkStream, dsa_taskid, execStream, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, execStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(execStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_USE_AICPUTASK_TEST_2)
{
    rtStarsDsaSqe_t sqe = {};
    rtRandomNumTaskInfo_t task_info = {};

    // uint32_t *hostPtr;
    uint32_t* devPtr;
    void* devPtr2;
    rtError_t error;
    rtStream_t sinkStream;
    rtStream_t execStream;
    rtModel_t model;
    uint32_t dsa_taskid = 0;
    uint32_t dsa_streamId = 0;

    uint64_t dsa_update_size = sizeof(rtRandomNumTaskInfo_t);

    uint32_t dropoutRation = 1000;
    error = rtMalloc((void**)&devPtr2, 20, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr2, 20, &dropoutRation, 4, RT_MEMCPY_HOST_TO_DEVICE);

    task_info.randomNumFuncParaInfo.funcType = RT_RANDOM_NUM_FUNC_TYPE_DROPOUT_BITMASK;

    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.dropoutBitmaskInfo.dropoutRation.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.dropoutBitmaskInfo.dropoutRation.valueOrAddr), &devPtr2, 8);
    task_info.randomNumFuncParaInfo.paramInfo.dropoutBitmaskInfo.dropoutRation.size = 8;
    task_info.randomNumFuncParaInfo.paramInfo.dropoutBitmaskInfo.dropoutRation.isAddr = true;

    task_info.randomParaAddr = nullptr;
    uint32_t addr = 0;
    task_info.randomResultAddr = &addr;
    task_info.randomCounterAddr = &addr;
    uint32_t seed = 0;
    memcpy_s(task_info.randomSeed.valueOrAddr, sizeof(task_info.randomSeed.valueOrAddr), &seed, sizeof(uint32_t));
    task_info.randomSeed.size = sizeof(uint32_t);
    task_info.randomSeed.isAddr = false;
    uint32_t num = 128;
    memcpy_s(task_info.randomNum.valueOrAddr, sizeof(task_info.randomNum.valueOrAddr), &num, sizeof(uint32_t));
    task_info.randomNum.size = sizeof(uint32_t);
    task_info.randomNum.isAddr = false;
    task_info.dataType = RT_RANDOM_NUM_DATATYPE_FP32;

    error = rtStreamCreateWithFlags(&sinkStream, 5, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&execStream, 5, RT_STREAM_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, sinkStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchRandomNumTask(&task_info, sinkStream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelGetTaskId(model, &dsa_taskid, &dsa_streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr, dsa_update_size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, dsa_update_size, &task_info, dsa_update_size, RT_MEMCPY_HOST_TO_DEVICE);

    rtDsaTaskUpdateAttr_t attr = {};
    attr.srcAddr = (void*)devPtr;
    attr.size = dsa_update_size;

    rtTaskUpdateCfg_t cfg = {};
    cfg.id = RT_UPDATE_DSA_TASK;
    cfg.val.dsaTaskAttr = attr;

    // normal test
    error = rtsLaunchUpdateTask(sinkStream, dsa_taskid, execStream, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, execStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(execStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_USE_AICPUTASK_TEST_3)
{
    rtStarsDsaSqe_t sqe = {};
    rtRandomNumTaskInfo_t task_info = {};

    // uint32_t *hostPtr;
    uint32_t* devPtr;
    void* devPtr2;
    rtError_t error;
    rtStream_t sinkStream;
    rtStream_t execStream;
    rtModel_t model;
    uint32_t dsa_taskid = 0;
    uint32_t dsa_streamId = 0;

    uint64_t dsa_update_size = sizeof(rtRandomNumTaskInfo_t);

    uint32_t min = 1000;
    uint32_t max = 1000;
    error = rtMalloc((void**)&devPtr2, 20, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr2, 20, &max, 4, RT_MEMCPY_HOST_TO_DEVICE);

    task_info.randomNumFuncParaInfo.funcType = RT_RANDOM_NUM_FUNC_TYPE_UNIFORM_DIS;

    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.valueOrAddr), &min, 4);
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.size = 4;
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.isAddr = false;

    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.valueOrAddr), &devPtr2, 8);
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.size = 8;
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.isAddr = true;

    task_info.randomParaAddr = nullptr;
    uint32_t addr = 0;
    task_info.randomResultAddr = &addr;
    task_info.randomCounterAddr = &addr;
    uint32_t seed = 0;
    memcpy_s(task_info.randomSeed.valueOrAddr, sizeof(task_info.randomSeed.valueOrAddr), &seed, sizeof(uint32_t));
    task_info.randomSeed.size = sizeof(uint32_t);
    task_info.randomSeed.isAddr = false;
    uint32_t num = 128;
    memcpy_s(task_info.randomNum.valueOrAddr, sizeof(task_info.randomNum.valueOrAddr), &num, sizeof(uint32_t));
    task_info.randomNum.size = sizeof(uint32_t);
    task_info.randomNum.isAddr = false;
    task_info.dataType = RT_RANDOM_NUM_DATATYPE_FP32;

    error = rtStreamCreateWithFlags(&sinkStream, 5, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&execStream, 5, RT_STREAM_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, sinkStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchRandomNumTask(&task_info, sinkStream, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelGetTaskId(model, &dsa_taskid, &dsa_streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr, dsa_update_size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr, dsa_update_size, &task_info, dsa_update_size, RT_MEMCPY_HOST_TO_DEVICE);

    rtDsaTaskUpdateAttr_t attr = {};
    attr.srcAddr = (void*)devPtr;
    attr.size = dsa_update_size;

    rtTaskUpdateCfg_t cfg = {};
    cfg.id = RT_UPDATE_DSA_TASK;
    cfg.val.dsaTaskAttr = attr;

    // normal test
    error = rtsLaunchUpdateTask(sinkStream, dsa_taskid, execStream, &cfg);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelExecute(model, execStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(execStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtsLaunchRandomNumTask_TEST_abnormal)
{
    rtRandomNumTaskInfo_t task_info = {};

    // uint32_t *hostPtr;
    void* devPtr2;
    rtError_t error;
    rtStream_t sinkStream;
    rtModel_t model;

    uint32_t min = 1000;
    uint32_t max = 1000;
    error = rtMalloc((void**)&devPtr2, 20, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMemcpy(devPtr2, 20, &max, 4, RT_MEMCPY_HOST_TO_DEVICE);

    task_info.randomNumFuncParaInfo.funcType = RT_RANDOM_NUM_FUNC_TYPE_UNIFORM_DIS;

    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.valueOrAddr), &min, 4);
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.size = 4;
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.min.isAddr = 2;

    memcpy_s(
        task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.valueOrAddr,
        sizeof(task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.valueOrAddr), &devPtr2, 8);
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.size = 8;
    task_info.randomNumFuncParaInfo.paramInfo.uniformDisInfo.max.isAddr = true;

    task_info.randomParaAddr = nullptr;
    uint32_t addr = 0;
    task_info.randomResultAddr = &addr;
    task_info.randomCounterAddr = &addr;
    uint32_t seed = 0;
    memcpy_s(task_info.randomSeed.valueOrAddr, sizeof(task_info.randomSeed.valueOrAddr), &seed, sizeof(uint32_t));
    task_info.randomSeed.size = sizeof(uint32_t);
    task_info.randomSeed.isAddr = false;
    uint32_t num = 128;
    memcpy_s(task_info.randomNum.valueOrAddr, sizeof(task_info.randomNum.valueOrAddr), &num, sizeof(uint32_t));
    task_info.randomNum.size = sizeof(uint32_t);
    task_info.randomNum.isAddr = false;
    task_info.dataType = RT_RANDOM_NUM_DATATYPE_FP32;

    error = rtStreamCreateWithFlags(&sinkStream, 5, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, sinkStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsLaunchRandomNumTask(&task_info, sinkStream, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelUnbindStream(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_PARAM_SRC_NULL)
{
    rtError_t error;
    uint32_t streamId = 1U;
    uint32_t taskId = 1U;
    uint64_t cnt = 40U;

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // src == null
    error = rtLaunchSqeUpdateTask(streamId, taskId, nullptr, cnt, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_PARAM_CNT_INVALID)
{
    rtError_t error;
    uint32_t streamId = 1U;
    uint32_t taskId = 1U;
    uint64_t src_addr = 0U;
    uint64_t cnt = 100U; // test not equa 40 byte

    rtStream_t stream;
    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // invalid  cnt
    error = rtLaunchSqeUpdateTask(streamId, taskId, reinterpret_cast<void*>(src_addr), cnt, stream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtLaunchSqeUpdateTask_PARAM_NORMAL_TEST)
{
    uint32_t* hostPtr_01;
    uint32_t* devPtr_01;
    uint32_t* hostPtr_02;
    uint32_t* devPtr_02;
    uint32_t* hostPtr_03;
    uint32_t* devPtr_03;
    uint32_t* hostPtr_04;
    uint32_t* devPtr_04;
    uint32_t* hostPtr_05;
    uint32_t* devPtr_05;

    uint32_t* hostPtr_06;
    uint32_t* devPtr_06;
    uint32_t* hostPtr_07;
    uint32_t* devPtr_07;
    uint32_t* hostPtr_08;
    uint32_t* devPtr_08;
    uint32_t* hostPtr_09;
    uint32_t* devPtr_09;
    uint32_t* hostPtr_10;
    uint32_t* devPtr_10;

    uint32_t* hostPtr;
    uint32_t* devPtr;

    rtError_t error;
    rtStream_t sinkStream;
    rtStream_t execStream;
    rtModel_t model;
    uint32_t dsa_taskid = 0;
    uint32_t dsa_streamId = 0;

    uint64_t dsa_update_size = 40U;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtStreamCreateWithFlags(&sinkStream, 5, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&execStream, 5, RT_STREAM_DEFAULT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelBindStream(model, sinkStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtStarsDsaSqe_t dsa_sqe_;
    dsa_sqe_.sqeHeader.type = 15; // RT_STARS_SQE_TYPE_DSA;
    dsa_sqe_.start = 1;
    dsa_sqe_.functionType = 0;
    dsa_sqe_.dataType = 6; // f32
    dsa_sqe_.algoType = 0;
    dsa_sqe_.paramVldBitmap = 1;
    dsa_sqe_.paramAddrValBitmap = 1;
    dsa_sqe_.kernelCredit = 100U;

    // mem_01
    error = rtMallocHost((void**)&hostPtr_01, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_01, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_01, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_01, 16, hostPtr_01, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgResultAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_01)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgResultAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_01) >> 32);

    // mem_02
    error = rtMallocHost((void**)&hostPtr_02, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_02, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_02, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_02, 16, hostPtr_02, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgStateAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_02)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgStateAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_02) >> 32);

    // mem_03
    error = rtMallocHost((void**)&hostPtr_03, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_03, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_03, 16 / sizeof(uint32_t), 0x3f000000);
    error = rtMemcpy(devPtr_03, 16, hostPtr_03, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgParamAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_03)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgParamAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_03) >> 32);

    // mem_04
    error = rtMallocHost((void**)&hostPtr_04, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_04, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_04, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_04, 16, hostPtr_04, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    dsa_sqe_.dsaCfgSeedLow = static_cast<uint32_t>((uint64_t)(devPtr_04)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgSeedHigh = static_cast<uint32_t>((uint64_t)(devPtr_04) >> 32);

    // mem_05
    error = rtMallocHost((void**)&hostPtr_05, 8, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_05, 8, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_05, 8 / sizeof(uint32_t), 0x100);
    error = rtMemcpy(devPtr_05, 8, hostPtr_05, 8, RT_MEMCPY_HOST_TO_DEVICE);

    dsa_sqe_.dsaCfgNumberLow = static_cast<uint32_t>((uint64_t)(devPtr_05)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgNumberHigh = static_cast<uint32_t>((uint64_t)(devPtr_05) >> 32);

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(&dsa_sqe_));
    input.push_back(static_cast<uintptr_t>(sizeof(dsa_sqe_)));
    input.push_back(reinterpret_cast<uintptr_t>(sinkStream));

    error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_STARS_TSK);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelGetTaskId(model, &dsa_taskid, &dsa_streamId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtEndGraph(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelLoadComplete(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // mem_06
    error = rtMallocHost((void**)&hostPtr_06, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_06, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_01, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_06, 16, hostPtr_06, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgResultAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_06)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgResultAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_06) >> 32);

    // mem_07
    error = rtMallocHost((void**)&hostPtr_07, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_07, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_07, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_07, 16, hostPtr_07, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgStateAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_07)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgStateAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_07) >> 32);

    // mem_08
    error = rtMallocHost((void**)&hostPtr_08, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_08, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_08, 16 / sizeof(uint32_t), 0x3f000000);
    error = rtMemcpy(devPtr_08, 16, hostPtr_08, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);

    dsa_sqe_.dsaCfgParamAddrLow = static_cast<uint32_t>((uint64_t)(devPtr_08)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgParamAddrHigh = static_cast<uint32_t>((uint64_t)(devPtr_08) >> 32);

    // mem_09
    error = rtMallocHost((void**)&hostPtr_09, 16, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_09, 16, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_09, 16 / sizeof(uint32_t), 0);
    error = rtMemcpy(devPtr_09, 16, hostPtr_09, 16, RT_MEMCPY_HOST_TO_DEVICE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    dsa_sqe_.dsaCfgSeedLow = static_cast<uint32_t>((uint64_t)(devPtr_09)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgSeedHigh = static_cast<uint32_t>((uint64_t)(devPtr_09) >> 32);

    // mem_10
    error = rtMallocHost((void**)&hostPtr_10, 8, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr_10, 8, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initData(hostPtr_10, 8 / sizeof(uint32_t), 0x100);
    error = rtMemcpy(devPtr_10, 8, hostPtr_10, 8, RT_MEMCPY_HOST_TO_DEVICE);

    dsa_sqe_.dsaCfgNumberLow = static_cast<uint32_t>((uint64_t)(devPtr_10)&0xFFFFFFFFU);
    dsa_sqe_.dsaCfgNumberHigh = static_cast<uint32_t>((uint64_t)(devPtr_10) >> 32);

    // mem_update_dsa
    error = rtMallocHost((void**)&hostPtr, dsa_update_size, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtMalloc((void**)&devPtr, dsa_update_size, RT_MEMORY_DEFAULT, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    initUpdateDsaSqe(hostPtr, &dsa_sqe_);
    error = rtMemcpy(devPtr, dsa_update_size, hostPtr, dsa_update_size, RT_MEMCPY_HOST_TO_DEVICE);

    // normal test
    error = rtLaunchSqeUpdateTask(dsa_streamId, dsa_taskid, devPtr, dsa_update_size, execStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // normal test 01
    error = rtLaunchSqeUpdateTask(dsa_streamId, dsa_taskid, devPtr, dsa_update_size, nullptr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    // devPtr changed
    uint64_t dsaSrcDevAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(devPtr)) + 16U;
    uint32_t* testWrongDevPtr = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(dsaSrcDevAddr));
    error = rtLaunchSqeUpdateTask(dsa_streamId, dsa_taskid, testWrongDevPtr, dsa_update_size, execStream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    Stream* modelStream = rt_ut::UnwrapOrNull<Stream>(sinkStream);
    modelStream->SetBindFlag(false);
    error = rtLaunchSqeUpdateTask(dsa_streamId, dsa_taskid, devPtr, dsa_update_size, execStream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    modelStream->SetBindFlag(true);

    // dsa task is null
    error = rtLaunchSqeUpdateTask(dsa_streamId, 65533U, devPtr, dsa_update_size, execStream);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    error = rtModelExecute(model, execStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(sinkStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(execStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_01);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_01);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_02);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_02);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_03);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_03);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_04);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_04);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_05);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_05);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_06);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_06);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_07);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_07);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_08);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_08);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_09);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_09);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr_10);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(hostPtr_10);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtNpuGetFloatStatus)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(descBuf));
    input.push_back(static_cast<uintptr_t>(descBufLen));
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_STATUS);

    EXPECT_EQ(error, RT_ERROR_NONE);

    free(descBuf);
}

TEST_F(CloudV2ApiTest, rtNpuGetFloatDebugStatus)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    FeatureToTsVersionInit();
    Device* dev = rtInstance->GetDevice(0, 0);
    int32_t version = dev->GetTschVersion();
    dev->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_OVER_FLOW_DEBUG);

    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(descBuf));
    input.push_back(static_cast<uintptr_t>(descBufLen));
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS);

    EXPECT_EQ(error, RT_ERROR_NONE);
    dev->SetTschVersion(version);
    free(descBuf);
}

TEST_F(CloudV2ApiTest, rtNpuGetFloatDebugStatus_01)
{
    void* descBuf = malloc(8); // device memory
    uint64_t descBufLen = 64;
    uint32_t checkmode = 0;

    // not mock tsch version
    std::vector<uintptr_t> input;
    input.push_back(reinterpret_cast<uintptr_t>(descBuf));
    input.push_back(static_cast<uintptr_t>(descBufLen));
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(nullptr));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_GET_FLOAT_DEBUG_STATUS);

    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    free(descBuf);
}

TEST_F(CloudV2ApiTest, rtNpuClearFloatDebugStatus)
{
    uint32_t checkmode = 0;
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    FeatureToTsVersionInit();

    Device* dev = rtInstance->GetDevice(0, 0);
    int32_t version = dev->GetTschVersion();
    dev->SetTschVersion(((uint32_t)TS_BRANCH_TRUNK << 16) | TS_VERSION_OVER_FLOW_DEBUG);
    std::vector<uintptr_t> input;
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_DEBUG_STATUS);

    EXPECT_EQ(error, RT_ERROR_NONE);
    dev->SetTschVersion(version);
}

TEST_F(CloudV2ApiTest, rtNpuClearFloatDebugStatus_01)
{
    uint32_t checkmode = 0;
    std::vector<uintptr_t> input;
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(nullptr));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_DEBUG_STATUS);

    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(CloudV2ApiTest, rtNpuClearFloatStatus)
{
    uint32_t checkmode = 0;

    std::vector<uintptr_t> input;
    input.push_back(static_cast<uintptr_t>(checkmode));
    input.push_back(reinterpret_cast<uintptr_t>(stream_));
    rtError_t error = rtGeneralCtrl(input.data(), input.size(), RT_GNL_CTRL_TYPE_NPU_CLEAR_FLOAT_STATUS);

    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtsGetHardwareSyncAddr)
{
    rtError_t error;
    void* addr = nullptr;

    Driver* driver = ((Runtime*)Runtime::Instance())->driverFactory_.GetDriver(NPU_DRIVER);
    uint64_t c2cAddr = 0x10;
    uint32_t addrLen = 2;
    MOCKER_CPP_VIRTUAL((NpuDriver*)driver, &NpuDriver::GetC2cCtrlAddr)
        .stubs()
        .with(mockcpp::any(), outBoundP(&c2cAddr, sizeof(c2cAddr)), outBoundP(&addrLen, sizeof(addrLen)))
        .will(returnValue(RT_ERROR_NONE));

    error = rtsGetHardwareSyncAddr(&addr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsGetHardwareSyncAddr(&addr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtsCmoAsyn_testCmoType)
{
    uint64_t srcAddr = 0;
    rtError_t error = rtsCmoAsync(&srcAddr, 5, RT_CMO_PREFETCH, stream_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsCmoAsync(&srcAddr, 0, RT_CMO_WRITEBACK, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // srcLen is zero invalid
    error = rtsCmoAsync(&srcAddr, 0, RT_CMO_INVALID, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);

    // srcLen is zero invalid
    error = rtsCmoAsync(&srcAddr, 0, RT_CMO_FLUSH, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest, rtsCheckMemType)
{
    rtError_t error;
    void* addr = nullptr;
    uint32_t result;
    error = rtsCheckMemType(&addr, 1, 2, &result, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);
    uint32_t flag = RT_MEMORY_ATTRIBUTE_READONLY | RT_MEMORY_DDR | RT_MEMORY_POLICY_HUGE_PAGE_ONLY | 0x40000000;
    void* devPtr = nullptr;
    error = rtDvppMallocWithFlag(&devPtr, 60, flag, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER(halMemGetInfo).stubs().will(returnValue(DRV_ERROR_IOCRL_FAIL));
    error = rtsCheckMemType(&devPtr, 1, 8, &result, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_DRV_INTERNAL_ERROR);
    error = rtDvppFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtsCmoAsyncWithBarrier_test)
{
    uint64_t srcAddr = 0;
    uint32_t logicId = 1;
    rtError_t error = rtsCmoAsyncWithBarrier(&srcAddr, 4, RT_CMO_PREFETCH, logicId, stream_);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(CloudV2ApiTest, rtsDeviceStatusQuery_01)
{
    rtError_t error = RT_ERROR_NONE;
    Runtime* rtInstance = ((Runtime*)Runtime::Instance());
    uint32_t devId = 0U;
    RawDevice* dev = new RawDevice(devId);
    rtDeviceStatus deviceStatus = RT_DEVICE_STATUS_NORMAL;
    error = rtInstance->SetWatchDogDevStatus(dev, RT_DEVICE_STATUS_ABNORMAL);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtsDeviceStatusQuery(devId, &deviceStatus);
    EXPECT_EQ(error, RT_ERROR_NONE);
    delete dev;
}

TEST_F(CloudV2ApiTest, rtsDvppLaunch_test_03)
{
    rtError_t error;
    void* args[] = {&error, NULL};
    void* stubFunc;

    MOCKER(memcpy_s).stubs().will(returnValue(NULL));
    cce::runtime::rtStarsCommonSqe_t sqe = {};
    sqe.sqeHeader.type = RT_STARS_SQE_TYPE_VPC;
    rtDvppAttr_t attr = {RT_DVPP_MAX, true};
    rtDvppCfg_t cfg = {&attr, 1};
    error = rtLaunchDvppTask(&sqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream_, &cfg);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    attr.id = RT_DVPP_CMDLIST_NOT_FREE;
    attr.value.isCmdListNotFree = false;
    error = rtLaunchDvppTask(&sqe, sizeof(cce::runtime::rtStarsCommonSqe_t), stream_, &cfg);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, cache_last_task_opinfo_coverage_apidecorator)
{
    rtError_t error;
    ApiImpl* apiImpl = new ApiImpl();
    ApiDecorator api(apiImpl);
    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::CacheLastTaskOpInfo).stubs().will(returnValue(RT_ERROR_NONE));
    error = api.CacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(CloudV2ApiTest, cache_last_task_opinfo_coverage_apierrordecorator)
{
    rtError_t error;
    ApiImpl* apiImpl = new ApiImpl();
    ApiErrorDecorator api(apiImpl);
    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    error = api.CacheLastTaskOpInfo(nullptr, infoSize);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    char rawInfo1[] = "";
    error = api.CacheLastTaskOpInfo(rawInfo1, 0U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = api.CacheLastTaskOpInfo(rawInfo, 65537U);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::CacheLastTaskOpInfo).stubs().will(returnValue(RT_ERROR_NONE));
    error = api.CacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    GlobalMockObject::verify();
    delete apiImpl;
}

TEST_F(CloudV2ApiTest, cache_last_task_opinfo_coverage_apiprofiledecorator)
{
    rtError_t error;
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileDecorator api(&impl, &profiler);
    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CacheLastTaskOpInfo).stubs().will(returnValue(RT_ERROR_NONE));

    error = api.CacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, cache_last_task_opinfo_coverage_apiprofilelogdecorator)
{
    rtError_t error;
    ApiImpl impl;
    Profiler profiler(nullptr);
    ApiProfileLogDecorator api(&impl, &profiler);
    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CacheLastTaskOpInfo).stubs().will(returnValue(RT_ERROR_NONE));

    error = api.CacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtCacheLastTaskOpInfo_success)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtStreamAttrValue_t setvalue;
    rtStreamAttrValue_t stmModeRet;

    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    setvalue = {0};
    setvalue.cacheOpInfoSwitch = 1;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_CACHE_OP_INFO, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    Stream* captureStream = exeStream->GetCaptureStream();
    MOCKER_CPP(&StreamSqCqManage::GetStreamById)
        .stubs()
        .with(mockcpp::any(), outBoundP(&captureStream), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    error = rtCacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    stmModeRet = {0};
    error = rtsStreamGetAttribute(stream, RT_STREAM_ATTR_CACHE_OP_INFO, &stmModeRet);
    EXPECT_EQ(stmModeRet.cacheOpInfoSwitch, 1);

    const size_t totalSize = sizeof(MsprofShapeInfo) + sizeof(MsprofShapeHeader) + infoSize;
    auto rawMemPtr = std::make_unique<uint8_t[]>(totalSize);
    MsprofShapeInfo* shapeInfo = RtPtrToPtr<MsprofShapeInfo*, uint8_t*>(rawMemPtr.get());
    shapeInfo->dataLen = 0U;
    Model* mdl = captureStream->Model_();
    CaptureModel* captureMdl = dynamic_cast<CaptureModel*>(mdl);
    captureMdl->SetShapeInfo(captureStream, 0U, rawMemPtr.get(), totalSize);

    size_t infoSizeGet = 0;
    void* infoPtr = captureMdl->GetShapeInfo(captureStream->Id_(), 0U, infoSizeGet);
    EXPECT_EQ(infoSizeGet, totalSize);

    int cmpRet = memcmp(infoPtr, (void*)rawMemPtr.get(), totalSize);
    EXPECT_EQ(cmpRet, 0);

    captureMdl->ReportShapeInfoForProfiling();

    error = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    captureMdl->ClearShapeInfo(captureStream->Id_(), 0U);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtCacheLastTaskOpInfo_switch_off)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;

    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    Stream* captureStream = exeStream->GetCaptureStream();
    MOCKER_CPP(&StreamSqCqManage::GetStreamById)
        .stubs()
        .with(mockcpp::any(), outBoundP(&captureStream), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    error = rtCacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtCacheLastTaskOpInfo_memcpy_error)
{
    rtError_t error;
    rtStream_t stream;
    rtModel_t model;
    rtStreamAttrValue_t setvalue;
    rtStreamAttrValue_t stmModeRet;

    char rawInfo[] = "test_op_info_data";
    size_t infoSize = sizeof(rawInfo);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    setvalue = {0};
    setvalue.cacheOpInfoSwitch = 1;
    error = rtsStreamSetAttribute(stream, RT_STREAM_ATTR_CACHE_OP_INFO, &setvalue);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    Stream* captureStream = exeStream->GetCaptureStream();
    MOCKER_CPP(&StreamSqCqManage::GetStreamById)
        .stubs()
        .with(mockcpp::any(), outBoundP(&captureStream), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));

    MOCKER(memcpy_s).stubs().will(returnValue((int)1));

    error = rtCacheLastTaskOpInfo(rawInfo, infoSize);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtStreamEndCapture(stream, &model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, set_stream_cache_opinfo_switch_coverage_apierrordecorator)
{
    rtError_t error;
    rtStream_t stream;

    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    uint32_t cacheOpInfoSwitch = 1;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.SetStreamCacheOpInfoSwitch(nullptr, cacheOpInfoSwitch);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    const uint32_t invalidCacheOpInfoSwitch = 3;
    error = api.SetStreamCacheOpInfoSwitch(exeStream, invalidCacheOpInfoSwitch);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtHostMemMapCapabilities_01)
{
    rtError_t error;
    rtHacType hacType = RT_HAC_TYPE_STARS;
    rtHostMemMapCapability capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;

    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_AICPU;
    capabilities = RT_HOST_MEM_MAP_SUPPORTED;
    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_AIC;
    capabilities = RT_HOST_MEM_MAP_SUPPORTED;
    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_AIV;
    capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;
    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_PCIEDMA;
    capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;
    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_RDMA;
    capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;
    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_SDMA;
    capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;
    error = rtHostMemMapCapabilities(1, hacType, &capabilities);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    hacType = RT_HAC_TYPE_DVPP;
    capabilities = RT_HOST_MEM_MAP_NOT_SUPPORTED;
    MOCKER(halHostRegisterCapabilities).stubs().will(returnValue(DRV_ERROR_INVALID_DEVICE));
    error = rtHostMemMapCapabilities(3, hacType, &capabilities);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_DEVICEID);
}

TEST_F(CloudV2ApiTest, rtHostMemMapCapabilities_02)
{
    rtError_t error;
    ApiImplHostMemory impl;
    ApiHostMemory* const api = &impl;
    uint32_t deviceId = 0;
    rtHacType hacType = RT_HAC_TYPE_STARS;
    rtHostMemMapCapability capabilities;
    MOCKER_CPP_VIRTUAL(impl, &ApiImplHostMemory::HostMemMapCapabilities).stubs().will(returnValue(RT_ERROR_NONE));
    error = api->HostMemMapCapabilities(deviceId, hacType, &capabilities);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, rtHostMemMapCapabilities_03)
{
    rtError_t error;
    rtHacType hacType = RT_HAC_TYPE_STARS;
    rtHostMemMapCapability capabilities;

    MOCKER(halHostRegisterCapabilities).stubs().will(returnValue(DRV_ERROR_INVALID_VALUE));

    error = rtHostMemMapCapabilities(0, hacType, &capabilities);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest, get_stream_cache_opinfo_switch_coverage_apierrordecorator)
{
    rtError_t error;
    rtStream_t stream;

    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    uint32_t cacheOpInfoSwitch = 1;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = api.GetStreamCacheOpInfoSwitch(nullptr, &cacheOpInfoSwitch);
    EXPECT_EQ(error, RT_ERROR_NONE);

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = api.GetStreamCacheOpInfoSwitch(exeStream, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, ModelTaskEnableDecoratorForwardsTaskAndErrors)
{
    ApiImpl impl;
    ApiDecorator api(&impl);
    TaskInfo task{};
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::ModelTaskEnable)
        .expects(exactly(3))
        .with(eq(static_cast<rtTask_t>(&task)))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE))
        .then(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));
    EXPECT_EQ(api.ModelTaskEnable(&task), RT_ERROR_NONE);
    EXPECT_EQ(api.ModelTaskEnable(&task), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(api.ModelTaskEnable(&task), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(CloudV2ApiTest, set_stream_cache_opinfo_switch_coverage_apidecorator)
{
    rtError_t error;
    rtStream_t stream;

    ApiImpl impl;
    ApiDecorator api(&impl);
    uint32_t cacheOpInfoSwitch = 1;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::SetStreamCacheOpInfoSwitch).stubs().will(returnValue(RT_ERROR_NONE));

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = api.SetStreamCacheOpInfoSwitch(exeStream, cacheOpInfoSwitch);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, get_stream_cache_opinfo_switch_coverage_apidecorator)
{
    rtError_t error;
    rtStream_t stream;

    ApiImpl impl;
    ApiDecorator api(&impl);
    uint32_t cacheOpInfoSwitch = 1;

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::GetStreamCacheOpInfoSwitch).stubs().will(returnValue(RT_ERROR_NONE));

    Stream* const exeStream = rt_ut::UnwrapOrNull<Stream>(stream);
    error = api.GetStreamCacheOpInfoSwitch(exeStream, &cacheOpInfoSwitch);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, check_get_soc_spec)
{
    rtError_t error;

    int32_t rtn = 0U;

    MOCKER_CPP(&rtGetSocVersion).stubs().will(returnValue(ACL_RT_SUCCESS));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).stubs().will(returnValue(rtn));

    char npuArch[32];
    error = rtGetSocSpec("Version", "NpuArch", npuArch, 32);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
}

TEST_F(CloudV2ApiTest, check_get_soc_spec_no_platform_info)
{
    rtError_t error;

    int32_t rtn = RT_ERROR_NOT_FOUND;

    MOCKER_CPP(&rtGetSocVersion).stubs().will(returnValue(ACL_RT_SUCCESS));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).stubs().will(returnValue(rtn));

    char npuArch[32];
    error = rtGetSocSpec("Version", "NpuArch", npuArch, 64);
    EXPECT_EQ(error, rtn);
}

TEST_F(CloudV2ApiTest, check_get_soc_spec_error_return)
{
    rtError_t error;

    int32_t rtn = 0x1U;

    MOCKER_CPP(&rtGetSocVersion).stubs().will(returnValue(ACL_RT_SUCCESS));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).stubs().will(returnValue(rtn));

    char npuArch[32];
    error = rtGetSocSpec("Version", "NpuArch", npuArch, 64);
    EXPECT_EQ(error, rtn);
}

TEST_F(CloudV2ApiTest, check_get_soc_spec_exceed_limit)
{
    rtError_t error;

    int32_t rtn = 0U;

    MOCKER_CPP(&rtGetSocVersion).stubs().will(returnValue(ACL_RT_SUCCESS));
    MOCKER_CPP(&PlatformManagerV2::GetSocSpec).stubs().will(returnValue(rtn));

    char npuArch[32];
    error = rtGetSocSpec("Version", "NpuArch", npuArch, 0);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(CloudV2ApiTest, rtsModelExecuteTest)
{
    rtError_t error;
    rtModel_t model;

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtsModelExecute(model, -1);
    EXPECT_EQ(error, ACL_ERROR_RT_MODEL_EXECUTE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, apiImpl_stream_clear)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_AICPU_SINGLE_TIMEOUT);

    error = rtStreamCreateWithFlags(&stream, 0, RT_STREAM_CP_PROCESS_USE);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    error = rtStreamClear(stream, RT_STREAM_STOP);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2ApiTest, apiImpl_notify_reset)
{
    rtNotify_t notify;
    rtError_t error;
    int32_t device_id = 0;
    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    int32_t version = device->GetTschVersion();
    device->SetTschVersion(TS_VERSION_AICPU_SINGLE_TIMEOUT);

    error = rtNotifyCreate(device_id, &notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyReset(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSynchronize(0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtNotifyDestroy(notify);
    EXPECT_EQ(error, RT_ERROR_NONE);
    device->SetTschVersion(version);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2ApiTest, apiImpl_model_abort)
{
    rtError_t error;
    Model* model = NULL;
    ApiImpl apiImpl;

    Device* device = ((Runtime*)Runtime::Instance())->DeviceRetain(0, 0);
    error = apiImpl.ModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = apiImpl.ModelAbort(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    error = apiImpl.ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ((Runtime*)Runtime::Instance())->DeviceRelease(device);
}

TEST_F(CloudV2ApiTest, apiImpl_aicpu_model_destroy)
{
    rtError_t error;
    Model* model = NULL;
    int32_t devId;
    Context* ctx;
    uint32_t flag = 1;
    uint64_t addr = 0x1000;
    uint32_t streamId;
    uint32_t taskId;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*>* refObject = NULL;
    refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    ctx = refObject->GetVal();
    error = ctx->ModelCreate(&model);
    EXPECT_EQ(error, RT_ERROR_NONE);
    MOCKER_CPP(&Model::NeedLoadAicpuModelTask).stubs().will(returnValue(true));
    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(CloudV2ApiTest, apiImpl_context_debugUnRegister_succ)
{
    rtError_t error;
    Model* model = NULL;
    int32_t devId;
    Context* ctx;
    uint32_t flag = 1;
    uint64_t addr = 0x1000;
    uint32_t streamId;
    uint32_t taskId;

    error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*>* refObject = NULL;
    refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    ctx = refObject->GetVal();

    error = ctx->ModelCreate(&model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ModelDebugRegister(model, flag, &addr, &streamId, &taskId, ctx->DefaultStream_());
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ModelDebugUnRegister(model, ctx->DefaultStream_());
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = ctx->ModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(CloudV2ApiTest, apiImpl_datadump_loadinfo)
{
    rtModel_t model, m;
    int32_t devId;
    rtStream_t stream;
    rtDevBinary_t devBin;
    void* binHandle_;
    char function_;
    uint32_t binary_[32];
    devBin.magic = RT_DEV_BINARY_MAGIC_ELF;
    devBin.version = 2;
    devBin.data = (void*)elf_o;
    devBin.length = elf_o_len;
    uint32_t datdumpinfo[32];

    rtError_t error = rtGetDevice(&devId);
    EXPECT_EQ(error, RT_ERROR_NONE);

    RefObject<Context*>* refObject = NULL;
    refObject = (RefObject<Context*>*)((Runtime*)Runtime::Instance())->PrimaryContextRetain(devId);
    Context* ctx = refObject->GetVal();

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryRegister(&devBin, &binHandle_);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtBinaryRegisterToFastMemory(binHandle_);

    error = rtFunctionRegister(binHandle_, &function_, "foo", NULL, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDatadumpInfoLoad(datdumpinfo, sizeof(datdumpinfo));
    EXPECT_EQ(error, RT_ERROR_NONE);

    // input output tilingaddr tilingdata hostdata
    std::vector<uint64_t> arg(10, 0x1234567890);
    rtArgsEx_t argsInfo = {};
    argsInfo.args = arg.data();
    argsInfo.argsSize = 10 * sizeof(arg[0]);
    argsInfo.tilingAddrOffset = 16U;
    argsInfo.tilingDataOffset = 24U;
    argsInfo.hasTiling = true;
    rtHostInputInfo_t hostInputInfo = {};
    hostInputInfo.addrOffset = 0U;
    hostInputInfo.dataOffset = 32U;
    argsInfo.hostInputInfoNum = 1U;
    argsInfo.hostInputInfoPtr = &hostInputInfo;

    error = rtStreamBeginCapture(stream, RT_STREAM_CAPTURE_MODE_GLOBAL);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtKernelLaunchWithFlag(&function_, 1, &argsInfo, NULL, stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamEndCapture(stream, &m);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtDevBinaryUnRegister(binHandle_);
    error = rtModelDestroy(m);
    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    (void)((Runtime*)Runtime::Instance())->PrimaryContextRelease(devId);
}

TEST_F(CloudV2ApiTest, apiImpl_get_cq_id)
{
    rtStream_t stream;
    rtError_t error = RT_ERROR_NONE;
    uint32_t cqid;
    uint32_t logicCqid;
    error = rtStreamGetCqid(nullptr, &cqid, &logicCqid);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(CloudV2ApiTest, model_switch_stream_ex)
{
    rtError_t error;
    rtModel_t model;
    rtStream_t streamA;
    rtStream_t streamB;
    rtStream_t streamC;
    rtStream_t exeStream;
    int64_t dev_val, dev_val_target;

    int64_t* devMem = &dev_val;
    int64_t* devMem_target = &dev_val_target;

    error = rtStreamCreateWithFlags(&streamA, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreateWithFlags(&streamB, 0, RT_STREAM_PERSISTENT);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&exeStream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelCreate(&model, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSwitchEx((void*)devMem, RT_EQUAL, (void*)devMem_target, streamB, streamA, RT_SWITCH_INT64);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    error = rtModelBindStream(model, streamB, 1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSwitchEx((void*)devMem, RT_EQUAL, (void*)devMem_target, streamB, streamA, RT_SWITCH_INT64);
    EXPECT_EQ(error, ACL_ERROR_RT_STREAM_MODEL);

    // Main Stream
    error = rtModelBindStream(model, streamA, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamSwitchEx((void*)devMem, RT_EQUAL, (void*)devMem_target, streamB, streamA, RT_SWITCH_INT64);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamA);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelUnbindStream(model, streamB);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtModelDestroy(model);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(streamA);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(streamB);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamDestroy(exeStream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2ApiTest, rtMemcpyAsync_convert_mapped_addr_host_to_device)
{
    rtError_t error;
    void* hostPtr = reinterpret_cast<void*>(0x10000000);
    void* devPtr;
    size_t size = 64;
    rtStream_t stream;

    Runtime* rtInstance = (Runtime*)Runtime::Instance();

    error = rtMalloc(&devPtr, size, RT_MEMORY_HBM, DEFAULT_MODULEID);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtStreamCreate(&stream, 0);
    EXPECT_EQ(error, RT_ERROR_NONE);

    g_isAddrFlatDevice = true;

    MOCKER(&halMemHostGetDevPointer).stubs().will(invoke(halMemHostGetDevPointer_success_stub));

    MOCKER(drvMemGetAttribute).stubs().will(invoke(drvMemGetAttribute_stub));

    error = rtMemcpyAsync(devPtr, size, hostPtr, size, RT_MEMCPY_HOST_TO_DEVICE, stream);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtStreamSynchronize(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    g_isAddrFlatDevice = false;

    error = rtStreamDestroy(stream);
    EXPECT_EQ(error, RT_ERROR_NONE);

    error = rtFree(devPtr);
    EXPECT_EQ(error, RT_ERROR_NONE);

    GlobalMockObject::verify();
}

TEST_F(CloudV2ApiTest, rtHostMemMapCapabilities_feature_not_support)
{
    rtError_t error;
    ApiImplHostMemory impl;
    ApiHostMemory* const api = &impl;
    uint32_t deviceId = 0;
    rtHacType hacType = RT_HAC_TYPE_STARS;
    rtHostMemMapCapability capabilities;

    MOCKER_CPP_VIRTUAL(impl, &ApiImplHostMemory::HostMemMapCapabilities)
        .stubs()
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    error = api->HostMemMapCapabilities(deviceId, hacType, &capabilities);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);
}

namespace {
uint32_t g_syncRecordDevice = UINT32_MAX;
halResourceIdInputInfo g_syncRecordInput = {};
halResourceConfigInfo g_syncRecordConfig = {};

drvError_t CaptureSyncNotifyRecord(uint32_t deviceId, halResourceIdInputInfo* input, halResourceConfigInfo* config)
{
    g_syncRecordDevice = deviceId;
    g_syncRecordInput = *input;
    g_syncRecordConfig = *config;
    return DRV_ERROR_NONE;
}
} // namespace

TEST_F(CloudV2ApiTest, DirectNotifyRecord_WithoutCurrentContext)
{
    rtNotify_t handle = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &handle), ACL_RT_SUCCESS);
    Notify* const notify = reinterpret_cast<Notify*>(static_cast<rtInnerObject*>(handle)->object);
    const uint32_t deviceId = notify->GetDeviceId();
    const uint32_t tsId = notify->GetTsId();
    const uint32_t notifyId = notify->GetNotifyId();
    MOCKER(halResourceConfig).expects(once()).will(invoke(CaptureSyncNotifyRecord));
    MOCKER_CPP(&Notify::Record).expects(never());

    rtError_t result = ACL_ERROR_RT_INTERNAL_ERROR;
    std::thread worker([&]() {
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
        result = rtDirectNotifyRecord(handle);
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
    });
    worker.join();
    EXPECT_EQ(result, ACL_RT_SUCCESS);
    EXPECT_EQ(g_syncRecordDevice, deviceId);
    EXPECT_EQ(g_syncRecordInput.type, DRV_NOTIFY_ID);
    EXPECT_EQ(g_syncRecordInput.tsId, tsId);
    EXPECT_EQ(g_syncRecordInput.resourceId, notifyId);
    EXPECT_EQ(g_syncRecordInput.res[1], 0U);
    EXPECT_EQ(g_syncRecordConfig.prop, DRV_ID_RECORD);
    EXPECT_EQ(g_syncRecordConfig.value[0], 1U);
    EXPECT_EQ(rtNotifyDestroy(handle), ACL_RT_SUCCESS);
}

TEST_F(CloudV2ApiTest, DirectNotifyRecord_RejectsNullAndCounterNotify)
{
    MOCKER(halResourceConfig).expects(never());
    EXPECT_EQ(rtDirectNotifyRecord(nullptr), ACL_ERROR_RT_PARAM_INVALID);
    rtInnerObject counterHandle = {};
    counterHandle.magic.store(RT_CNTNOTIFY_MAGIC, std::memory_order_release);
    EXPECT_EQ(rtDirectNotifyRecord(static_cast<void*>(&counterHandle)), ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(CloudV2ApiTest, DirectNotifyRecord_DriverErrors)
{
    rtNotify_t handle = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &handle), ACL_RT_SUCCESS);
    MOCKER(halResourceConfig)
        .expects(exactly(2))
        .will(returnValue(DRV_ERROR_NOT_SUPPORT))
        .then(returnValue(DRV_ERROR_INVALID_VALUE));
    EXPECT_EQ(rtDirectNotifyRecord(handle), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtDirectNotifyRecord(handle), ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(rtNotifyDestroy(handle), ACL_RT_SUCCESS);
}

TEST_F(CloudV2ApiTest, DirectNotifyRecord_ProfilingUsesNotifyDevice)
{
    rtNotify_t handle = nullptr;
    ASSERT_EQ(rtNotifyCreate(0, &handle), ACL_RT_SUCCESS);
    Notify* const notify = reinterpret_cast<Notify*>(static_cast<rtInnerObject*>(handle)->object);
    ApiImpl impl;
    Profiler profiler(&impl);
    profiler.SetApiProfEnable(true);
    ApiProfileDecorator api(&impl, &profiler);
    MOCKER(halResourceConfig).expects(once()).will(invoke(CaptureSyncNotifyRecord));
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::ContextGetCurrent).expects(never());
    rtError_t result = RT_ERROR_INVALID_VALUE;
    std::thread worker([&]() {
        EXPECT_EQ(Runtime::Instance()->CurrentContext(), nullptr);
        result = api.DirectNotifyRecord(notify);
    });
    worker.join();
    EXPECT_EQ(result, RT_ERROR_NONE);
    EXPECT_EQ(g_syncRecordDevice, notify->GetDeviceId());
    EXPECT_EQ(rtNotifyDestroy(handle), ACL_RT_SUCCESS);
}
