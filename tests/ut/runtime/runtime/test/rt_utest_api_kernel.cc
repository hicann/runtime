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
#include "acl_base_rt.h"
#define private public
#include "config.h"
#include "runtime.hpp"
#include "kernel.h"
#include "rt_error_codes.h"
#include "api_impl.hpp"
#include "api_impl_kernel_func.hpp"
#include "api_decorator.hpp"
#include "api_error.hpp"
#include "api_profile_log_decorator.hpp"
#include "api_profile_decorator.hpp"
#include "dev.h"
#include "profiler.hpp"
#include "binary_loader.hpp"
#include "thread_local_container.hpp"
#include "inner_kernel.h"
#include "base_david.hpp"
#include "elf.hpp"
#include "rt_unwrap.h"
#include "runtime/rt_inner_task.h"
#include "common/rt_utest_context_reset_helper.hpp"
#undef private
#include "api_handle_guard.h"

using namespace testing;
using namespace cce::runtime;

void ClearLastDlogRecordLine();
bool DlogRecordContains(const std::string& keyword);

namespace {
void ResetKernelApiTestDevice()
{
    if (ut::IsPrimaryDeviceActive()) {
        // Context setup can still have an event-destroy task awaiting its completion.
        ut::ClearCurrentContextStatusForReset();
        EXPECT_EQ(rtDeviceResetForce(0), ACL_RT_SUCCESS);
    }
}
} // namespace

class ApiKernelTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "ApiKernelTest test start start. " << std::endl; }

    static void TearDownTestCase() { std::cout << "ApiKernelTest test start end. " << std::endl; }

    virtual void SetUp() { (void)rtSetDevice(0); }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        ResetKernelApiTestDevice();
    }
};

namespace {
void MockApiKernelFuncInstance(ApiKernelFunc* const apiKernelFunc)
{
    MOCKER(ApiKernelFunc::Instance).stubs().will(returnValue(apiKernelFunc));
}

Kernel* CreateTestKernelForCheckArgs(
    rtKernelAttrType attrType, KernelRegisterType regType, bool hasParamSummary, size_t paramCount = 0)
{
    ElfProgram* program = new ElfProgram(attrType);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testKernel", tilingKey, program, attrType, 2048, 1024, 0, 0, 0);
    kernel->SetKernelRegisterType(regType);
    kernel->SetHasParamSummary(hasParamSummary);
    if (paramCount > 0) {
        kernel->SetParamCount(paramCount);
    }
    return kernel;
}

void DestroyTestKernel(Kernel* kernel)
{
    if (kernel != nullptr) {
        Program* program = kernel->Program_();
        delete kernel;
        if (program != nullptr) {
            delete program;
        }
    }
}

void InitBatchAttr(rtMemcpyBatchAttr& attr)
{
    attr = {};
    attr.dstLoc.type = RT_MEMORY_LOC_DEVICE;
    attr.dstLoc.id = 0U;
    attr.srcLoc.type = RT_MEMORY_LOC_HOST;
    attr.srcLoc.id = 0U;
}

void InitPtrAttr(rtPtrAttributes_t& attr, rtMemLocationType type)
{
    attr = {};
    attr.location.type = type;
    attr.location.id = 0U;
}
} // namespace

TEST_F(ApiKernelTest, CheckArgsRequiresCompleteHostAddressFields)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    uint64_t buffer[3] = {};
    rtHostInputInfo_t input{0U, 0U};
    rtArgsEx_t args{};
    args.args = buffer;
    args.hostInputInfoNum = 1U;
    args.hostInputInfoPtr = &input;
    for (uint32_t size = 1U; size < sizeof(uint64_t); ++size) {
        args.argsSize = size;
        EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_INVALID_VALUE) << size;
    }
    args.argsSize = sizeof(buffer);
    input.dataOffset = sizeof(buffer) - 1U;
    for (uint32_t offset = 16U; offset < sizeof(buffer); ++offset) {
        input.addrOffset = offset;
        EXPECT_EQ(api.CheckArgs(&args), offset == 16U ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE) << offset;
    }
    input.addrOffset = UINT32_MAX;
    EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_INVALID_VALUE);
    args.isNoNeedH2DCopy = 1U;
    EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_NONE);
    EXPECT_EQ(buffer[0], 0U);
    EXPECT_EQ(buffer[2], 0U);
}

TEST_F(ApiKernelTest, CheckArgsRequiresCompleteTilingAddressField)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    uint64_t buffer[3] = {};
    rtArgsEx_t args{};
    args.args = buffer;
    args.hasTiling = 1U;
    for (uint32_t size = 1U; size < sizeof(uint64_t); ++size) {
        args.argsSize = size;
        EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_INVALID_VALUE) << size;
    }
    args.argsSize = sizeof(buffer);
    args.tilingDataOffset = sizeof(buffer) - 1U;
    for (uint32_t offset = 16U; offset < sizeof(buffer); ++offset) {
        args.tilingAddrOffset = offset;
        EXPECT_EQ(api.CheckArgs(&args), offset == 16U ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE) << offset;
    }
    args.tilingAddrOffset = UINT32_MAX;
    EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_INVALID_VALUE);
    args.isNoNeedH2DCopy = 1U;
    EXPECT_EQ(api.CheckArgs(&args), RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, CpuLaunchChecksBothAddressFieldArraysBeforeForwarding)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    MOCKER_CPP_VIRTUAL(impl, &ApiImpl::CpuKernelLaunchExWithArgs).stubs().will(returnValue(RT_ERROR_NONE));
    uint64_t buffer[3] = {};
    rtHostInputInfo_t inputs[2] = {{0U, 0U}, {23U, 0U}};
    rtAicpuArgsEx_t args{};
    args.args = buffer;
    args.argsSize = sizeof(buffer);
    args.hostInputInfoNum = 2U;
    args.hostInputInfoPtr = inputs;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_INVALID_VALUE);
    args.hostInputInfoPtr = nullptr;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_INVALID_VALUE);
    args.hostInputInfoPtr = inputs;
    args.hostInputInfoNum = 0U;
    args.kernelOffsetInfoNum = 2U;
    args.kernelOffsetInfoPtr = inputs;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_INVALID_VALUE);
    inputs[1] = {16U, 23U};
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_NONE);
    // dataOffset is an address value to store, not an eight-byte address field.
    inputs[1].dataOffset = UINT32_MAX;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_NONE);
    args.kernelOffsetInfoPtr = nullptr;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_INVALID_VALUE);
    args.isNoNeedH2DCopy = true;
    EXPECT_EQ(api.CpuKernelLaunchExWithArgs("address_field_test", 1U, &args, nullptr, 0U, 2U), RT_ERROR_NONE);
    EXPECT_EQ(buffer[0], 0U);
    EXPECT_EQ(buffer[2], 0U);
}

