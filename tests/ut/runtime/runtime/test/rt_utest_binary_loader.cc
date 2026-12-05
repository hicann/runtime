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
#define private public
#include "config.h"
#include "runtime.hpp"
#include "context.hpp"
#include "kernel.h"
#include "rt_error_codes.h"
#include "api_impl.hpp"
#include "dev.h"
#include "binary_loader.hpp"
#undef private
#include "utils.h"
#include "json_parse.hpp"
#include <fstream>
#include <iostream>
#include <string>
#include <sstream>
#include <filesystem>
#include <unistd.h>
#include "thread_local_container.hpp"
#include "rt_unwrap.h"
#include "elf.hpp"
#include "program.hpp"
#include <iterator>
#include <cstddef>

using namespace testing;
using namespace cce::runtime;

static bool CreateFile(std::string& fileName, std::string content);
static void DeleteFile(std::string& fileName);

std::string binaryTxtFileName(RUNTIME_BINARY_TEST_DATA_DIR
                              "/GatherV3_9e31943a1a48bf81ddff1fc6379e0be3_high_performance.txt");
std::string binaryFileName = "/tmp/runtime_binary_loader_" + std::to_string(getpid()) + ".o";

class BinaryLoaderTest : public testing::Test {
protected:
    static void SetUpTestCase()
    {
        Runtime* rtInstance = (Runtime*)Runtime::Instance();

        std::cout << "BinaryLoaderTest test start start. disable=%d. " << rtInstance->GetDisableThread() << std::endl;

        // Create GatherV3.o binary file
        std::ifstream binaryTxtFile(binaryTxtFileName);
        ASSERT_TRUE(binaryTxtFile.is_open()) << "Failed to open file: " << binaryTxtFileName;
        std::ofstream binaryFile(binaryFileName, std::ios::binary);
        ASSERT_TRUE(binaryFile.is_open()) << "Failed to create file: " << binaryFileName;

        // read file to buffer
        std::stringstream txtBuffer;
        txtBuffer << binaryTxtFile.rdbuf();
        std::vector<char> charArray;
        std::string temp;

        // convert hex number to char
        while (std::getline(txtBuffer, temp, ',')) {
            if (temp.empty()) {
                continue;
            }
            binaryFile << static_cast<char>(std::stoi(temp, nullptr, 16));
        }
        ASSERT_TRUE(binaryFile.good()) << "Failed to write file: " << binaryFileName;
        binaryFile.close();
        binaryTxtFile.close();
    }

    static void TearDownTestCase()
    {
        std::cout << "BinaryLoaderTest test start end. " << std::endl;
        DeleteFile(binaryFileName);
        Runtime* rtInstance = (Runtime*)Runtime::Instance();
    }

    virtual void SetUp() { (void)rtSetDevice(0); }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        rtDeviceReset(0);
    };

    static bool CreateFile(std::string& fileName, std::string content)
    {
        std::ofstream file(fileName);
        if (!file.is_open()) {
            std::cout << "Failed to open file: " << fileName << std::endl;
            return false;
        }

        if (content.empty()) {
            file.close();
            std::cout << "Create empty file success, file name: " << fileName << std::endl;
            return true;
        }

        // 写入一些内容到文件
        file << content << std::endl;
        std::cout << "Create and write file success, file name: " << fileName << std::endl;
        file.close();
        return true;
    }

    static void DeleteFile(std::string& fileName) { std::remove(fileName.c_str()); }
};

class FatBinaryLoaderTest : public BinaryLoaderTest {
protected:
    void SetUp() override
    {
        BinaryLoaderTest::SetUp();
        ASSERT_EQ(GET_DEV_PROPERTIES(Runtime::Instance()->GetChipType(), savedProps_), RT_ERROR_NONE);
        savedPropsValid_ = true;
        DevProperties props = savedProps_;
        props.npuArch = 2201;
        ASSERT_EQ(DevInfoManage::Instance().SetDevProperties(Runtime::Instance()->GetChipType(), props), RT_ERROR_NONE);
    }

    void TearDown() override
    {
        if (savedPropsValid_) {
            EXPECT_EQ(
                DevInfoManage::Instance().SetDevProperties(Runtime::Instance()->GetChipType(), savedProps_),
                RT_ERROR_NONE);
        }
        BinaryLoaderTest::TearDown();
    }

    std::vector<char_t> MakeFatBinary(const uint32_t arch = 0x00940000U, const uint32_t padding = 0U)
    {
        std::ifstream file(binaryFileName, std::ios::binary);
        std::vector<char_t> elf((std::istreambuf_iterator<char_t>(file)), std::istreambuf_iterator<char_t>());
        // An unmatched target with an 8-byte payload precedes the real ELF.
        std::vector<char_t> data(16U + 64U + 8U + 64U + elf.size() + padding);
        FatBinaryHeader fatHeader = {{'f', 'a', 't', 'b', 'i', 'n'}, {0U, 0U}, data.size() - 16U};
        DeviceElfHeader header = {};
        header.type = 2U;
        header.reserved0 = 0x0101U;
        header.size = 64U;
        header.aligned_data_size = 8U;
        header.abiversion = 0x00010007U;
        (void)memcpy_s(data.data(), data.size(), &fatHeader, sizeof(fatHeader));
        (void)memcpy_s(data.data() + 16U, data.size() - 16U, &header, sizeof(header));
        header.aligned_data_size = static_cast<uint64_t>(elf.size()) + padding;
        header.sm_arch = arch;
        (void)memcpy_s(data.data() + 88U, data.size() - 88U, &header, sizeof(header));
        (void)memcpy_s(data.data() + 152U, elf.size(), elf.data(), elf.size());
        return data;
    }

