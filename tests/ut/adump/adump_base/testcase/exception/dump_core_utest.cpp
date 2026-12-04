/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <dirent.h>
#include <elf.h>
#include <fstream>
#include <string>
#include <vector>
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#include "dump_core.h"
#include "runtime/rt.h"
#include "dump_file_checker.h"
#include "adump_dsmi.h"
#include "adump_platform_manager.h"
#include "exception_dumper.h"
#include "dump_manager.h"
#include "coredump_register_interface.h"
#include "dump_exception_stub.h"
#include "runtime_stub.h"

using namespace Adx;

#define ASCEND_CACHE_PATH ADUMP_BASE_DIR
#define ASCEND_CUSTOM_OPP_PATH "/src/dfx/adump:/tests/ut/adump:"

class DUMP_CORE_UTEST : public testing::Test {
protected:
    virtual void SetUp() { ResetAllPlatformManagers(); }
    virtual void TearDown()
    {
        ResetAllPlatformManagers();
        DumpManager::Instance().Reset();
        FreeExceptionRegInfo();
        GlobalMockObject::verify();
    }
};

constexpr uint64_t NON_TENSOR_SIZE = 0xFFFFFFFFFFFFFFFF;

namespace {
// 打开目录下唯一的 .core 文件（该用例目录每次运行前清空，只会有一个）。
bool OpenCoreFile(const std::string& dir, std::ifstream& ifs)
{
    DIR* handle = opendir(dir.c_str());
    if (handle == nullptr) {
        return false;
    }
    std::string corePath;
    while (struct dirent* entry = readdir(handle)) {
        const std::string name(entry->d_name);
        if ((name.size() > 5U) && (name.compare(name.size() - 5U, 5U, ".core") == 0)) {
            corePath = dir + "/" + name;
            break;
        }
    }
    closedir(handle);
    if (corePath.empty()) {
        return false;
    }
    ifs.open(corePath, std::ios::binary);
    return ifs.is_open();
}

// 读 AUXINFO_GLOBAL 段（内容为 GlobalMemInfo 数组，段头带每项长度），取指定类型的那条记录。
bool FindGlobalMemInfo(const std::string& dir, DfxTensorType type, GlobalMemInfo& out)
{
    std::ifstream ifs;
    if (!OpenCoreFile(dir, ifs)) {
        return false;
    }
    Elf64_Ehdr ehdr{};
    if (!ifs.read(reinterpret_cast<char*>(&ehdr), sizeof(ehdr))) {
        return false;
    }
    for (uint32_t i = 0; i < ehdr.e_shnum; ++i) {
        Elf64_Shdr shdr{};
        ifs.seekg(static_cast<std::streamoff>(ehdr.e_shoff + (static_cast<uint64_t>(i) * sizeof(Elf64_Shdr))));
        if (!ifs.read(reinterpret_cast<char*>(&shdr), sizeof(shdr))) {
            return false;
        }
        if ((shdr.sh_type != ASCEND_SHTYPE_AUXINFO_GLOABL) || (shdr.sh_entsize != sizeof(GlobalMemInfo))) {
            continue;
        }
        std::vector<GlobalMemInfo> records(shdr.sh_size / shdr.sh_entsize);
        if (records.empty()) {
            return false;
        }
        ifs.seekg(static_cast<std::streamoff>(shdr.sh_offset));
        if (!ifs.read(reinterpret_cast<char*>(records.data()), static_cast<std::streamsize>(shdr.sh_size))) {
            return false;
        }
        for (const GlobalMemInfo& record : records) {
            if (record.type == type) {
                out = record;
                return true;
            }
        }
    }
    return false;
}

// 按段表下标读回某一段的内容（GlobalMemInfo::sectionIndex 即段表下标）。
bool ReadCoreSectionByIndex(const std::string& dir, uint32_t index, std::vector<uint8_t>& out)
{
    std::ifstream ifs;
    if (!OpenCoreFile(dir, ifs)) {
        return false;
    }
    Elf64_Ehdr ehdr{};
    if (!ifs.read(reinterpret_cast<char*>(&ehdr), sizeof(ehdr))) {
        return false;
    }
    if (index >= ehdr.e_shnum) {
        return false;
    }
    Elf64_Shdr shdr{};
    ifs.seekg(static_cast<std::streamoff>(ehdr.e_shoff + (static_cast<uint64_t>(index) * sizeof(Elf64_Shdr))));
    if (!ifs.read(reinterpret_cast<char*>(&shdr), sizeof(shdr))) {
        return false;
    }
    out.assign(shdr.sh_size, 0U);
    if (shdr.sh_size == 0U) {
        return true;
    }
    ifs.seekg(static_cast<std::streamoff>(shdr.sh_offset));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(shdr.sh_size)));
}
} // namespace