TEST_F(ApiKernelTest, TypedCpuArgsChecksKernelAddressFieldArray)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    uint64_t buffer[3] = {};
    rtHostInputInfo_t input{23U, 0U};
    rtCpuKernelArgs_t cpu{};
    cpu.baseArgs.args = buffer;
    cpu.baseArgs.argsSize = sizeof(buffer);
    cpu.baseArgs.kernelOffsetInfoNum = 1U;
    cpu.baseArgs.kernelOffsetInfoPtr = &input;
    RtArgsWithType typed{};
    typed.type = RT_ARGS_CPU_EX;
    typed.args.cpuArgsInfo = &cpu;
    EXPECT_EQ(api.CheckArgsWithType(nullptr, &typed), RT_ERROR_INVALID_VALUE);
    input = {16U, 23U};
    EXPECT_EQ(api.CheckArgsWithType(nullptr, &typed), RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, SimtHostArgsRequiresCompleteAddressFields)
{
    ApiImpl impl;
    ApiErrorDecorator api(&impl);
    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICORE, RT_KERNEL_REG_TYPE_NON_CPU, true, 1U);
    kernel->SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    uint64_t buffer[3] = {};
    rtPlaceHolderInfo_t placeholder{16U, 23U};
    SimtArgsHost simt{};
    simt.gridDim = {1U, 1U, 1U};
    simt.blockDim = {1U, 1U, 1U};
    simt.hostArgs = buffer;
    simt.argsSize = sizeof(buffer);
    simt.placeHolderArray = &placeholder;
    simt.placeHolderNum = 1U;
    RtArgsWithType typed{};
    typed.type = RT_SIMT_ARGS_HOST;
    typed.args.simtArgsHost = &simt;
    for (uint32_t offset = 16U; offset < sizeof(buffer); ++offset) {
        placeholder.addrOffset = offset;
        EXPECT_EQ(api.CheckArgsWithType(kernel, &typed), offset == 16U ? RT_ERROR_NONE : RT_ERROR_INVALID_VALUE);
    }
    DestroyTestKernel(kernel);
}

TEST_F(ApiKernelTest, TestRtsBinaryLoadFromFileSuccess)
{
    Program* prog = new PlainProgram();
    MOCKER_CPP(&BinaryLoader::Load).stubs().with(outBoundP(&prog, sizeof(Program*))).will(returnValue(RT_ERROR_NONE));
    char* path = "test_path";
    rtLoadBinaryConfig_t cfg;
    void* handle;
    rtError_t error = rtsBinaryLoadFromFile(path, &cfg, &handle);

    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsBinaryLoadFromDataSuccess)
{
    Program* prog = new PlainProgram();
    MOCKER_CPP(&BinaryLoader::Load).stubs().with(outBoundP(&prog, sizeof(Program*))).will(returnValue(RT_ERROR_NONE));
    uint32_t tmp;
    rtLoadBinaryConfig_t cfg;
    void* handle;
    rtError_t error = rtsBinaryLoadFromData(static_cast<void*>(&tmp), 1024, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsBinaryUnloadSuccess)
{
    ApiImpl apiImpl;
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::BinaryUnLoad).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram program;
    Program* programBase = &program;
    rtBinHandle handle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    rtError_t error = rtsBinaryUnload(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestFuncGetAddr)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    void* func1;
    void* func2;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FuncGetAddr)
        .expects(once())
        .with(eq(static_cast<const Kernel*>(&kernel)), eq(&func1), eq(&func2))
        .will(returnValue(RT_ERROR_NONE));
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtsFuncGetAddr(funcHandle, &func1, &func2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsFuncGetByEntrySuccess)
{
    ApiImpl apiImpl;
    Kernel* kernel = new Kernel("testKernelName", 0, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::BinaryGetFunctionByEntry)
        .stubs()
        .with(mockcpp::any(), mockcpp::any(), outBoundP(&kernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));
    ElfProgram program;
    Program* programBase = &program;
    rtBinHandle binHandle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    void* handle;
    rtError_t error = rtsFuncGetByEntry(binHandle, 1024, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtBinaryGetFunctionCount)
{
    ApiImpl apiImpl;
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::BinaryGetFunctionCount).stubs().will(returnValue(RT_ERROR_NONE));
    ElfProgram program;
    Program* programBase = &program;
    rtBinHandle binHandle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    uint32_t count = 0;
    rtError_t error = rtBinaryGetFunctionCount(binHandle, &count);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsRegKernelLaunchFillFuncFailed)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t preChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);

    rtBinHandle binHandle;
    rtKernelLaunchFillFunc callback;
    rtError_t error = rtsRegKernelLaunchFillFunc("testSymbol", callback);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtInstance->SetChipType(preChipType);
    GlobalContainer::SetRtChipType(preChipType);
}

TEST_F(ApiKernelTest, TestRtsUnRegKernelLaunchFillFuncFailed)
{
    Runtime* rtInstance = Runtime::Instance();
    rtChipType_t preChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_ADC);
    GlobalContainer::SetRtChipType(CHIP_ADC);

    rtBinHandle binHandle;
    rtKernelLaunchFillFunc callback;
    rtError_t error = rtsUnRegKernelLaunchFillFunc("testSymbol");
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    rtInstance->SetChipType(preChipType);
    GlobalContainer::SetRtChipType(preChipType);
}

TEST_F(ApiKernelTest, TestRtsGetNonCacheAddrOffset)
{
    ApiImpl apiImpl;
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetL2CacheOffset).stubs().will(returnValue(RT_ERROR_NONE));

    uint64_t offset;
    rtError_t error = rtsGetNonCacheAddrOffset(0, &offset);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestFuncGetName)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    char_t name[128];
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FuncGetName)
        .expects(once())
        .with(eq(static_cast<const Kernel*>(&kernel)), eq(128U), eq(static_cast<char_t*>(name)))
        .will(returnValue(RT_ERROR_NONE));
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtsFuncGetName(funcHandle, 128, name);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestFuncGetNameFail)
{
    ApiImplKernelFunc apiImpl;
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    MOCKER(memcpy_s).stubs().will(returnValue(1));
    char_t name[128];
    rtError_t error = apiImpl.FuncGetName(&kernel, 128, name);
    EXPECT_EQ(error, RT_ERROR_SEC_HANDLE);
}