    DevProperties savedProps_{};
    bool savedPropsValid_ = false;
};

TEST_F(FatBinaryLoaderTest, HeaderLayoutMatchesProtocol)
{
    EXPECT_EQ(sizeof(FatBinaryHeader), 16U);
    EXPECT_EQ(sizeof(DeviceElfHeader), 64U);
    EXPECT_EQ(offsetof(FatBinaryHeader, size), 8U);
    EXPECT_EQ(offsetof(DeviceElfHeader, aligned_data_size), 8U);
    EXPECT_EQ(offsetof(DeviceElfHeader, compressedSize), 16U);
    EXPECT_EQ(offsetof(DeviceElfHeader, sm_arch), 28U);
}

TEST_F(FatBinaryLoaderTest, LegacyBinaryRegistrationSelectsMatchingElf)
{
    std::vector<char_t> data = MakeFatBinary();
    rtDevBinary_t binary = {};
    binary.magic = RT_DEV_BINARY_MAGIC_ELF;
    binary.data = data.data();
    binary.length = data.size();
    Program* prog = nullptr;
    ASSERT_EQ(Runtime::Instance()->MallocProgramAndReg(&binary, &prog), RT_ERROR_NONE);
    ASSERT_NE(prog, nullptr);
    EXPECT_TRUE(prog->IsFatBinary());
    EXPECT_EQ(prog->GetBinarySize(), data.size() - 152U);
    EXPECT_EQ(memcmp(prog->GetBinary(), data.data() + 152U, prog->GetBinarySize()), 0);
    delete prog;
}

TEST_F(FatBinaryLoaderTest, RegistrationWithoutTilingKeySelectsMatchingElf)
{
    std::vector<char_t> data = MakeFatBinary();
    Program* prog = nullptr;
    ASSERT_EQ(Runtime::Instance()->MallocProgramAndRegMixKernel(data.data(), data.size(), &prog), RT_ERROR_NONE);
    ASSERT_NE(prog, nullptr);
    EXPECT_TRUE(prog->IsFatBinary());
    EXPECT_EQ(prog->GetBinarySize(), data.size() - 152U);
    EXPECT_EQ(memcmp(prog->GetBinary(), data.data() + 152U, prog->GetBinarySize()), 0);
    delete prog;
}

TEST_F(FatBinaryLoaderTest, LoadFromDataSelectsMatchingElf)
{
    std::vector<char_t> data = MakeFatBinary();
    ASSERT_GT(data.size(), 152U);
    BinaryLoader loader(data.data(), data.size(), nullptr);
    Program* prog = nullptr;
    ASSERT_EQ(loader.Load(&prog), RT_ERROR_NONE);
    ASSERT_NE(prog, nullptr);
    EXPECT_EQ(prog->GetBinarySize(), data.size() - 152U);
    EXPECT_EQ(memcmp(prog->GetBinary(), data.data() + 152U, prog->GetBinarySize()), 0);
    EXPECT_FALSE(prog->GetKernelNameMap().empty());
    EXPECT_TRUE(prog->IsFatBinary());
    delete prog;
}

TEST_F(FatBinaryLoaderTest, LoadFromFileKeepsOriginalAllocation)
{
    DevProperties props = savedProps_;
    props.npuArch = 3510;
    ASSERT_EQ(DevInfoManage::Instance().SetDevProperties(Runtime::Instance()->GetChipType(), props), RT_ERROR_NONE);
    std::vector<char_t> data = MakeFatBinary(0x009a0000U, 8U);
    ASSERT_GT(data.size(), 152U);
    std::string path = "/tmp/runtime_fatbin_" + std::to_string(getpid()) + ".bin";
    std::ofstream file(path, std::ios::binary);
    file.write(data.data(), data.size());
    file.close();
    BinaryLoader loader(path.c_str(), nullptr);
    Program* prog = nullptr;
    const rtError_t ret = loader.Load(&prog);
    std::remove(path.c_str());
    ASSERT_EQ(ret, RT_ERROR_NONE);
    ASSERT_NE(prog, nullptr);
    EXPECT_EQ(prog->GetBinary(), static_cast<char_t*>(loader.binaryBuffer_) + 152U);
    EXPECT_EQ(memcmp(loader.binaryBuffer_, data.data(), data.size()), 0);
    EXPECT_EQ(prog->GetBinarySize(), data.size() - 152U);
    EXPECT_EQ(memcmp(prog->GetBinary(), data.data() + 152U, prog->GetBinarySize()), 0);
    delete prog;
}

TEST_F(FatBinaryLoaderTest, PaddingIsIncludedInPayloadSize)
{
    const uint32_t padding = 8U;
    std::vector<char_t> data = MakeFatBinary(0x00940000U, padding);
    BinaryLoader loader(data.data(), data.size(), nullptr);
    Program* prog = nullptr;
    ASSERT_EQ(loader.Load(&prog), RT_ERROR_NONE);
    ASSERT_NE(prog, nullptr);
    EXPECT_EQ(prog->GetBinarySize(), data.size() - 152U);
    EXPECT_EQ(memcmp(prog->GetBinary(), data.data() + 152U, prog->GetBinarySize()), 0);
    delete prog;
}