struct ArgInfoHead {
    uint16_t argsDfxType;
    uint16_t numOfArgInfo;
};

struct StaticL1PointerTensor {
    uint64_t argsType;
    uint64_t size;
    uint64_t dim;
    std::array<uint64_t, 2> shape;
};

struct L2PointerTensor {
    uint64_t argsType;
    uint64_t size;
    uint64_t dataTypeSize;
};

struct WithSizeTensor {
    uint64_t argsType;
    uint64_t size;
};
struct WithoutSizeTensor {
    uint64_t argsType;
};

static void generateDfxByBigEndian(std::vector<uint8_t>& vec, size_t typeSize, uint64_t value)
{
    for (size_t i = 0; i < typeSize; ++i) {
        uint8_t tmpValue = static_cast<uint8_t>(((value) >> ((typeSize - i - 1) * 8)) & 0xFF);
        vec.push_back(tmpValue);
    }
}

static void generateDfxByLittleEndian(std::vector<uint8_t>& vec, size_t typeSize, uint64_t value)
{
    for (size_t i = 0; i < typeSize; ++i) {
        uint8_t tmpValue = static_cast<uint8_t>(((value) >> (i * 8)) & 0xFF);
        vec.push_back(tmpValue);
    }
}

template <typename T>
void generateDfxInfo(std::vector<uint8_t>& dfxInfo, T& tensor, uint16_t argsInfoType = TYPE_L0_EXCEPTION_DFX_ARGS_INFO)
{
    std::vector<uint8_t> tensorDfxInfo;
    auto* p = reinterpret_cast<uint64_t*>(&tensor);
    for (size_t i = 0; i < sizeof(tensor) / sizeof(uint64_t); ++i) {
        generateDfxByBigEndian(tensorDfxInfo, sizeof(uint64_t), *(p + i));
    }
    ArgInfoHead head = {argsInfoType, sizeof(tensor) / sizeof(uint64_t)};
    generateDfxByBigEndian(dfxInfo, sizeof(uint16_t), head.argsDfxType);
    generateDfxByBigEndian(dfxInfo, sizeof(uint16_t), head.numOfArgInfo);
    dfxInfo.insert(dfxInfo.end(), tensorDfxInfo.begin(), tensorDfxInfo.end());
}

template <typename T>
std::vector<uint8_t> GetTensorData(T& tensor)
{
    std::vector<uint8_t> tensorData;
    tensorData.resize(sizeof(tensor));
    memcpy(tensorData.data(), tensor, sizeof(tensor));
    return tensorData;
}

void EnableCoreDump(uint32_t chipType)
{
    uint32_t type = 5;
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(type)).will(returnValue(true));
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/tmp/adump_coredump_utest";
    dumpConf.dumpStatus = "on";
    EXPECT_EQ(AdumpSetDumpConfig(DumpType::AIC_ERR_DETAIL_DUMP, dumpConf), ADUMP_SUCCESS);
}

void InitCoreDumpExceptionArgs(rtExceptionInfo& exceptionInfo)
{
    char fftsAddr[] = "ffts addr";
    int32_t tensor[] = {1, 2, 3, 4, 5, 6};
    float input0[] = {1, 2, 3, 4, 5, 6};
    float output0[] = {2, 4, 6, 8, 10, 12};
    int32_t placehold[] = {1};
    int32_t normalPtr1[] = {10, 20, 30};
    int32_t normalPtr2[] = {40, 50, 60};
    int32_t shapePtr2t3[] = {2, 2, 2, 3, 3, 3};
    int32_t shapePtrPlaceHold[] = {7, 8, 9};
    int32_t shapePtrScalar[] = {123456};
    int32_t workspace[] = {100, 100, 100};
    uint64_t args[22] = {};
    args[0] = reinterpret_cast<uint64_t>(&fftsAddr);
    args[1] = reinterpret_cast<uint64_t>(&tensor);
    args[2] = reinterpret_cast<uint64_t>(&input0);
    args[3] = reinterpret_cast<uint64_t>(&output0);
    args[4] = reinterpret_cast<uint64_t>(&placehold);
    args[5] = reinterpret_cast<uint64_t>(&args[8]);
    args[6] = reinterpret_cast<uint64_t>(&args[10]);
    args[7] = reinterpret_cast<uint64_t>(&workspace);
    args[8] = reinterpret_cast<uint64_t>(&normalPtr1);
    args[9] = reinterpret_cast<uint64_t>(&normalPtr2);
    args[10] = sizeof(uint64_t) * 9;                  // offset of shapePtr(args[19])
    args[11] = 2 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtr2t3 dim(2) and count(1)
    args[12] = 2;                                     // shapePtr2t3 shape[0]
    args[13] = 3;                                     // shapePtr2t3 shape[1]
    args[14] = 2 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtrPlaceHold dim(2) and count(1)
    args[15] = 3;                                     // shapePtrPlaceHold shape[0]
    args[16] = 1;                                     // shapePtrPlaceHold shape[1]
    args[17] = 1 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtrScalar dim(1) and count(1)
    args[18] = 1;                                     // shapePtrScalar shape[0]
    args[19] = reinterpret_cast<uint64_t>(&shapePtr2t3);
    args[20] = reinterpret_cast<uint64_t>(&shapePtrPlaceHold);
    args[21] = reinterpret_cast<uint64_t>(&shapePtrScalar);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argAddr = args;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argsize = sizeof(args);
}