TEST_F(ApiKernelTest, TestFuncGetNameMaxLenFail)
{
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    char_t name[128];
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtsFuncGetName(funcHandle, 1, name);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestCpuKernelLaunch)
{
    rtError_t error = rtsLaunchCpuKernel(nullptr, 1, nullptr, nullptr, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRegisterCpuFunc)
{
    PlainProgram prog;
    Program* programBase = &prog;
    rtBinHandle binHandle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    rtFuncHandle funcHandle = nullptr;
    rtError_t error = rtsRegisterCpuFunc(binHandle, "RunCpuKernel", "Abs", &funcHandle);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    EXPECT_EQ(nullptr, funcHandle);

    prog.SetKernelRegType(RT_KERNEL_REG_TYPE_CPU);
    funcHandle = nullptr;
    error = rtsRegisterCpuFunc(binHandle, "RunCpuKernel", "Abs", &funcHandle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(true, funcHandle != nullptr);

    MOCKER_CPP(&Program::StoreKernelLiteralNameToDevice).stubs().will(returnValue(ACL_ERROR_RT_DEVICE_MEM_ERROR));
    funcHandle = nullptr;
    error = rtsRegisterCpuFunc(binHandle, "RunCpuKernel", "Add", &funcHandle);
    EXPECT_EQ(error, ACL_ERROR_RT_DEVICE_MEM_ERROR);
    EXPECT_EQ(nullptr, funcHandle);
}

TEST_F(ApiKernelTest, TestRtsLaunchKernelWithDevArgs)
{
    rtError_t error = rtsLaunchKernelWithDevArgs(nullptr, 1, nullptr, nullptr, nullptr, 0U, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

class ApiImplKernelTest : public testing::Test {
protected:
    static void SetUpTestCase() { std::cout << "ApiImplKernelTest test start start. " << std::endl; }

    static void TearDownTestCase() { std::cout << "ApiImplKernelTest test start end. " << std::endl; }

    virtual void SetUp() { (void)rtSetDevice(0); }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        ResetKernelApiTestDevice();
    }
};

TEST_F(ApiImplKernelTest, TestBinaryLoadFromFileFailed)
{
    ApiImpl apiImpl;
    MOCKER_CPP(&BinaryLoader::Load).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    char* path = "test_path";
    rtLoadBinaryConfig_t cfg;
    Program* handle;
    rtError_t error = apiImpl.BinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    ApiDecorator apiDecorator(&apiImpl);
    error = apiDecorator.BinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Profiler profiler(&apiImpl);
    ApiProfileDecorator apiProfileDecorator(&apiImpl, &profiler);
    error = apiProfileDecorator.BinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplKernelTest, TestBinaryLoadFromDataFailed)
{
    ApiImpl apiImpl;
    MOCKER_CPP(&BinaryLoader::Load).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    uint32_t tmp = 0U;
    rtLoadBinaryConfig_t cfg = {};
    Program* handle = nullptr;
    ClearLastDlogRecordLine();
    rtError_t error = apiImpl.BinaryLoadFromData(static_cast<void*>(&tmp), 1024, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(handle, nullptr);
    EXPECT_TRUE(DlogRecordContains(RtFmtMsg(
        "Binary load from data failed, data=%p, length=1024, retCode=%#x.", static_cast<void*>(&tmp),
        static_cast<uint32_t>(RT_ERROR_INVALID_VALUE))));
    ClearLastDlogRecordLine();

    ApiDecorator apiDecorator(&apiImpl);
    error = apiDecorator.BinaryLoadFromData(static_cast<void*>(&tmp), 1024, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Profiler profiler(&apiImpl);
    ApiProfileDecorator apiProfileDecorator(&apiImpl, &profiler);
    error = apiProfileDecorator.BinaryLoadFromData(static_cast<void*>(&tmp), 1024, &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplKernelTest, TestFuncGetAddr)
{
    ApiImplKernelFunc apiImpl;
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    void* func1;
    void* func2;
    rtError_t error = apiImpl.FuncGetAddr(&kernel, &func1, &func2);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplKernelTest, TestFuncGetByEntry)
{
    ApiImpl apiImpl;
    ElfProgram program;
    rtFuncHandle funcHandle;
    Kernel* kernel;

    ApiDecorator apiDecorator(&apiImpl);
    auto error = apiDecorator.BinaryGetFunctionByEntry(&program, 1024, &kernel);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Profiler profiler(&apiImpl);
    ApiProfileDecorator apiProfileDecorator(&apiImpl, &profiler);
    error = apiProfileDecorator.BinaryGetFunctionByEntry(&program, 1024, &kernel);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    ApiProfileLogDecorator apiProfileLogDecorator(&apiImpl, &profiler);
    error = apiProfileLogDecorator.BinaryGetFunctionByEntry(&program, 1024, &kernel);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiImplKernelTest, TestBinaryGetFunctionCount)
{
    ApiImpl apiImpl;
    ElfProgram program;
    uint32_t count = 0;

    auto error = apiImpl.BinaryGetFunctionCount(&program, &count);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(count, 0U);

    ApiDecorator apiDecorator(&apiImpl);
    error = apiDecorator.BinaryGetFunctionCount(&program, &count);
    EXPECT_EQ(error, RT_ERROR_NONE);

    ApiErrorDecorator apiError(&apiImpl);
    error = apiError.BinaryGetFunctionCount(&program, &count);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiImplKernelTest, TestFuncGetAddrWithProgramNull)
{
    ApiImplKernelFunc apiImpl;
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    void* func1;
    void* func2;
    rtError_t error = apiImpl.FuncGetAddr(&kernel, &func1, &func2);
    EXPECT_EQ(error, RT_ERROR_PROGRAM_NULL);
}

TEST_F(ApiImplKernelTest, MemcpyBatch)
{
    ApiImpl apiImpl;
    rtError_t error;
    constexpr size_t len = 8U;
    constexpr size_t count = 1U;
    char* dsts[count];
    char* srcs[count];
    size_t sizes[count];
    for (size_t i = 0; i < count; i++) {
        dsts[i] = new (std::nothrow) char[len];
        srcs[i] = new (std::nothrow) char[len];
        sizes[i] = 1U;
    }
    size_t attrsIdxs = 0;
    size_t numAttrs = 1;
    size_t failIdx;
    rtMemcpyBatchAttr attrs = {};

    ApiDecorator apiDecorator(&apiImpl);
    error =
        apiDecorator.MemcpyBatch((void**)(dsts), (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Profiler profiler(&apiImpl);
    ApiProfileDecorator apiProfileDecorator(&apiImpl, &profiler);
    error = apiProfileDecorator.MemcpyBatch(
        (void**)(dsts), (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    ApiProfileLogDecorator apiProfileLogDecorator(&apiImpl, &profiler);
    error = apiProfileLogDecorator.MemcpyBatch(
        (void**)(dsts), (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    for (size_t i = 0; i < count; i++) {
        delete[] dsts[i];
        delete[] srcs[i];
    }
}

TEST_F(ApiImplKernelTest, MemcpyBatchAsync)
{
    ApiImpl apiImpl;
    rtError_t error;
    constexpr size_t len = 8U;
    constexpr size_t count = 1U;
    char* dsts[count];
    char* srcs[count];
    size_t sizes[count];
    size_t destMaxs[count];
    for (size_t i = 0; i < count; i++) {
        dsts[i] = new (std::nothrow) char[len];
        srcs[i] = new (std::nothrow) char[len];
        sizes[i] = 1U;
        destMaxs[i] = len;
    }
    size_t attrsIdxs = 0;
    size_t numAttrs = 1;
    size_t failIdx;
    rtMemcpyBatchAttr attrs = {};

    ApiDecorator apiDecorator(&apiImpl);
    error = apiDecorator.MemcpyBatchAsync(
        (void**)(dsts), destMaxs, (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx, nullptr);
    EXPECT_EQ(error, RT_ERROR_DRV_NOT_SUPPORT);

    MOCKER(halSupportFeature).stubs().will(returnValue(false));
    error = apiDecorator.MemcpyBatchAsync(
        (void**)(dsts), destMaxs, (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    Profiler profiler(&apiImpl);
    ApiProfileDecorator apiProfileDecorator(&apiImpl, &profiler);

    error = apiProfileDecorator.MemcpyBatchAsync(
        (void**)(dsts), destMaxs, (void**)(srcs), sizes, count, &attrs, &attrsIdxs, numAttrs, &failIdx, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    for (size_t i = 0; i < count; i++) {
        delete[] dsts[i];
        delete[] srcs[i];
    }
}

TEST_F(ApiKernelTest, TestFuncGetAttribute)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    int64_t attrValue = 0;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetAttribute)
        .expects(exactly(2))
        .will(returnValue(RT_ERROR_NONE))
        .then(returnValue(RT_ERROR_INVALID_VALUE));
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetAttribute(funcHandle, RT_FUNCTION_ATTR_KERNEL_TYPE, &attrValue);
    EXPECT_EQ(error, ACL_RT_SUCCESS);

    error = rtFunctionGetAttribute(funcHandle, RT_FUNCTION_ATTR_MAX, &attrValue);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestFunctionGetMetaInfoSize)
{
    ApiImpl apiImpl;
    ApiErrorDecorator apiErrorDecorator(&apiImpl);
    rtError_t error;
    size_t metaSize = 0;
    Kernel kernel("testKernelName", 0, nullptr, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    error = apiErrorDecorator.FunctionGetMetaInfoSize(nullptr, RT_FUNCTION_TYPE_KERNEL_TYPE, &metaSize);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    error = apiErrorDecorator.FunctionGetMetaInfoSize(&kernel, RT_FUNCTION_TYPE_KERNEL_TYPE, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

TEST_F(ApiKernelTest, TestFuncGetSchedMode)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_VECTOR);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernelName", tilingKey, &program, RT_KERNEL_ATTR_TYPE_VECTOR, 2048, 1024, 0, 0, 0);

    kernel.SetSchedMode(RT_SCHEM_MODE_NORMAL);
    int64_t attrValue = 0;
    ApiImplKernelFunc apiImpl;
    rtError_t error = apiImpl.FunctionGetAttribute(
        static_cast<rtFuncHandle>(&kernel), RT_FUNCTION_ATTR_KERNEL_SCHED_MODE, &attrValue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(attrValue, 0);

    kernel.SetSchedMode(RT_SCHEM_MODE_BATCH);
    error = apiImpl.FunctionGetAttribute(
        static_cast<rtFuncHandle>(&kernel), RT_FUNCTION_ATTR_KERNEL_SCHED_MODE, &attrValue);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(attrValue, 1);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ParamCheck)
{
    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtError_t error = rtLaunchKernelWithArgsArray(nullptr, numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ApiImplSuccess)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_NONE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchKernelWithArgsArray(funcHandle, numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ApiImplSuccessWithSymbol)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_NONE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtError_t error = rtLaunchKernelWithArgsArray(static_cast<void*>(&kernel), numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsFuncGetAddr_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    void* expectedAicAddr = &kernel;
    void* expectedAivAddr = &program;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FuncGetAddr)
        .expects(once())
        .with(
            eq(static_cast<const Kernel*>(&kernel)), outBoundP(&expectedAicAddr, sizeof(void*)),
            outBoundP(&expectedAivAddr, sizeof(void*)))
        .will(returnValue(RT_ERROR_NONE));
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    int dummySymbol = 0;
    void* aicAddr = nullptr;
    void* aivAddr = nullptr;
    rtError_t error = rtsFuncGetAddr(reinterpret_cast<const void*>(&dummySymbol), &aicAddr, &aivAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(aicAddr, expectedAicAddr);
    EXPECT_EQ(aivAddr, expectedAivAddr);
}

TEST_F(ApiKernelTest, TestRtsFuncGetAddr_ApiImplSymbolFallbackToHandle)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FuncGetAddr)
        .expects(once())
        .with(eq(static_cast<const Kernel*>(&kernel)), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_INVALID_DEVICE_FUNCTION));

    void* aicAddr = nullptr;
    void* aivAddr = nullptr;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtsFuncGetAddr(funcHandle, &aicAddr, &aivAddr);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtsFuncGetAddr_ApiImplSymbolLookupError)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FuncGetAddr).expects(never());

    int dummySymbol = 0;
    void* aicAddr = nullptr;
    void* aivAddr = nullptr;
    rtError_t error = rtsFuncGetAddr(&dummySymbol, &aicAddr, &aivAddr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtsFuncGetName_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    char_t name[128];
    int dummySymbol = 0;
    rtError_t error = rtsFuncGetName(reinterpret_cast<const void*>(&dummySymbol), 128, name);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAttribute_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program;
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    int64_t attrValue = 0;
    int dummySymbol = 0;
    rtError_t error =
        rtFunctionGetAttribute(reinterpret_cast<const void*>(&dummySymbol), RT_FUNCTION_ATTR_KERNEL_TYPE, &attrValue);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(attrValue, static_cast<int64_t>(RT_KERNEL_ATTR_TYPE_AICORE));
}

TEST_F(ApiKernelTest, TestRtFunctionGetBinary_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    rtBinHandle binHandle = nullptr;
    int dummySymbol = 0;
    rtError_t error = rtFunctionGetBinary(reinterpret_cast<const void*>(&dummySymbol), &binHandle);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(binHandle, ExportEmbeddedHandle<rtBinHandle>(&program));
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    size_t paramCount = 0;
    int dummySymbol = 0;
    rtError_t error = rtFunctionGetParamCount(reinterpret_cast<const void*>(&dummySymbol), &paramCount);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(paramCount, 3U);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);
    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[3]);
    for (size_t i = 0; i < 3; i++) {
        paramInfos[i].info.offset = static_cast<uint32_t>(i * 32);
        paramInfos[i].info.size = 32;
    }
    kernel.SetParamInfos(paramInfos);
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    size_t paramOffset = 0;
    size_t paramSize = 0;
    int dummySymbol = 0;
    rtError_t error = rtFunctionGetParamInfo(reinterpret_cast<const void*>(&dummySymbol), 0, &paramOffset, &paramSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(paramOffset, 0U);
    EXPECT_EQ(paramSize, 32U);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_ApiImplSuccessWithSymbol)
{
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    size_t expectedDynamicUbufSize = 256U;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetAvailDynUbufPerBlock)
        .expects(once())
        .with(eq(&kernel), eq(0U), outBoundP(&expectedDynamicUbufSize, sizeof(size_t)))
        .will(returnValue(RT_ERROR_NONE));
    Kernel* retKernel = &kernel;
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::GetFunctionBySymbol)
        .stubs()
        .with(mockcpp::any(), outBoundP(&retKernel, sizeof(Kernel*)))
        .will(returnValue(RT_ERROR_NONE));

    size_t dynamicUbufSize = 0;
    int dummySymbol = 0;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(reinterpret_cast<const void*>(&dummySymbol), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_EQ(dynamicUbufSize, expectedDynamicUbufSize);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ApiImplKernelInvalid)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_KERNEL_INVALID));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchKernelWithArgsArray(funcHandle, numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ApiImplFeatureNotSupport)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchKernelWithArgsArray(funcHandle, numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtLaunchKernelWithArgsArray_ApiImplOtherError)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchKernelWithArgsArray(funcHandle, numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_ApiImplSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);

    size_t paramCount = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamCount)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_ApiImplFeatureNotSupport)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t paramCount = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamCount)
        .expects(once())
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_ApiImplOtherError)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t paramCount = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamCount)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ApiImplSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t paramIndex = 0;
    size_t paramOffset = 0;
    size_t paramSize = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamInfo)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, paramIndex, &paramOffset, &paramSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ApiImplFeatureNotSupport)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t paramIndex = 0;
    size_t paramOffset = 0;
    size_t paramSize = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamInfo)
        .expects(once())
        .will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, paramIndex, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ApiImplOtherError)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t paramIndex = 0;
    size_t paramOffset = 0;
    size_t paramSize = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetParamInfo)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, paramIndex, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestXPUChipNotSupport)
{
    rtError_t error;
    size_t paramOffset = 0;
    size_t paramSize = 0;
    size_t paramCount = 0;
    uint32_t numBlocks = 1;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t oldChipType = rtInstance->GetChipType();
    rtChipType_t oldGlobalChipType = GlobalContainer::GetRtChipType();

    GlobalContainer::SetRtChipType(CHIP_XPU);
    rtInstance->SetChipType(CHIP_XPU);

    error = rtFunctionGetParamInfo(static_cast<const void*>(&kernel), 0, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtFunctionGetParamCount(static_cast<const void*>(&kernel), &paramCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    error = rtLaunchKernelWithArgsArray(static_cast<void*>(&kernel), numBlocks, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    GlobalContainer::SetRtChipType(oldGlobalChipType);
    rtInstance->SetChipType(oldChipType);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_ApiImplSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t dynamicUbufSize = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetAvailDynUbufPerBlock)
        .expects(once())
        .will(returnValue(RT_ERROR_NONE));

    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_ApiImplOtherError)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t dynamicUbufSize = 0;
    ApiImplKernelFunc apiImplKernelFunc;
    MockApiKernelFuncInstance(&apiImplKernelFunc);
    MOCKER_CPP_VIRTUAL(apiImplKernelFunc, &ApiImplKernelFunc::FunctionGetAvailDynUbufPerBlock)
        .expects(once())
        .will(returnValue(RT_ERROR_INVALID_VALUE));

    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_CpuKernelNoParamSummary)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICPU);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICPU, 2048, 1024, 0, 0, 0);
    kernel.SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    kernel.SetHasParamSummary(false);

    size_t paramCount = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_KernelNoParamSummary)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(false);

    size_t paramCount = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamCount_Success_RealDecorator)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(5);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[5]);
    for (size_t i = 0; i < 5; i++) {
        paramInfos[i].info.offset = i * 32;
        paramInfos[i].info.size = 32;
    }
    kernel.SetParamInfos(paramInfos);

    size_t paramCount = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamCount(funcHandle, &paramCount);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(paramCount, 5);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_CpuKernelNoParamSummary)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICPU);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICPU, 2048, 1024, 0, 0, 0);
    kernel.SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    kernel.SetHasParamSummary(false);

    size_t paramOffset = 0;
    size_t paramSize = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, 0, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_KernelNoParamSummary)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(false);

    size_t paramOffset = 0;
    size_t paramSize = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, 0, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_Success_RealDecorator)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[3]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 64;
    paramInfos[1].info.offset = 64;
    paramInfos[1].info.size = 128;
    paramInfos[2].info.offset = 192;
    paramInfos[2].info.size = 256;
    kernel.SetParamInfos(paramInfos);

    size_t paramOffset = 0;
    size_t paramSize = 0;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtFunctionGetParamInfo(funcHandle, 1, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(paramOffset, 64);
    EXPECT_EQ(paramSize, 128);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ParamIndexOutOfRange)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[3]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 64;
    paramInfos[1].info.offset = 64;
    paramInfos[1].info.size = 128;
    paramInfos[2].info.offset = 192;
    paramInfos[2].info.size = 256;
    kernel.SetParamInfos(paramInfos);

    size_t paramOffset = 0;
    size_t paramSize = 0;
    rtError_t error =
        rtFunctionGetParamInfo(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 3, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetParamInfo_ParamIndexMuchOutOfRange)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(3);

    std::shared_ptr<ElfParamInfo[]> paramInfos(new ElfParamInfo[3]);
    paramInfos[0].info.offset = 0;
    paramInfos[0].info.size = 64;
    paramInfos[1].info.offset = 64;
    paramInfos[1].info.size = 128;
    paramInfos[2].info.offset = 192;
    paramInfos[2].info.size = 256;
    kernel.SetParamInfos(paramInfos);

    size_t paramOffset = 0;
    size_t paramSize = 0;
    rtError_t error =
        rtFunctionGetParamInfo(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 100, &paramOffset, &paramSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_NonSimtSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t dynamicUbufSize = 1U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(dynamicUbufSize, 0U);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_SimtSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetShareMemSize_(2048U);

    size_t dynamicUbufSize = 0U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(dynamicUbufSize, static_cast<size_t>(RT_SIMT_REMAIN_UB_SIZE - 2048U));
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_SimdSimtMixSuccess)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMD_SIMT_MIX_VF));
    kernel.SetShareMemSize_(4096U);

    size_t dynamicUbufSize = 0U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_RT_SUCCESS);
    EXPECT_EQ(dynamicUbufSize, static_cast<size_t>(RT_SIMT_REMAIN_UB_SIZE - 4096U));
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_SimtShareMemSizeOverflow)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetShareMemSize_(RT_SIMT_REMAIN_UB_SIZE + 1U);

    size_t dynamicUbufSize = 0U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_FuncNullptr)
{
    size_t dynamicUbufSize = 0U;
    rtError_t error = rtFunctionGetAvailDynUbufPerBlock(nullptr, 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_OutputNullptr)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtError_t error = rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_FlagsNotZero)
{
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    size_t dynamicUbufSize = 0U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 1U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtFunctionGetAvailDynUbufPerBlock_ProgramNullptr)
{
    Kernel kernel("cpuKernelSo", "cpuFunctionName", "cpuOpType");

    size_t dynamicUbufSize = 0U;
    rtError_t error =
        rtFunctionGetAvailDynUbufPerBlock(rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel), 0U, &dynamicUbufSize);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_CpuKernelArgsArray)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICPU, RT_KERNEL_REG_TYPE_CPU, false);

    RtArgsWithType argsWithType;
    argsWithType.type = RT_ARGS_ARRAY;
    argsWithType.args.argsArrayInfo = nullptr;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_FEATURE_NOT_SUPPORT);

    DestroyTestKernel(kernel);
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_KernelNoParamSummary)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICORE, RT_KERNEL_REG_TYPE_NON_CPU, false);

    RtArgsWithType argsWithType;
    argsWithType.type = RT_ARGS_ARRAY;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    DestroyTestKernel(kernel);
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_ParamCountPositiveNullArgsArrayInfo)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICORE, RT_KERNEL_REG_TYPE_NON_CPU, true, 5);

    RtArgsWithType argsWithType;
    argsWithType.type = RT_ARGS_ARRAY;
    argsWithType.args.argsArrayInfo = nullptr;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    DestroyTestKernel(kernel);
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtKernel_BlockDimZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {0, 1, 1}; // x = 0 should fail

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtKernel_NotSimtKernel)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel =
        new Kernel("testAicoreKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(0U); // AIV_TYPE_AICORE, not SIMT
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtKernel_NoParamSummary)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);      // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(false); // no param summary

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtKernel_Success)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};
    simtArgs.dynUbufSize = 1024;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_GridDimZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {0, 1, 1}; // x = 0 should fail
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_Success)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;
    simtArgs.dynUbufSize = 2048;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_BlockDimZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {0, 1, 1}; // x = 0 should fail
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_ArgsSizeZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 0; // should fail
    simtArgs.hostArgs = nullptr;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_NullHostArgs)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = nullptr; // should fail

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_PlaceHolderNull)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;
    simtArgs.placeHolderNum = 2;
    simtArgs.placeHolderArray = nullptr; // should fail when placeHolderNum > 0

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_PlaceHolderOffsetInvalid)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);

    char hostArgsBuf[128];
    rtPlaceHolderInfo_t placeHolders[2];
    placeHolders[0].addrOffset = 200; // > argsSize, should fail
    placeHolders[0].dataOffset = 10;

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;
    simtArgs.placeHolderNum = 2;
    simtArgs.placeHolderArray = placeHolders;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHostArgs_PlaceHolderSuccess)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U); // AIV_TYPE_SIMT_VF_ONLY
    kernel->SetHasParamSummary(true);

    char hostArgsBuf[128];
    rtPlaceHolderInfo_t placeHolders[2];
    placeHolders[0].addrOffset = 10;
    placeHolders[0].dataOffset = 20;
    placeHolders[1].addrOffset = 30;
    placeHolders[1].dataOffset = 40;

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;
    simtArgs.placeHolderNum = 2;
    simtArgs.placeHolderArray = placeHolders;
    simtArgs.dynUbufSize = 2048;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithArgsArray_XpuNotSupport)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t preChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_XPU);
    GlobalContainer::SetRtChipType(CHIP_XPU);

    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithArgsArray(funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(preChipType);
    GlobalContainer::SetRtChipType(preChipType);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithArgsArray_KernelInvalid)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_KERNEL_INVALID));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithArgsArray(funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithArgsArray_FeatureNotSupport)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithArgsArray(funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithArgsArray_OtherError)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    void* argsArray[2] = {(void*)0x10, (void*)0x20};

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithArgsArray(funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, argsArray);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithHostArgs_XpuNotSupport)
{
    Runtime* rtInstance = (Runtime*)Runtime::Instance();
    rtChipType_t preChipType = rtInstance->GetChipType();
    rtInstance->SetChipType(CHIP_XPU);
    GlobalContainer::SetRtChipType(CHIP_XPU);

    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    char hostArgs[128];
    rtPlaceHolderInfo_t placeHolders[2];

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithHostArgs(
        funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, hostArgs, 128, placeHolders, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);

    rtInstance->SetChipType(preChipType);
    GlobalContainer::SetRtChipType(preChipType);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithHostArgs_KernelInvalid)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_KERNEL_INVALID));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    char hostArgs[128];
    rtPlaceHolderInfo_t placeHolders[2];

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithHostArgs(
        funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, hostArgs, 128, placeHolders, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_HANDLE);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithHostArgs_FeatureNotSupport)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_FEATURE_NOT_SUPPORT));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    char hostArgs[128];
    rtPlaceHolderInfo_t placeHolders[2];

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithHostArgs(
        funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, hostArgs, 128, placeHolders, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
}