TEST_F(FatBinaryLoaderTest, NoMatchingArch)
{
    std::vector<char_t> data = MakeFatBinary(0x009a0000U);
    BinaryLoader loader(data.data(), data.size(), nullptr);
    Program* prog = nullptr;
    EXPECT_EQ(loader.Load(&prog), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(prog, nullptr);
}

TEST_F(FatBinaryLoaderTest, TruncatedFatbinHeader)
{
    const char_t data[] = {'f', 'a', 't', 'b', 'i', 'n', 0, 0};
    BinaryLoader loader(data, sizeof(data), nullptr);
    Program* prog = nullptr;
    EXPECT_EQ(loader.Load(&prog), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(prog, nullptr);
}

TEST_F(FatBinaryLoaderTest, DeviceElfSizeExceedsFatbin)
{
    std::vector<char_t> data = MakeFatBinary();
    const uint64_t invalidSize = UINT64_MAX;
    (void)memcpy_s(data.data() + 96U, sizeof(invalidSize), &invalidSize, sizeof(invalidSize));
    BinaryLoader loader(data.data(), data.size(), nullptr);
    Program* prog = nullptr;
    EXPECT_EQ(loader.Load(&prog), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(prog, nullptr);
}

TEST_F(FatBinaryLoaderTest, RejectsPayloadShorterThanElfHeader)
{
    std::vector<char_t> data = MakeFatBinary();
    const uint64_t invalidSizes[] = {0ULL, static_cast<uint64_t>(sizeof(Elf64_External_Ehdr) - 1U)};
    for (const uint64_t size : invalidSizes) {
        SCOPED_TRACE(size);
        (void)memcpy_s(data.data() + 96U, sizeof(size), &size, sizeof(size));
        ElfProgram prog;
        EXPECT_EQ(prog.PrepareAndRegister(data.data(), data.size()), RT_ERROR_INVALID_VALUE);
        EXPECT_EQ(prog.GetBinary(), nullptr);
    }
}

TEST_F(FatBinaryLoaderTest, RejectsPayloadSizeExceedingEntry)
{
    std::vector<char_t> data = MakeFatBinary();
    const uint64_t size = static_cast<uint64_t>(data.size() - 152U + 1U);
    // A trailing byte outside the fatbin must not extend the selected entry's payload.
    data.push_back(0);
    (void)memcpy_s(data.data() + 96U, sizeof(size), &size, sizeof(size));
    ElfProgram prog;
    EXPECT_EQ(prog.PrepareAndRegister(data.data(), data.size()), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(prog.GetBinary(), nullptr);
}

TEST_F(FatBinaryLoaderTest, RejectsAicpuFatbin)
{
    std::vector<char_t> data = MakeFatBinary();
    ElfProgram prog(RT_KERNEL_ATTR_TYPE_AICPU);
    EXPECT_EQ(prog.PrepareAndRegister(data.data(), data.size()), RT_ERROR_FEATURE_NOT_SUPPORT);
}

TEST_F(FatBinaryLoaderTest, DoesNotTreatMachineAsAicpuWithoutFeature)
{
    std::vector<char_t> data = MakeFatBinary();
    ASSERT_GT(data.size(), 172U);
    data[152U + 18U] = static_cast<char_t>(183U);
    data[152U + 19U] = 0;
    MOCKER_CPP(&DevInfoManage::IsSupportChipFeature).stubs().will(returnValue(false));
    ElfProgram prog(RT_KERNEL_ATTR_TYPE_CUBE);
    EXPECT_EQ(prog.PrepareAndRegister(data.data(), data.size()), RT_ERROR_NONE);
    EXPECT_EQ(prog.GetDefaultKernelAttrType(), RT_KERNEL_ATTR_TYPE_CUBE);
    EXPECT_EQ(prog.GetBinarySize(), data.size() - 152U);
}

TEST_F(BinaryLoaderTest, TestUtilsReadPathEmpty)
{
    std::string path = "";
    std::string realPath = RealPath(path);
    EXPECT_EQ(realPath, "");
}

TEST_F(BinaryLoaderTest, TestUtilsReadPathLengthExceed)
{
    std::string path(PATH_MAX, 'A');
    std::string realPath = RealPath(path);
    EXPECT_EQ(realPath, "");
}

TEST_F(BinaryLoaderTest, TestUtilsReadPathNotExist)
{
    std::string path("test_no_exist");
    std::string realPath = RealPath(path);
    EXPECT_EQ(realPath, "");
}

TEST_F(BinaryLoaderTest, TestUtilsReadPathSuccess)
{
    std::string fileName("TestUtilsReadPathSuccess.txt");
    bool fileRet = CreateFile(fileName, "");
    EXPECT_EQ(fileRet, true);
    std::string realPath = RealPath(fileName);
    std::cout << "RealPath res: " << realPath << std::endl;

    DeleteFile(fileName);
}

TEST_F(BinaryLoaderTest, TestUtilsIsStringNumericSuccess)
{
    std::string str("012340000");
    bool ret = IsStringNumeric(str);
    EXPECT_EQ(ret, true);
}

TEST_F(BinaryLoaderTest, TestUtilsIsStringNumericFail)
{
    std::string str("012340A00");
    bool ret = IsStringNumeric(str);
    EXPECT_EQ(ret, false);
}

TEST_F(BinaryLoaderTest, TestLoadFromDataWithMetainfoError)
{
    BinaryLoader binaryLoader(nullptr, 0, nullptr);

    MOCKER_CPP(&Program::PrepareAndRegister).stubs().will(returnValue(RT_ERROR_NONE));
    Program* prg = binaryLoader.LoadFromData();
    EXPECT_NE(prg, nullptr);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoadFromData_CpuKernel_Success)
{
    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 2;
    cfg.numOpt = 1;
    cfg.options = &option;
    uint64_t data = 1024U;
    ;
    BinaryLoader binaryLoader(static_cast<void*>(&data), sizeof(uint64_t), &cfg);
    Program* prog = nullptr;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_NONE);

    Context* ctx = Runtime::Instance()->CurrentContext();
    EXPECT_NE(ctx, nullptr);
    uint32_t devId = ctx->Device_()->Id_();
    ret = prog->ProcCpuKernelH2DMem(false, ctx->Device_());
    ret = rtsBinaryUnload(rt_ut::InitAndExportHandle<rtBinHandle>(prog));
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, BinaryLoadSuccess)
{
    std::string path = "tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    if (!std::filesystem::exists(path)) {
        path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    }
    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 0;
    cfg.numOpt = 1;
    cfg.options = &option;
    void* handle = nullptr;
    rtError_t error = rtsBinaryLoadFromFile(path.c_str(), &cfg, &handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtFuncHandle func;
    error = rtsFuncGetByName(handle, "ReshapeCust", &func);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtKernelLaunchCfg_t kennelCfg;
    rtLaunchKernelAttr_t attrs[7];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE;
    attrs[0].value.schemMode = 0;
    attrs[1].id = RT_LAUNCH_KERNEL_ATTR_DYN_UBUF_SIZE;
    attrs[1].value.dynUBufSize = 100;
    attrs[2].id = RT_LAUNCH_KERNEL_ATTR_ENGINE_TYPE;
    attrs[2].value.engineType = RT_ENGINE_TYPE_AIV;
    attrs[3].id = RT_LAUNCH_KERNEL_ATTR_BLOCKDIM_OFFSET;
    attrs[3].value.blockDimOffset = 10;
    attrs[4].id = RT_LAUNCH_KERNEL_ATTR_BLOCK_TASK_PREFETCH;
    attrs[4].value.isBlockTaskPrefetch = 1U;
    attrs[5].id = RT_LAUNCH_KERNEL_ATTR_DATA_DUMP;
    attrs[5].value.isDataDump = 1U;
    attrs[6].id = RT_LAUNCH_KERNEL_ATTR_TIMEOUT;
    attrs[6].value.isDataDump = 10U;

    kennelCfg.attrs = attrs;
    kennelCfg.numAttrs = 6;

    void* argsHandle;
    error = rtsKernelArgsInit(func, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(argsHandle, nullptr);

    error = rtsLaunchKernelWithConfig(func, 1, nullptr, &kennelCfg, argsHandle, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_PARAM_INVALID);
    void* result = nullptr;
    error = rtGetBinaryDeviceBaseAddr(handle, &result);
    EXPECT_EQ(error, ACL_ERROR_RT_INTERNAL_ERROR);

    error = rtsBinaryUnload(handle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, BinaryLoadAndSetProgramInvalid)
{
    std::string path = "tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    if (!std::filesystem::exists(path)) {
        path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    }
    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 0;
    cfg.numOpt = 1;
    cfg.options = &option;
    void* proghandle = nullptr;
    rtError_t error = rtsBinaryLoadFromFile(path.c_str(), &cfg, &proghandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    rtFuncHandle func;
    error = rtsFuncGetByName(proghandle, "ReshapeCust", &func);
    EXPECT_EQ(error, RT_ERROR_NONE);

    void* argsHandle;
    error = rtsKernelArgsInit(func, &argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    EXPECT_NE(argsHandle, nullptr);

    RtArgsHandle* handle = rt_ut::UnwrapOrNull<RtArgsHandle>(argsHandle);
    EXPECT_NE(handle->buffer, nullptr);
    EXPECT_NE(handle->bufferSize, 0);
    uint32_t param1 = 1002;
    void* paramHandle = nullptr;
    error = rtsKernelArgsAppend(argsHandle, &param1, sizeof(uint32_t), &paramHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
    ParaDetail* pHandle = rt_ut::UnwrapOrNull<ParaDetail>(paramHandle);
    uint32_t* addr1 = reinterpret_cast<uint32_t*>(
        reinterpret_cast<uintptr_t>(handle->buffer) + static_cast<uint64_t>(pHandle->paraOffset));
    EXPECT_EQ(*addr1, param1);
    error = rtsKernelArgsFinalize(argsHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint32_t test1 = 1001;
    ParaDetail tmpPhandle = {};
    tmpPhandle.type = 1;
    tmpPhandle.paraSize = sizeof(uint64_t);
    error = rtsKernelArgsParaUpdate(argsHandle, &tmpPhandle, &test1, sizeof(uint32_t));
    EXPECT_NE(error, RT_ERROR_NONE);

    uint32_t test2 = 1001;
    tmpPhandle.type = 0;
    tmpPhandle.paraSize = sizeof(uint64_t);
    error = rtsKernelArgsParaUpdate(argsHandle, &tmpPhandle, &test2, sizeof(uint32_t));
    EXPECT_NE(error, RT_ERROR_NONE);

    rtKernelLaunchCfg_t kennelCfg;
    rtLaunchKernelAttr_t attrs[7];
    attrs[0].id = RT_LAUNCH_KERNEL_ATTR_SCHEM_MODE;
    attrs[0].value.schemMode = 0;
    attrs[1].id = RT_LAUNCH_KERNEL_ATTR_DYN_UBUF_SIZE;
    attrs[1].value.dynUBufSize = 100;
    attrs[2].id = RT_LAUNCH_KERNEL_ATTR_ENGINE_TYPE;
    attrs[2].value.engineType = RT_ENGINE_TYPE_AIV;
    attrs[3].id = RT_LAUNCH_KERNEL_ATTR_BLOCKDIM_OFFSET;
    attrs[3].value.blockDimOffset = 10;
    attrs[4].id = RT_LAUNCH_KERNEL_ATTR_BLOCK_TASK_PREFETCH;
    attrs[4].value.isBlockTaskPrefetch = 1U;
    attrs[5].id = RT_LAUNCH_KERNEL_ATTR_DATA_DUMP;
    attrs[5].value.isDataDump = 1U;
    attrs[6].id = RT_LAUNCH_KERNEL_ATTR_TIMEOUT;
    attrs[6].value.isDataDump = 10U;

    kennelCfg.attrs = attrs;
    kennelCfg.numAttrs = 6;

    Context* ctx = Runtime::Instance()->CurrentContext();
    EXPECT_NE(ctx, nullptr);
    Program* prog = rt_ut::UnwrapOrNull<Program>(proghandle);
    uint32_t devId = ctx->Device_()->Id_();
    prog->SetDeviceSoAndNameInvalid(devId);
    error = rtsLaunchKernelWithConfig(func, 1, nullptr, &kennelCfg, argsHandle, nullptr);
    EXPECT_EQ(error, ACL_ERROR_RT_INVALID_HANDLE);

    error = rtsBinaryUnload(proghandle);
    EXPECT_EQ(error, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoadFromFile_CpuKernel_JsonAndSo)
{
    char* path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 1;
    cfg.numOpt = 1;
    cfg.options = &option;
    void* handle = nullptr;
    rtError_t error = rtsBinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoadFromFile_CpuKernel_Mode1_Fail_01)
{
    char* path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram* prog = nullptr;
    MOCKER_CPP(&BinaryLoader::ParseJsonAndRegisterCpuKernel).stubs().will(returnValue(prog));

    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 1;
    cfg.numOpt = 1;
    cfg.options = &option;

    void* handle = nullptr;
    rtError_t ret = rtsBinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoadFromFile_CpuKernel_Mode1_Fail_02)
{
    std::string path = "tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    if (!std::filesystem::exists(path)) {
        path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    }
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram* prog = nullptr;
    MOCKER_CPP(&Program::ProcCpuKernelH2DMem).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));

    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 1;
    cfg.numOpt = 1;
    cfg.options = &option;

    void* handle = nullptr;
    rtError_t ret = rtsBinaryLoadFromFile(path.c_str(), &cfg, &handle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
    ret = rtsBinaryUnload(handle);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoadFromFile_CpuKernel_Mode0_Fail_01)
{
    char* path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).stubs().will(returnValue(RT_ERROR_NONE));
    PlainProgram* prog = nullptr;
    MOCKER_CPP(&BinaryLoader::ParseJsonAndRegisterCpuKernel).stubs().will(returnValue(prog));

    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 0;
    cfg.numOpt = 1;
    cfg.options = &option;

    void* handle = nullptr;
    rtError_t ret = rtsBinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_NE(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoad_CpuKernel_InvalidMode)
{
    char* path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    rtLoadBinaryConfig_t cfg;
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE;
    option.value.cpuKernelMode = 3;
    cfg.numOpt = 1;
    cfg.options = &option;
    void* handle = nullptr;
    rtError_t error = rtsBinaryLoadFromFile(path, &cfg, &handle);
    EXPECT_NE(error, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoad_CpuKernel_ParseJsonAndRegisterCpuKernel_01)
{
    BinaryLoader binaryLoader("", nullptr);
    PlainProgram* prog = binaryLoader.ParseJsonAndRegisterCpuKernel();
    EXPECT_EQ(prog, nullptr);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoad_CpuKernel_ParseJsonAndRegisterCpuKernel_02)
{
    char* path = "../tests/ut/runtime/runtime/test/data/libcust_aicpu_kernels.json";
    MOCKER_CPP(&Program::RegisterCpuKernel).stubs().will(returnValue(RT_ERROR_INVALID_VALUE));
    BinaryLoader binaryLoader(path, nullptr);
    PlainProgram* prog = binaryLoader.ParseJsonAndRegisterCpuKernel();
    EXPECT_EQ(prog, nullptr);
}

TEST_F(BinaryLoaderTest, TestRtsBinaryLoad_CpuKernel_ArgsUserByMem)
{
    PlainProgram prog;
    prog.SetKernelRegType(RT_KERNEL_REG_TYPE_CPU);
    prog.SetSoName("libcust_aicpu_kernels.so");
    rtFuncHandle funcHandle = nullptr;
    Program* programBase = &prog;
    rtBinHandle progHandle = rt_ut::InitAndExportHandle<rtBinHandle>(programBase);
    rtError_t error = rtsRegisterCpuFunc(progHandle, "RunCpuKernel", "Abs", &funcHandle);
    EXPECT_EQ(error, RT_ERROR_NONE);

    rtFuncHandle funcHandle1 = nullptr;
    error = rtsRegisterCpuFunc(progHandle, "RunCpuKernel", "Abs", &funcHandle1);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t memSize = 0U;
    error = rtsKernelArgsGetHandleMemSize(funcHandle, &memSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    size_t actualArgsSize = 0U;
    error = rtsKernelArgsGetMemSize(funcHandle, 30, &actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    uint8_t* userHostMem = new (std::nothrow) uint8_t[actualArgsSize];
    uint8_t* argsHandle = new (std::nothrow) uint8_t[memSize];
    error = rtsKernelArgsInitByUserMem(funcHandle, argsHandle, userHostMem, actualArgsSize);
    EXPECT_EQ(error, RT_ERROR_NONE);

    delete[] argsHandle;
    delete[] userHostMem;
}

TEST_F(BinaryLoaderTest, LoadFromFileStopsWhenBinaryReadFails)
{
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&Program::PrepareAndRegister).expects(never());
    BinaryLoader loader("read_failure.o", nullptr);
    EXPECT_EQ(loader.LoadFromFile(), nullptr);
}

TEST_F(BinaryLoaderTest, LoadCpuMode1StopsWhenBinaryReadFails)
{
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    BinaryLoader loader("cpu_read_failure.so", nullptr);
    EXPECT_EQ(loader.LoadCpuMode1Program(), nullptr);
}

TEST_F(BinaryLoaderTest, LoadFromDataRejectsProgramRegistrationFailure)
{
    MOCKER_CPP(&Program::PrepareAndRegister).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    const uint8_t binary[] = {0U};
    BinaryLoader loader(binary, sizeof(binary), nullptr);
    EXPECT_EQ(loader.LoadFromData(), nullptr);
}

TEST_F(BinaryLoaderTest, LoadFromFileRejectsProgramRegistrationFailure)
{
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).expects(once()).will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Program::PrepareAndRegister).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));
    MOCKER_CPP(&BinaryLoader::ParseKernelJsonFile).expects(never());

    BinaryLoader loader("register_failure.o", nullptr);
    EXPECT_EQ(loader.LoadFromFile(), nullptr);
}

TEST_F(BinaryLoaderTest, LoadNonCpuPropagatesKernelRegistrationFailure)
{
    auto* program = new ElfProgram(RT_KERNEL_ATTR_TYPE_AICORE);
    MOCKER_CPP(&BinaryLoader::LoadProgram).expects(once()).will(returnValue(program));
    MOCKER_CPP(&ElfProgram::UnifiedKernelRegister).expects(once()).will(returnValue(RT_ERROR_INVALID_VALUE));

    BinaryLoader loader("kernel_registration_failure.o", nullptr);
    Program* loadedProgram = nullptr;
    EXPECT_EQ(loader.LoadNonCpu(&loadedProgram), RT_ERROR_INVALID_VALUE);
    EXPECT_EQ(loadedProgram, nullptr);
}

static rtError_t GetJsonWithUnsupportedMagic(const std::string& path, std::string& realPath, nlohmann::json& jsonObj)
{
    realPath = path;
    jsonObj = nlohmann::json::parse(R"({"magic": "unsupported_magic"})");
    return RT_ERROR_NONE;
}

TEST_F(BinaryLoaderTest, UnsupportedJsonMagicKeepsDefaultKernelType)
{
    MOCKER(GetJsonObj).expects(once()).will(invoke(GetJsonWithUnsupportedMagic));
    BinaryLoader loader("unsupported_magic.o", nullptr);
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);

    EXPECT_EQ(loader.ParseKernelJsonFile(&program), RT_ERROR_NONE);
    EXPECT_EQ(program.GetDefaultKernelAttrType(), Runtime::Instance()->GetDefaultKernelAttrType());
}

TEST_F(BinaryLoaderTest, CpuKernelMetadataSkipsMalformedEntryAndContinues)
{
    const auto jsonObj = nlohmann::json::parse(
        R"({"a_bad": {"opInfo": {"functionName": 123}},
            "b_good": {"opInfo": {"functionName": "RunCpuKernel", "kernelSo": "libtest.so"}}})");
    std::vector<CpuKernelInfo> kernelInfos;

    GetCpuKernelFromJson(jsonObj, kernelInfos);

    ASSERT_EQ(kernelInfos.size(), 1U);
    EXPECT_EQ(kernelInfos[0].key, "b_good");
    EXPECT_EQ(kernelInfos[0].funcName, "RunCpuKernel");
    EXPECT_EQ(kernelInfos[0].kernelSo, "libtest.so");
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithParseKernelJsonFileError)
{
    std::string file = "TestFileNotExist";
    MOCKER_CPP(&BinaryLoader::ReadBinaryFile).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER_CPP(&Program::PrepareAndRegister).stubs().will(returnValue(RT_ERROR_NONE));

    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog = binaryLoader.LoadFromFile();
    EXPECT_NE(prog, nullptr);
    delete prog;
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithNoMagicInfoError)
{
    std::string file = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o";

    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    delete prog;
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithMagicInfoError)
{
    std::string file = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o";
    std::string jsonFile = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.json";
    std::string content =
        "{\"binFileName\":\"test_kernel\",\"binFileSuffix\":\".o\",\"blockDim\":40,\"coreType\":\"VectorCore\","
        "\"deterministic\":\"ignore\",\"intercoreSync\":0,\"kernelName\":\"test_kernel\",\"magic\":\"RT_DEV_BINARY_"
        "MAGIC_ELF_AIVEC_INVALID\",\"memoryStamping\":[],\"opParaSize\":0,\"parameters\":[null,null],\"sha256\":"
        "\"23673556afa3860402a84eda043f19ffbd350a39a08ac94635dbbfeb35a2024d\"}";
    CreateFile(jsonFile, content);
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    delete prog;
    DeleteFile(jsonFile);
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithJsonFileInvalid)
{
    std::string file = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o";
    std::string jsonFile = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.json";
    std::string content =
        "error 123 test for "
        "error\"binFileName\":\"test_kernel\",\"binFileSuffix\":\".o\",\"blockDim\":40,\"coreType\":\"VectorCore\","
        "\"deterministic\":\"ignore\",\"intercoreSync\":0,\"kernelName\":\"test_kernel\",\"magic\":\"RT_DEV_BINARY_"
        "MAGIC_ELF_AIVEC_INVALID\",\"memoryStamping\":[],\"opParaSize\":0,\"parameters\":[null,null],\"sha256\":"
        "\"23673556afa3860402a84eda043f19ffbd350a39a08ac94635dbbfeb35a2024d\"}";
    CreateFile(jsonFile, content);
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    delete prog;
    DeleteFile(jsonFile);
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithNoMagicError)
{
    std::string file = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o";
    std::string jsonFile = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.json";
    std::string content =
        "{\"binFileName\":\"test_kernel\",\"binFileSuffix\":\".o\",\"blockDim\":40,\"coreType\":\"VectorCore\","
        "\"deterministic\":\"ignore\",\"intercoreSync\":0,\"kernelName\":\"test_kernel\",\"magic_error\":\"RT_DEV_"
        "BINARY_MAGIC_ELF_AIVEC_INVALID\",\"memoryStamping\":[],\"opParaSize\":0,\"parameters\":[null,null],\"sha256\":"
        "\"23673556afa3860402a84eda043f19ffbd350a39a08ac94635dbbfeb35a2024d\"}";
    CreateFile(jsonFile, content);
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    delete prog;
    DeleteFile(jsonFile);
}

TEST_F(BinaryLoaderTest, TestLoadFromFileWithNoPrintfError)
{
    std::string file = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.o";
    std::string jsonFile = "llt/ace/npuruntime/runtime/ut/runtime/test/data/elf.json";
    std::string content =
        "{\"binFileName\":\"test_kernel\",\"binFileSuffix\":\".o\",\"blockDim\":40,\"coreType\":\"VectorCore\","
        "\"deterministic\":\"ignore\",\"intercoreSync\":0,\"kernelName\":\"test_kernel\",\"magic\":\"RT_DEV_BINARY_"
        "MAGIC_ELF_AIVEC_INVALID\",\"memoryStamping\":[],\"opParaSize\":0,\"parameters\":[null,null],\"debugOptions\":"
        "\"printf\",\"sha256\":\"23673556afa3860402a84eda043f19ffbd350a39a08ac94635dbbfeb35a2024d\"}";
    CreateFile(jsonFile, content);
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    Program* prog;
    rtError_t ret = binaryLoader.Load(&prog);
    EXPECT_EQ(ret, RT_ERROR_INVALID_VALUE);
    delete prog;
    DeleteFile(jsonFile);
}

TEST_F(BinaryLoaderTest, TestParseKernelJsonFile)
{
    std::string file = "file_not_exist";
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    ElfProgram program;
    rtError_t ret = binaryLoader.ParseKernelJsonFile(&program);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestParseKernelJsonFile_1)
{
    std::string file =
        "../tests/ut/runtime/runtime/test/data/GatherV3_9e31943a1a48bf81ddff1fc6379e0be3_high_performance.json";
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    binaryLoader.binRealPath_ = file.c_str();
    ElfProgram program;
    rtError_t ret = binaryLoader.ParseKernelJsonFile(&program);
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestParseKernelJsonFile_NotSupport)
{
    std::string file = "/tmp/runtime_binary_loader_debug_option_" + std::to_string(getpid()) + ".o";
    std::string jsonFile = "/tmp/runtime_binary_loader_debug_option_" + std::to_string(getpid()) + ".json";
    std::string content =
        "{\"binFileName\":\"runtime_binary_loader_debug_option\",\"binFileSuffix\":\".o\",\"blockDim\":40,"
        "\"coreType\":\"VectorCore\",\"deterministic\":\"ignore\",\"intercoreSync\":1,"
        "\"kernelName\":\"runtime_binary_loader_debug_option\",\"magic\":\"RT_DEV_BINARY_MAGIC_ELF_AIVEC\","
        "\"memoryStamping\":[],\"opParaSize\":0,\"parameters\":[null,null],"
        "\"debugOptions\":\"test_printf_test\",\"sha256\":"
        "\"23673556afa3860402a84eda043f19ffbd350a39a08ac94635dbbfeb35a2024d\"}";
    ASSERT_TRUE(CreateFile(file, ""));
    ASSERT_TRUE(CreateFile(jsonFile, content));
    BinaryLoader binaryLoader(file.c_str(), nullptr);
    binaryLoader.binRealPath_ = file.c_str();
    ElfProgram program;
    rtError_t ret = binaryLoader.ParseKernelJsonFile(&program);
    EXPECT_EQ(ret, RT_ERROR_FEATURE_NOT_SUPPORT);
    DeleteFile(file);
    DeleteFile(jsonFile);
}

TEST_F(BinaryLoaderTest, TestCheckLoaded2DeviceSuccess)
{
    MOCKER_CPP(&Runtime::BinaryLoad).stubs().will(returnValue(RT_ERROR_NONE));
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    program.SetIsLazyLoad(true);
    rtError_t ret = program.CheckLoaded2Device();
    EXPECT_EQ(ret, RT_ERROR_NONE);
}

TEST_F(BinaryLoaderTest, TestCheckLoaded2DeviceFailed)
{
    MOCKER_CPP(&Runtime::BinaryLoad).stubs().will(returnValue(RT_ERROR_PROGRAM_SIZE));
    ElfProgram program(RT_KERNEL_ATTR_TYPE_AICORE);
    program.SetIsLazyLoad(true);
    rtError_t ret = program.CheckLoaded2Device();
    EXPECT_EQ(ret, RT_ERROR_PROGRAM_SIZE);
}

TEST_F(BinaryLoaderTest, TestAdjustKernelNameAndGetMixType)
{
    RtKernel kernel;
    rtKernelAttrType kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);
    uint8_t mixType = 0;
    ElfProgram program;

    char* name = "test_kernel_mix_aiv_00001";
    kernel.name = "test_kernel_mix_aiv_00001";
    std::string kernelName = program.AdjustKernelName(kernel.name);
    EXPECT_EQ(kernelName, "test_kernel_00001");
    program.GetKernelTypeAndMixTypeByName(kernel.name, kernelAttrType, mixType);
    EXPECT_EQ(mixType, MIX_AIV);
    EXPECT_EQ(kernelAttrType, RT_KERNEL_ATTR_TYPE_VECTOR);

    kernel.name = "test_kernel_mix_aic_00001";
    kernelName = program.AdjustKernelName(kernel.name);
    EXPECT_EQ(kernelName, "test_kernel_00001");
    program.GetKernelTypeAndMixTypeByName(kernel.name, kernelAttrType, mixType);
    EXPECT_EQ(mixType, MIX_AIC);
    EXPECT_EQ(kernelAttrType, RT_KERNEL_ATTR_TYPE_CUBE);
}

TEST_F(BinaryLoaderTest, TestFuncGetAddrWithOnlyAiv)
{
    ElfProgram prog;
    Kernel kernelAicObj("testKernelName", 1, &prog, RT_KERNEL_ATTR_TYPE_VECTOR, 2048, 0, 0, 0, 0);
    prog.SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);

    void* aicAddr;
    void* aivAddr;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernelAicObj);
    rtsFuncGetAddr(funcHandle, &aicAddr, &aivAddr);
    EXPECT_EQ(aicAddr, nullptr);
    EXPECT_NE(aivAddr, nullptr);
}