void InitCoreDumpExceptionDfxFftsAddrTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // ffts addr
    std::vector<uint8_t> fftsAddrDfxInfo;
    WithoutSizeTensor fftsAddrTensor = {
        static_cast<uint16_t>(DfxTensorType::FFTS_ADDRESS) |
        (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS)};
    generateDfxInfo(fftsAddrDfxInfo, fftsAddrTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), fftsAddrDfxInfo.begin(), fftsAddrDfxInfo.end());
}

void InitCoreDumpExceptionDfxGeneralTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // general tensor
    int32_t tensor[] = {1, 2, 3, 4, 5, 6};
    std::vector<uint8_t> tensorDfxInfo;
    StaticL1PointerTensor generalTensor;
    generalTensor.argsType = static_cast<uint16_t>(DfxTensorType::GENERAL_TENSOR) |
                             (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    generalTensor.size = sizeof(tensor);
    generalTensor.dim = 2;
    generalTensor.shape = {1, 6};
    generateDfxInfo(tensorDfxInfo, generalTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), tensorDfxInfo.begin(), tensorDfxInfo.end());
}

void InitCoreDumpExceptionDfxInputTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // input0
    float input0[] = {1, 2, 3, 4, 5, 6};
    std::vector<uint8_t> inputDfxInfo;
    StaticL1PointerTensor inputTensor;
    inputTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                           (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    inputTensor.size = sizeof(input0);
    inputTensor.dim = 2;
    inputTensor.shape = {2, 3};
    generateDfxInfo(inputDfxInfo, inputTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), inputDfxInfo.begin(), inputDfxInfo.end());
}

void InitCoreDumpExceptionDfxOutputTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // output0
    float output0[] = {2, 4, 6, 8, 10, 12};
    std::vector<uint8_t> outputDfxInfo;
    StaticL1PointerTensor outputTensor;
    outputTensor.argsType = static_cast<uint16_t>(DfxTensorType::OUTPUT_TENSOR) |
                            (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    outputTensor.size = sizeof(output0);
    outputTensor.dim = 2;
    outputTensor.shape = {3, 2};
    generateDfxInfo(outputDfxInfo, outputTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), outputDfxInfo.begin(), outputDfxInfo.end());
}

void InitCoreDumpExceptionDfxPlaceholdTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // placehold
    std::vector<uint8_t> placeholdDfxInfo;
    StaticL1PointerTensor placeholdTensor;
    placeholdTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                               (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    placeholdTensor.size = 0;
    placeholdTensor.dim = 2;
    placeholdTensor.shape = {4, 2};
    generateDfxInfo(placeholdDfxInfo, placeholdTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), placeholdDfxInfo.begin(), placeholdDfxInfo.end());
}

void InitCoreDumpExceptionDfxNormalTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // normal pointer
    std::vector<uint8_t> normalPointerDfxInfo;
    L2PointerTensor normalPointerTensor;
    normalPointerTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                                   (static_cast<uint16_t>(DfxPointerType::LEVEL_2_POINTER) << POINTER_TYPE_SHIFT_BITS);
    normalPointerTensor.size = NON_TENSOR_SIZE;
    normalPointerTensor.dataTypeSize = 4;
    generateDfxInfo(normalPointerDfxInfo, normalPointerTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), normalPointerDfxInfo.begin(), normalPointerDfxInfo.end());
}

void InitCoreDumpExceptionDfxShapePointerTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // shape pointer
    std::vector<uint8_t> shapePointerDfxInfo;
    L2PointerTensor shapePointerTensor;
    shapePointerTensor.argsType =
        static_cast<uint16_t>(DfxTensorType::OUTPUT_TENSOR) |
        (static_cast<uint16_t>(DfxPointerType::LEVEL_2_POINTER_WITH_SHAPE) << POINTER_TYPE_SHIFT_BITS);
    shapePointerTensor.size = NON_TENSOR_SIZE;
    shapePointerTensor.dataTypeSize = 4;
    generateDfxInfo(shapePointerDfxInfo, shapePointerTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), shapePointerDfxInfo.begin(), shapePointerDfxInfo.end());
}