TEST_F(ApiKernelTest, TestRtLaunchSIMTKernelWithHostArgs_OtherError)
{
    ApiImpl apiImpl;
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiImpl)));
    MOCKER_CPP_VIRTUAL(apiImpl, &ApiImpl::LaunchKernelV2).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel kernel("testKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);

    rtDim3 gridDim = {1, 1, 1};
    rtDim3 blockDim = {1, 1, 1};
    size_t dynUbufSize = 0;
    rtStream_t stm = nullptr;
    rtKernelLaunchCfg_t cfg = {};
    char hostArgs[128];
    rtPlaceHolderInfo_t placeHolders[2];

    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    rtError_t error = rtLaunchSIMTKernelWithHostArgs(
        funcHandle, gridDim, blockDim, dynUbufSize, stm, &cfg, hostArgs, 128, placeHolders, 2);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_NullSimtArgs)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = nullptr;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_GridDimYZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 0, 1};
    simtArgs.blockDim = {1, 1, 1};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_GridDimZZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 0};
    simtArgs.blockDim = {1, 1, 1};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_BlockDimYZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 0, 1};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_BlockDimZZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 0};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_SimdSimtMixVf)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(4U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_ParamCountPositiveNullArgsArray)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(5);

    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsArray = nullptr;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtArray_ParamCountPositiveWithArgsArray)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(2);

    void* argsArray[2] = {(void*)0x10, (void*)0x20};
    SimtArgsArray simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};
    simtArgs.argsArray = argsArray;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_ARRAY;
    argsWithType.args.simtArgsArray = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_NullSimtArgs)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = nullptr;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_GridDimYZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 0, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_GridDimZZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 0};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_BlockDimYZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 0, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_BlockDimZZero)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 0};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_DataOffsetInvalid)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(3U);

    char hostArgsBuf[128];
    rtPlaceHolderInfo_t placeHolders[2];
    placeHolders[0].addrOffset = 10;
    placeHolders[0].dataOffset = 200;

    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;
    simtArgs.placeHolderNum = 2;
    simtArgs.placeHolderArray = placeHolders;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_SimdSimtMixVf)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel = new Kernel("testSimtKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(4U);
    kernel->SetHasParamSummary(true);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {2, 2, 2};
    simtArgs.blockDim = {4, 4, 4};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete kernel;
}