TEST_F(BinaryLoaderTest, TestFuncGetAddrWithOnlyAivWithKernelType)
{
    ElfProgram prog;
    Kernel kernelObj("testKernelName", 1, &prog, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 0, 0, 0, 0);
    prog.SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
    kernelObj.SetKernelAttrType(RT_KERNEL_ATTR_TYPE_VECTOR);

    void* aicAddr;
    void* aivAddr;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernelObj);
    rtsFuncGetAddr(funcHandle, &aicAddr, &aivAddr);
    EXPECT_EQ(aicAddr, nullptr);
    EXPECT_NE(aivAddr, nullptr);
}

TEST_F(BinaryLoaderTest, TestFuncGetAddrWithMixOnlyAiv)
{
    ElfProgram prog;
    Kernel kernelObj("testKernelName", 1, &prog, RT_KERNEL_ATTR_TYPE_AICORE, 2048, 0, 0, 0, 0);
    prog.SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
    kernelObj.SetMixType(MIX_AIV);

    void* aicAddr;
    void* aivAddr;
    rtFuncHandle funcHandle = rt_ut::InitAndExportHandle<rtFuncHandle>(&kernelObj);
    rtsFuncGetAddr(funcHandle, &aicAddr, &aivAddr);
    EXPECT_EQ(aicAddr, nullptr);
    EXPECT_NE(aivAddr, nullptr);
}