void InitCoreDumpExceptionDfxWorkspaceTensor(std::vector<uint8_t>& dfxInfoValue)
{
    // workspace
    int32_t workspace[] = {100, 100, 100};
    std::vector<uint8_t> workspaceDfxInfo;
    WithSizeTensor workspaceTensor = {
        static_cast<uint16_t>(DfxTensorType::WORKSPACE_TENSOR) |
            (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS),
        sizeof(workspace)};
    generateDfxInfo(workspaceDfxInfo, workspaceTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), workspaceDfxInfo.begin(), workspaceDfxInfo.end());
}

void CoreDumpBaseProcess(uint32_t chipType)
{
    uint32_t type = chipType;
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(type)).will(returnValue(true));
    rtSetDevice(0);
    rtDeviceReset(0);
    rtSetDevice(0);

    rtExceptionInfo exceptionInfo = {1, 1, 0, 1, 0, {RT_EXCEPTION_AICORE, {0}}};
    // exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    InitCoreDumpExceptionArgs(exceptionInfo);

    std::vector<uint8_t> dfxInfoValue;
    InitCoreDumpExceptionDfxFftsAddrTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxGeneralTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxInputTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxOutputTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxPlaceholdTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxNormalTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxShapePointerTensor(dfxInfoValue);
    InitCoreDumpExceptionDfxWorkspaceTensor(dfxInfoValue);

    // total dfxInfo
    std::vector<uint8_t> dfxInfo;
    uint16_t dfxInfoLength = static_cast<uint16_t>(dfxInfoValue.size());
    generateDfxByLittleEndian(dfxInfo, sizeof(uint16_t), TYPE_L0_EXCEPTION_DFX);
    generateDfxByLittleEndian(dfxInfo, sizeof(uint16_t), dfxInfoLength);
    dfxInfo.insert(dfxInfo.end(), dfxInfoValue.begin(), dfxInfoValue.end());
    uint8_t* ptr = dfxInfo.data();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxAddr = ptr;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxSize = dfxInfo.size();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.elfDataFlag = 1;

    // test collect kernel .o .json file
    system("mkdir -p /tmp/adump_coredump_utest/kernel_meta");
    system("echo '\"kernelName\": \"Custom_3ee04b5d550e4239498c29151be6bb5c\"' > "
           "/tmp/adump_coredump_utest/kernel_meta/Custom_3ee04b5d550e4239498c29151be6bb5c_mix_aic.json");
    system("echo 'test.o' > /tmp/adump_coredump_utest/kernel_meta/Custom_3ee04b5d550e4239498c29151be6bb5c_mix_aic.o");
    (void)setenv("ASCEND_CACHE_PATH", "/tmp/adump_coredump_utest", 1);
    (void)setenv("ASCEND_CUSTOM_OPP_PATH", ASCEND_CUSTOM_OPP_PATH, 1);
    char binData[] = "BIN_DATA";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.bin = static_cast<rtBinHandle>(binData);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.binSize = sizeof(binData);
    std::string kernelName = "Custom_3ee04b5d550e4239498c29151be6bb5c_mix_aic";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelName = kernelName.data();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelNameSize = kernelName.size();

    system("mkdir -p /tmp/adump_coredump_utest");
    DumpCore dumpCore("/tmp/adump_coredump_utest", 0);
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -t"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.global"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.host_kernel_object"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.file_kernel_json"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.file_kernel_object"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.kernel_info"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.local.1"));

    system("rm -r /tmp/adump_coredump_utest");
}

TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_A2A3)
{
    // CHIP_CLOUD_V2
    uint32_t chipType = 5;
    EnableCoreDump(chipType);
    CoreDumpBaseProcess(chipType);
}

TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_A5)
{
    // CHIP_CLOUD_V4
    uint32_t chipType = 15;
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(chipType)).will(returnValue(true));
    CoreDumpBaseProcess(chipType);
}

TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_OLD)
{
    rtExceptionInfo exceptionInfo = {0};
    exceptionInfo.streamid = 1;
    exceptionInfo.taskid = 1;
    exceptionInfo.deviceid = 1;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxAddr = nullptr;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxSize = 0;
    char hostKernel[] = "host kernel bin file stub";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.bin = static_cast<rtBinHandle>(hostKernel);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.binSize = sizeof(hostKernel);
    std::string kernelName = "Custom_3ee04b5d550e4239498c29151be6bb5c_mix_aic";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelName = kernelName.data();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelNameSize = kernelName.size();

    char input0[] = "input0";
    char shapePtr1[] = "shapePtr1";
    char shapePtr2[] = "shapePtr2";
    char normalPtr1[] = "normalPtr1";
    char normalPtr2[] = "normalPtr2";
    char workspace[] = "workspace";
    char oldNormalPtr[] = "oldNormalPtr";
    char tilingData[] = "tilingData";
    uint64_t args[14] = {};
    args[0] = 0;
    args[1] = reinterpret_cast<uint64_t>(&input0);
    args[2] = 2;
    args[8] = reinterpret_cast<uint64_t>(&normalPtr1);
    args[9] = reinterpret_cast<uint64_t>(&normalPtr2);
    args[4] = reinterpret_cast<uint64_t>(&args[8]);
    args[10] = 16;
    args[12] = reinterpret_cast<uint64_t>(&shapePtr1);
    args[13] = reinterpret_cast<uint64_t>(&shapePtr2);
    args[5] = reinterpret_cast<uint64_t>(&args[10]);
    args[6] = reinterpret_cast<uint64_t>(&workspace);
    args[7] = reinterpret_cast<uint64_t>(&tilingData);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argAddr = args;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argsize = sizeof(args);

    uint32_t atomicIndex;
    uint64_t sizeInfo[] = {
        atomicIndex,
        0x000000010000000D,
        sizeof(input0),
        0,
        static_cast<uint64_t>(static_cast<int64_t>(-2)),
        sizeof(oldNormalPtr),
        sizeof(oldNormalPtr),
        0x0100000000000002,
        sizeof(normalPtr1),
        sizeof(normalPtr2),
        0x0200000000000002,
        sizeof(shapePtr1),
        sizeof(shapePtr2),
        sizeof(workspace),
        0x0300000000000000 + sizeof(tilingData)};
    uint32_t space = sizeof(sizeInfo) / sizeof(sizeInfo[0]);
    auto sizeInfoAddr = static_cast<uint64_t*>(AdumpGetSizeInfoAddr(space, atomicIndex));
    auto sizeInfos = sizeInfoAddr;
    sizeInfo[0] = atomicIndex;
    for (const auto& size : sizeInfo) {
        *sizeInfos = size;
        sizeInfos++;
    }
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.sizeInfo.infoAddr = sizeInfoAddr;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.sizeInfo.atomicIndex = atomicIndex;

    system("mkdir -p /tmp/adump_coredump_utest");
    DumpCore dumpCore("/tmp/adump_coredump_utest", 0);
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -t"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.global"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.host_kernel_object"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.file_kernel_json"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.file_kernel_object"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.kernel_info"));
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -p .ascend.local.1"));
}

TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_RUNTIME_FUNC_FAILED)
{
    uint32_t type = 5; // CHIP_CLOUD_V2
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(type)).will(returnValue(true));
    rtExceptionInfo exceptionInfo = {0};
    exceptionInfo.streamid = 1;
    exceptionInfo.taskid = 1;
    exceptionInfo.deviceid = 1;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    char fftsAddr[] = "ffts addr";
    int32_t tensor[] = {1, 2, 3, 4, 5, 6};
    float input0[] = {1, 2, 3, 4, 5, 6};
    float output0[] = {2, 4, 6, 8, 10, 12};
    int32_t placehold[] = {1};
    int32_t normalPtr1[] = {10, 20, 30};
    int32_t normalPtr2[] = {40, 50, 60};
    int32_t shapePtr2t3[] = {2, 2, 2, 3, 3, 3};
    int32_t shapePtrPlaceHold[] = {7, 8, 9};
    int32_t shapePtrScalar[] = {123456};
    int32_t workspace[] = {100, 100, 100};
    uint64_t args[22] = {};
    args[0] = reinterpret_cast<uint64_t>(&fftsAddr);
    args[1] = reinterpret_cast<uint64_t>(&tensor);
    args[2] = reinterpret_cast<uint64_t>(&input0);
    args[3] = reinterpret_cast<uint64_t>(&output0);
    args[4] = reinterpret_cast<uint64_t>(&placehold);
    args[5] = reinterpret_cast<uint64_t>(&args[8]);
    args[6] = reinterpret_cast<uint64_t>(&args[10]);
    args[7] = reinterpret_cast<uint64_t>(&workspace);
    args[8] = reinterpret_cast<uint64_t>(&normalPtr1);
    args[9] = reinterpret_cast<uint64_t>(&normalPtr2);
    args[10] = sizeof(uint64_t) * 9;                  // offset of shapePtr(args[19])
    args[11] = 2 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtr2t3 dim(2) and count(1)
    args[12] = 2;                                     // shapePtr2t3 shape[0]
    args[13] = 3;                                     // shapePtr2t3 shape[1]
    args[14] = 2 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtrPlaceHold dim(2) and count(1)
    args[15] = 3;                                     // shapePtrPlaceHold shape[0]
    args[16] = 1;                                     // shapePtrPlaceHold shape[1]
    args[17] = 1 | (1ULL << TENSOR_COUNT_SHIFT_BITS); // shapePtrScalar dim(1) and count(1)
    args[18] = 1;                                     // shapePtrScalar shape[0]
    args[19] = reinterpret_cast<uint64_t>(&shapePtr2t3);
    args[20] = reinterpret_cast<uint64_t>(&shapePtrPlaceHold);
    args[21] = reinterpret_cast<uint64_t>(&shapePtrScalar);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argAddr = args;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argsize = sizeof(args);

    std::vector<uint8_t> dfxInfoValue;
    // ffts addr
    std::vector<uint8_t> fftsAddrDfxInfo;
    WithoutSizeTensor fftsAddrTensor = {
        static_cast<uint16_t>(DfxTensorType::FFTS_ADDRESS) |
        (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS)};
    generateDfxInfo(fftsAddrDfxInfo, fftsAddrTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), fftsAddrDfxInfo.begin(), fftsAddrDfxInfo.end());

    // general tensor
    std::vector<uint8_t> tensorDfxInfo;
    StaticL1PointerTensor generalTensor;
    generalTensor.argsType = static_cast<uint16_t>(DfxTensorType::GENERAL_TENSOR) |
                             (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    generalTensor.size = sizeof(tensor);
    generalTensor.dim = 2;
    generalTensor.shape = {1, 6};
    generateDfxInfo(tensorDfxInfo, generalTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), tensorDfxInfo.begin(), tensorDfxInfo.end());

    // input0
    std::vector<uint8_t> inputDfxInfo;
    StaticL1PointerTensor inputTensor;
    inputTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                           (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    inputTensor.size = sizeof(input0);
    inputTensor.dim = 2;
    inputTensor.shape = {2, 3};
    generateDfxInfo(inputDfxInfo, inputTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), inputDfxInfo.begin(), inputDfxInfo.end());

    // output0
    std::vector<uint8_t> outputDfxInfo;
    StaticL1PointerTensor outputTensor;
    outputTensor.argsType = static_cast<uint16_t>(DfxTensorType::OUTPUT_TENSOR) |
                            (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    outputTensor.size = sizeof(input0);
    outputTensor.dim = 2;
    outputTensor.shape = {3, 2};
    generateDfxInfo(outputDfxInfo, outputTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), outputDfxInfo.begin(), outputDfxInfo.end());

    // placehold
    std::vector<uint8_t> placeholdDfxInfo;
    StaticL1PointerTensor placeholdTensor;
    placeholdTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                               (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS);
    placeholdTensor.size = 0;
    placeholdTensor.dim = 2;
    placeholdTensor.shape = {4, 2};
    generateDfxInfo(placeholdDfxInfo, placeholdTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), placeholdDfxInfo.begin(), placeholdDfxInfo.end());

    // normal pointer
    std::vector<uint8_t> normalPointerDfxInfo;
    L2PointerTensor normalPointerTensor;
    normalPointerTensor.argsType = static_cast<uint16_t>(DfxTensorType::INPUT_TENSOR) |
                                   (static_cast<uint16_t>(DfxPointerType::LEVEL_2_POINTER) << POINTER_TYPE_SHIFT_BITS);
    normalPointerTensor.size = NON_TENSOR_SIZE;
    normalPointerTensor.dataTypeSize = 4;
    generateDfxInfo(normalPointerDfxInfo, normalPointerTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), normalPointerDfxInfo.begin(), normalPointerDfxInfo.end());

    // shape pointer
    std::vector<uint8_t> shapePointerDfxInfo;
    L2PointerTensor shapePointerTensor;
    shapePointerTensor.argsType =
        static_cast<uint16_t>(DfxTensorType::OUTPUT_TENSOR) |
        (static_cast<uint16_t>(DfxPointerType::LEVEL_2_POINTER_WITH_SHAPE) << POINTER_TYPE_SHIFT_BITS);
    shapePointerTensor.size = NON_TENSOR_SIZE;
    shapePointerTensor.dataTypeSize = 4;
    generateDfxInfo(shapePointerDfxInfo, shapePointerTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), shapePointerDfxInfo.begin(), shapePointerDfxInfo.end());

    // workspace
    std::vector<uint8_t> workspaceDfxInfo;
    WithSizeTensor workspaceTensor = {
        static_cast<uint16_t>(DfxTensorType::WORKSPACE_TENSOR) |
            (static_cast<uint16_t>(DfxPointerType::LEVEL_1_POINTER) << POINTER_TYPE_SHIFT_BITS),
        sizeof(workspace)};
    generateDfxInfo(workspaceDfxInfo, workspaceTensor);
    dfxInfoValue.insert(dfxInfoValue.end(), workspaceDfxInfo.begin(), workspaceDfxInfo.end());

    // total dfxInfo
    std::vector<uint8_t> dfxInfo;
    uint16_t dfxInfoLength = static_cast<uint16_t>(dfxInfoValue.size());
    generateDfxByLittleEndian(dfxInfo, sizeof(uint16_t), TYPE_L0_EXCEPTION_DFX);
    generateDfxByLittleEndian(dfxInfo, sizeof(uint16_t), dfxInfoLength);
    dfxInfo.insert(dfxInfo.end(), dfxInfoValue.begin(), dfxInfoValue.end());
    uint8_t* ptr = dfxInfo.data();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxAddr = ptr;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.dfxSize = dfxInfo.size();
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.elfDataFlag = 1;

    // test collect kernel .o .json file
    (void)setenv("ASCEND_CACHE_PATH", ASCEND_CACHE_PATH, 1);
    (void)setenv("ASCEND_CUSTOM_OPP_PATH", ASCEND_CUSTOM_OPP_PATH, 1);
    char binData[] = "BIN_DATA";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.bin = static_cast<rtBinHandle>(binData);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.binSize = sizeof(binData);
    std::string kernelName = "Custom_3ee04b5d550e4239498c29151be6bb5c_mix_aic";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelName = nullptr;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelNameSize = 0;

    rtError_t rtError = -1;
    DumpCore dumpCore("/tmp/adump_coredump_utest", 0);

    MOCKER(memcpy_s).stubs().will(returnValue(EN_ERROR));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入

    MOCKER(rtDebugReadAICore).stubs().will(returnValue(rtError));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入

    MOCKER(rtGetStackBuffer).stubs().will(returnValue(rtError));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入

    MOCKER(rtMemcpy).stubs().will(returnValue(rtError));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入

    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(rtError));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{}); // 入口单次取数改造后由调用方传入

    system("mkdir -p /tmp/adump_coredump_utest");
    ExceptionDumper dumper;
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/tmp/adump_coredump_utest";
    dumpConf.dumpStatus = "on";
    EXPECT_EQ(ADUMP_FAILED, dumper.DumpException(exceptionInfo));
    dumper.ExceptionDumperInit(DumpType::AIC_ERR_DETAIL_DUMP, dumpConf);
    MOCKER_CPP(&DumpCore::DumpCoreFile).stubs().will(returnValue(ADUMP_FAILED));
    EXPECT_EQ(ADUMP_FAILED, dumper.DumpException(exceptionInfo));
    dumper.ExceptionModeDowngrade();
    EXPECT_EQ(ADUMP_FAILED, dumper.DumpException(exceptionInfo));
    system("rm -r /tmp/adump_coredump_utest");
}