TEST_F(ApiKernelTest, TestRtCheckArgsWithType_SimtHost_NotSimtKernel)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    uint64_t tilingKey = 0;
    Kernel* kernel =
        new Kernel("testAicoreKernel", tilingKey, &program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    kernel->SetKernelVfType_(0U);

    char hostArgsBuf[128];
    SimtArgsHost simtArgs = {};
    simtArgs.gridDim = {1, 1, 1};
    simtArgs.blockDim = {1, 1, 1};
    simtArgs.argsSize = 128;
    simtArgs.hostArgs = hostArgsBuf;

    RtArgsWithType argsWithType;
    argsWithType.type = RT_SIMT_ARGS_HOST;
    argsWithType.args.simtArgsHost = &simtArgs;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    delete kernel;
}

// The argsArray null check is gated on paramCount > 0: a kernel that declares parameters may not be
// launched with a null array even though the argsArrayInfo wrapper itself is present
TEST_F(ApiKernelTest, TestRtCheckArgsWithType_ArrayParamCountPositiveNullArgsArray)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICORE, RT_KERNEL_REG_TYPE_NON_CPU, true, 5);
    ASSERT_NE(kernel, nullptr);

    ArgsArrayInfo argsArrayInfo = {};
    argsArrayInfo.argsArray = nullptr;
    RtArgsWithType argsWithType = {};
    argsWithType.type = RT_ARGS_ARRAY;
    argsWithType.args.argsArrayInfo = &argsArrayInfo;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    DestroyTestKernel(kernel);
}