TEST_F(BinaryLoaderTest, TestLoadFromData)
{
    BinaryLoader binaryLoader(nullptr, 0, nullptr);

    MOCKER_CPP(&Program::PrepareAndRegister).stubs().will(returnValue(RT_ERROR_NONE));
    binaryLoader.magic_ = RT_DEV_BINARY_MAGIC_ELF;
    Program* prg = binaryLoader.LoadFromData();
    EXPECT_NE(prg, nullptr);
    delete (prg);
}

TEST_F(BinaryLoaderTest, TestParseLoadOptions_NullOptions)
{
    rtLoadBinaryConfig_t cfg;
    cfg.options = nullptr;
    cfg.numOpt = 1;
    BinaryLoader binaryLoader(nullptr, 0, &cfg);
    EXPECT_EQ(binaryLoader.ParseLoadOptions(), RT_ERROR_INVALID_VALUE);
}

TEST_F(BinaryLoaderTest, TestParseLoadOptions_LazyLoadInvalid)
{
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_LAZY_LOAD;
    option.value.isLazyLoad = 2;
    rtLoadBinaryConfig_t cfg;
    cfg.options = &option;
    cfg.numOpt = 1;
    BinaryLoader binaryLoader(nullptr, 0, &cfg);
    EXPECT_EQ(binaryLoader.ParseLoadOptions(), RT_ERROR_INVALID_VALUE);
}