// pcie-through 先拷后降级（本 PR 主修复）：拷贝失败 → WARN 降级 + INVALID_DATA_FLAG，
// 不再走"地址非法"报文。桩：rtMemGetInfoByType 成功（预检过）、rtMemcpy 失败、
// 判向命中（SetStubPcieThroughAddrRange 覆盖 args 地址区间）。
TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_PcieThrough_DegradeOnCopyFail)
{
    system("mkdir -p /tmp/adump_coredump_utest");
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, 0x50000000000UL, 0x60000000000UL);
    // 判向查询按当前线程 context 设备执行，与本用例 devId 40 对齐才建表
    SetStubDeviceId(40);
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(5U)).will(returnValue(true));
    rtExceptionInfo exceptionInfo = {0};
    exceptionInfo.streamid = 1;
    exceptionInfo.taskid = 1;
    exceptionInfo.deviceid = 40U;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    // args 落在 pcie-through 区间内（DumpArgsInfo → ProcessGlobalMemory 判向命中）
    // 地址取区间内常量：判向按区间相交，拷贝由桩接管
    // （失败/成功都由 mock 决定，该地址不会真正解引用）。
    static uint64_t pcieArgs[8] = {0};
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argAddr = reinterpret_cast<uint64_t*>(0x51000000000UL);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argsize = sizeof(pcieArgs);
    // nullptr+0 is UB (CI segfault).
    static char kernelNameBuf[] = "test_pcie_kernel";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelName = kernelNameBuf;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelNameSize = sizeof(kernelNameBuf) - 1U;

    DumpCore dumpCore("/tmp/adump_coredump_utest", 40U);
    // 预检成功、拷贝失败：走 DegradePcieThroughInCore（WARN + FAILED → 上层打 INVALID_DATA_FLAG）
    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(rtMemcpy).stubs().will(returnValue(static_cast<rtError_t>(-1)));
    // rtDebugReadAICore 桩对 DCACHE/ICACHE 会 memcpy 参数 srcAddr（即 argsParam_.memAddr = 0x510... 假地址）——不 mock
    // 则未映射地址解引引发段错误（run#9126/9146 根因）； mock 为失败让 cache dump 早退，本用例不关心 cache 段内容。
    MOCKER(rtDebugReadAICore).stubs().will(returnValue(static_cast<rtError_t>(-1)));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{});

    // 降级必须体现在产物上：args 记录的 size 带 INVALID_DATA_FLAG，低位仍是原长度；
    // 它指向的 GLOBAL 段长度等于 argsize 且全为 0（零填充保段）。
    GlobalMemInfo argsInfo{};
    ASSERT_TRUE(FindGlobalMemInfo("/tmp/adump_coredump_utest", DfxTensorType::ARGS, argsInfo));
    EXPECT_NE((argsInfo.size & INVALID_DATA_FLAG), 0U);
    EXPECT_EQ((argsInfo.size & ~INVALID_DATA_FLAG), sizeof(pcieArgs));
    std::vector<uint8_t> argsSection;
    ASSERT_TRUE(ReadCoreSectionByIndex("/tmp/adump_coredump_utest", argsInfo.sectionIndex, argsSection));
    EXPECT_EQ(argsSection.size(), sizeof(pcieArgs));
    size_t nonzeroBytes = 0U;
    for (const uint8_t byte : argsSection) {
        nonzeroBytes += (byte == 0U) ? 0U : 1U;
    }
    EXPECT_EQ(nonzeroBytes, 0U);

    GlobalMockObject::verify();
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U);
    SetStubDeviceId(0); // 还原桩设备号，避免污染同线程后续用例
    system("rm -r /tmp/adump_coredump_utest");
}