// ... while a zero-param kernel has nothing for the array to point at and must still be accepted
TEST_F(ApiKernelTest, TestRtCheckArgsWithType_ArrayZeroParamCountNullArgsArrayAllowed)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    Kernel* kernel = CreateTestKernelForCheckArgs(RT_KERNEL_ATTR_TYPE_AICORE, RT_KERNEL_REG_TYPE_NON_CPU, true);
    ASSERT_NE(kernel, nullptr);
    kernel->SetParamCount(0);

    ArgsArrayInfo argsArrayInfo = {};
    argsArrayInfo.argsArray = nullptr;
    RtArgsWithType argsWithType = {};
    argsWithType.type = RT_ARGS_ARRAY;
    argsWithType.args.argsArrayInfo = &argsArrayInfo;

    rtError_t error = apiError.CheckArgsWithType(kernel, &argsWithType);
    EXPECT_EQ(error, RT_ERROR_NONE);

    DestroyTestKernel(kernel);
}

namespace {
// The dual-form func is resolved at the api layer (api_c_task.cc) and handed to the decorator, so these
// cases pass the kernel explicitly. The exported handle is still installed on params.simtKernelTaskParams.func
// to keep the ABI struct realistic, since the decorator forwards params to impl_ unchanged.
// AIV_TYPE_SIMT_VF_ONLY is 3. The caller owns the ElfProgram, so these kernels are released with plain
// delete, not DestroyTestKernel.
Kernel* CreateSimtKernelForTaskSetParams(ElfProgram* program)
{
    Kernel* kernel =
        new (std::nothrow) Kernel("testSimtKernel", 0, program, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 1024, 0, 0, 0);
    if (kernel == nullptr) {
        return nullptr;
    }
    kernel->SetKernelVfType_(3U);
    kernel->SetHasParamSummary(true);
    kernel->SetParamCount(0);
    return kernel;
}

void FillSimtTaskParamsDims(rtTaskParams* params)
{
    params->type = RT_TASK_SIMT_KERNEL;
    params->simtKernelTaskParams.gridDimX = 1U;
    params->simtKernelTaskParams.gridDimY = 1U;
    params->simtKernelTaskParams.gridDimZ = 1U;
    params->simtKernelTaskParams.blockDimX = 1U;
    params->simtKernelTaskParams.blockDimY = 1U;
    params->simtKernelTaskParams.blockDimZ = 1U;
}
} // namespace