TEST_F(BinaryLoaderTest, TestParseLoadOptions_MagicFromFile)
{
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_MAGIC;
    option.value.magic = RT_DEV_BINARY_MAGIC_ELF;
    rtLoadBinaryConfig_t cfg;
    cfg.options = &option;
    cfg.numOpt = 1;
    BinaryLoader binaryLoader("fake.o", &cfg);
    EXPECT_EQ(binaryLoader.ParseLoadOptions(), RT_ERROR_INVALID_VALUE);
}

TEST_F(BinaryLoaderTest, TestParseLoadOptions_InvalidMagic)
{
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_MAGIC;
    option.value.magic = 0xDEADBEEF;
    rtLoadBinaryConfig_t cfg;
    cfg.options = &option;
    cfg.numOpt = 1;
    BinaryLoader binaryLoader(nullptr, 0, &cfg);
    EXPECT_EQ(binaryLoader.ParseLoadOptions(), RT_ERROR_INVALID_VALUE);
}

TEST_F(BinaryLoaderTest, TestParseLoadOptions_InvalidOptionId)
{
    rtLoadBinaryOption_t option;
    option.optionId = RT_LOAD_BINARY_OPT_MAX;
    rtLoadBinaryConfig_t cfg;
    cfg.options = &option;
    cfg.numOpt = 1;
    BinaryLoader binaryLoader(nullptr, 0, &cfg);
    EXPECT_EQ(binaryLoader.ParseLoadOptions(), RT_ERROR_INVALID_VALUE);
}