// pcie-through 拷贝成功：正常数据落 section，不打 INVALID_DATA_FLAG（无"先拷后降级"回归）。
TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_PcieThrough_CopySuccess)
{
    system("mkdir -p /tmp/adump_coredump_utest");
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 1U, 0x50000000000UL, 0x60000000000UL);
    // 判向查询按当前线程 context 设备执行，与本用例 devId 40 对齐才建表
    SetStubDeviceId(40);
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().with(outBound(5U)).will(returnValue(true));
    rtExceptionInfo exceptionInfo = {0};
    exceptionInfo.streamid = 1;
    exceptionInfo.taskid = 1;
    exceptionInfo.deviceid = 40U;
    exceptionInfo.expandInfo.type = RT_EXCEPTION_AICORE;
    // 同上：地址取区间内常量，拷贝桩返回成功（数据内容不校验）。
    static uint64_t pcieArgs[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argAddr = reinterpret_cast<uint64_t*>(0x51000000000UL);
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.argsize = sizeof(pcieArgs);
    static char kernelNameBuf2[] = "test_pcie_kernel";
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelName = kernelNameBuf2;
    exceptionInfo.expandInfo.u.aicoreInfo.exceptionArgs.exceptionKernelInfo.kernelNameSize =
        sizeof(kernelNameBuf2) - 1U;

    DumpCore dumpCore("/tmp/adump_coredump_utest", 40U);
    MOCKER(rtMemGetInfoByType).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(rtMemcpy).stubs().will(returnValue(RT_ERROR_NONE));
    MOCKER(rtDebugReadAICore).stubs().will(returnValue(static_cast<rtError_t>(-1)));
    dumpCore.DumpCoreFile(exceptionInfo, ExceptionRegInfo{});
    EXPECT_EQ(0, system("readelf /tmp/adump_coredump_utest/*.core -t"));
    GlobalMockObject::verify();
    SetStubPcieThroughAddrRange(RT_ERROR_NONE, 0U, 0U, 0U);
    SetStubDeviceId(0); // 还原桩设备号，避免污染同线程后续用例
    system("rm -r /tmp/adump_coredump_utest");
}

TEST_F(DUMP_CORE_UTEST, TEST_CORE_DUMP_CAN_NOT_OFF)
{
    ExceptionDumper dumper;
    DumpConfig dumpConf;
    dumpConf.dumpPath = "/tmp/adump_coredump_utest";
    dumpConf.dumpStatus = "on";
    EXPECT_EQ(false, dumper.GetCoredumpStatus());
    EXPECT_EQ(ADUMP_SUCCESS, dumper.ExceptionDumperInit(DumpType::AIC_ERR_DETAIL_DUMP, dumpConf));
    EXPECT_EQ(true, dumper.GetCoredumpStatus());
    dumpConf.dumpStatus = "off";
    EXPECT_EQ(ADUMP_SUCCESS, dumper.ExceptionDumperInit(DumpType::AIC_ERR_DETAIL_DUMP, dumpConf));
    EXPECT_EQ(true, dumper.GetCoredumpStatus());
}