// SIMT accepts ARRAY and HOST_BUFFER only; a DEVICE_BUFFER request is rejected by the decorator before
// impl_ is reached, so the task handle only has to be non-null
TEST_F(ApiKernelTest, TestRtTaskSetParams_SimtUnsupportedArgsType)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel* kernel = CreateSimtKernelForTaskSetParams(&program);
    ASSERT_NE(kernel, nullptr);

    rtTaskParams params = {};
    FillSimtTaskParamsDims(&params);
    params.simtKernelTaskParams.func = rt_ut::InitAndExportHandle<rtFuncHandle>(kernel);
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_DEVICE_BUFFER;

    uint64_t taskStorage = 0U;
    rtError_t error = apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, kernel);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    rt_ut::ResetEmbeddedHandle(kernel);
    delete kernel;
}

// every placeHolder offset must fall inside hostArgsSize, mirroring the launch-side HOST_BUFFER check
TEST_F(ApiKernelTest, TestRtTaskSetParams_SimtHostPlaceHolderOffsetInvalid)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel* kernel = CreateSimtKernelForTaskSetParams(&program);
    ASSERT_NE(kernel, nullptr);

    uint8_t hostArgs[16] = {};
    rtPlaceHolderInfo_t placeHolder[1] = {};
    placeHolder[0].addrOffset = 64U; // beyond hostArgsSize
    placeHolder[0].dataOffset = 0U;

    rtTaskParams params = {};
    FillSimtTaskParamsDims(&params);
    params.simtKernelTaskParams.func = rt_ut::InitAndExportHandle<rtFuncHandle>(kernel);
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    params.simtKernelTaskParams.hostBuffer.hostArgs = hostArgs;
    params.simtKernelTaskParams.hostBuffer.hostArgsSize = sizeof(hostArgs);
    params.simtKernelTaskParams.hostBuffer.placeHolderArray = placeHolder;
    params.simtKernelTaskParams.hostBuffer.placeHolderNum = 1U;

    uint64_t taskStorage = 0U;
    rtError_t error = apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, kernel);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);

    rt_ut::ResetEmbeddedHandle(kernel);
    delete kernel;
}

// func resolution moved to the api layer, so what the decorator itself must still reject is a SIMT
// request that arrives without a resolved kernel; it reports before touching impl_
TEST_F(ApiKernelTest, TestRtTaskSetParams_SimtNullKernel)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);

    rtTaskParams params = {};
    FillSimtTaskParamsDims(&params);
    uint64_t notAKernel = 0U;
    params.simtKernelTaskParams.func = &notAKernel;
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;

    uint64_t taskStorage = 0U;
    rtError_t error = apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, nullptr);
    EXPECT_EQ(error, RT_ERROR_INVALID_VALUE);
}

// a well-formed SIMT ARRAY request passes the decorator and is forwarded to impl_ unchanged
TEST_F(ApiKernelTest, TestRtTaskSetParams_SimtArrayValid)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::TaskSetParams).stubs().will(returnValue(RT_ERROR_NONE));

    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel* kernel = CreateSimtKernelForTaskSetParams(&program);
    ASSERT_NE(kernel, nullptr);

    rtTaskParams params = {};
    FillSimtTaskParamsDims(&params);
    params.simtKernelTaskParams.func = rt_ut::InitAndExportHandle<rtFuncHandle>(kernel);
    params.simtKernelTaskParams.argsType = RT_KERNEL_ARGS_ARRAY;
    params.simtKernelTaskParams.argsArray = nullptr; // paramCount is 0, so no array is required

    uint64_t taskStorage = 0U;
    rtError_t error = apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, kernel);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rt_ut::ResetEmbeddedHandle(kernel);
    delete kernel;
}

namespace {
struct SimtDimensionCase {
    rtDim3 grid;
    rtDim3 block;
    rtError_t expected;
};

const SimtDimensionCase SIMT_DIMENSION_CASES[] = {
    {{1U, 1U, 1U}, {1U, 1U, 1U}, RT_ERROR_NONE},
    {{INT32_MAX, UINT16_MAX, UINT16_MAX}, {2048U, 1U, 1U}, RT_ERROR_NONE},
    {{65536U, 2U, 32768U}, {1U, 2048U, 1U}, RT_ERROR_NONE},
    {{65537U, 2U, 32768U}, {1U, 1U, 2048U}, RT_ERROR_NONE},
    {{1U, 1U, 1U}, {8U, 8U, 32U}, RT_ERROR_NONE},
    {{0x80000000U, 1U, 1U}, {1U, 1U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 65536U, 1U}, {1U, 1U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 65536U}, {1U, 1U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 1U}, {2049U, 1U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 1U}, {1U, 2049U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 1U}, {1U, 1U, 2049U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 1U}, {3U, 683U, 1U}, RT_ERROR_INVALID_VALUE},
    {{1U, 1U, 1U}, {2048U, 2048U, 2048U}, RT_ERROR_INVALID_VALUE},
};

class SimtDimensionTest : public ApiKernelTest, public WithParamInterface<SimtDimensionCase> {};
} // namespace

TEST_P(SimtDimensionTest, LaunchArgumentFormsEnforceDimensions)
{
    const auto& value = GetParam();
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("simt", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(0U);
    uint64_t hostArgs = 0U;
    SimtArgsArray array = {};
    array.gridDim = value.grid;
    array.blockDim = value.block;
    SimtArgsHost host = {};
    host.gridDim = value.grid;
    host.blockDim = value.block;
    host.hostArgs = &hostArgs;
    host.argsSize = sizeof(hostArgs);
    RtArgsWithType args = {};
    args.type = RT_SIMT_ARGS_ARRAY;
    args.args.simtArgsArray = &array;
    EXPECT_EQ(apiError.CheckArgsWithType(&kernel, &args), value.expected);
    args.type = RT_SIMT_ARGS_HOST;
    args.args.simtArgsHost = &host;
    EXPECT_EQ(apiError.CheckArgsWithType(&kernel, &args), value.expected);
}

TEST_P(SimtDimensionTest, SetArgumentFormsEnforceDimensions)
{
    const auto& value = GetParam();
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    if (value.expected == RT_ERROR_NONE) {
        MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::TaskSetParams).expects(exactly(2)).will(returnValue(RT_ERROR_NONE));
    } else {
        MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::TaskSetParams).expects(never());
    }
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("simt", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(0U);
    rtTaskParams params = {};
    params.type = RT_TASK_SIMT_KERNEL;
    auto& simt = params.simtKernelTaskParams;
    simt.gridDimX = value.grid.x;
    simt.gridDimY = value.grid.y;
    simt.gridDimZ = value.grid.z;
    simt.blockDimX = value.block.x;
    simt.blockDimY = value.block.y;
    simt.blockDimZ = value.block.z;
    uint64_t taskStorage = 0U;
    simt.argsType = RT_KERNEL_ARGS_ARRAY;
    EXPECT_EQ(apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, &kernel), value.expected);
    uint64_t hostArgs = 0U;
    simt.argsType = RT_KERNEL_ARGS_HOST_BUFFER;
    simt.hostBuffer.hostArgs = &hostArgs;
    simt.hostBuffer.hostArgsSize = sizeof(hostArgs);
    EXPECT_EQ(apiError.TaskSetParams(reinterpret_cast<rtTask_t>(&taskStorage), &params, &kernel), value.expected);
}

INSTANTIATE_TEST_SUITE_P(SimtLimits, SimtDimensionTest, ValuesIn(SIMT_DIMENSION_CASES));

TEST_F(ApiKernelTest, SimtLaunchApisCapSchedulingCountAndPreserveGrid)
{
    ApiImpl impl;
    ApiErrorDecorator apiError(&impl);
    MOCKER(Api::Instance).stubs().will(returnValue(static_cast<Api*>(&apiError)));
    const auto checkLogicalDimensions = [](const RtArgsWithType* args) mutable {
        const bool arrayForm = args->type == RT_SIMT_ARGS_ARRAY;
        const rtDim3& grid = arrayForm ? args->args.simtArgsArray->gridDim : args->args.simtArgsHost->gridDim;
        const rtDim3& block = arrayForm ? args->args.simtArgsArray->blockDim : args->args.simtArgsHost->blockDim;
        return grid.x == 65536U && grid.y == 2U && grid.z == 32768U && block.x == 1U && block.y == 1U && block.z == 1U;
    };
    MOCKER_CPP_VIRTUAL(&impl, &ApiImpl::LaunchKernelV2)
        .expects(exactly(2))
        .with(mockcpp::any(), eq(65535U), checkWith(checkLogicalDimensions), mockcpp::any(), mockcpp::any())
        .will(returnValue(RT_ERROR_NONE));
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    Kernel kernel("simt", 0ULL, &program, RT_KERNEL_ATTR_TYPE_AICORE, 0);
    kernel.SetKernelVfType_(static_cast<uint32_t>(AivTypeFlag::AIV_TYPE_SIMT_VF_ONLY));
    kernel.SetHasParamSummary(true);
    kernel.SetParamCount(0U);
    const rtDim3 grid = {65536U, 2U, 32768U}; // the old uint32_t product becomes 0
    const rtDim3 block = {1U, 1U, 1U};
    rtFuncHandle handle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernel);
    EXPECT_EQ(rtLaunchSIMTKernelWithArgsArray(handle, grid, block, 0U, nullptr, nullptr, nullptr), ACL_RT_SUCCESS);
    uint64_t hostArgs = 0U;
    EXPECT_EQ(
        rtLaunchSIMTKernelWithHostArgs(
            handle, grid, block, 0U, nullptr, nullptr, &hostArgs, sizeof(hostArgs), nullptr, 0U),
        ACL_RT_SUCCESS);
    rt_ut::ResetEmbeddedHandle(&kernel);
}
