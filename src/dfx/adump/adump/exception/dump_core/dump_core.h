/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef DUMP_CORE_H
#define DUMP_CORE_H

#include <vector>
#include <string>
#include <memory>
#include "runtime/base.h"
#include "dump_args.h"
#include "dump_ELF.h"
#include "dump_common.h"
#include "coredump_register_interface.h"
#include "adump_platform_api.h"
#include "kernel_symbol_locator.h"
#include "inner_kernel.h"

namespace Adx {
constexpr uint16_t CORE_ID_BIT_MAP_SIZE = 64;
constexpr uint64_t JSON_SUFFIX_LEN = 5; // length of ".json"
constexpr uint32_t SOC_VERSION_SIZE = 50U;
constexpr uint32_t MAX_DIM_SIZE = 25U;
const std::string DEFAULT_KERNEL_NAME("unknow_kernel");

class DumpCore {
public:
    explicit DumpCore(const std::string& path, uint32_t devId) : path_(path), devId_(devId){};
    ~DumpCore() = default;
    // regInfo 由调用链入口单次取数传入（符号化与寄存器 dump 共用）；
    // coreNum=0/空指针时跳过符号化，寄存器 dump 走空表。
    int32_t DumpCoreFile(const rtExceptionInfo& exception, const ExceptionRegInfo& regInfo);
    // 寄存器 dump 入口，两者仅记录条目宽度不同：标准(RegInfo, value 16B) / 加宽(RegInfoWide, value 32B)。
    // 与平台无关，表选取与读取通道由平台注册的 RegisterType 决定。
    void DumpStdRegRegister(uint8_t coreType, uint16_t coreId);
    void DumpWideRegRegister(uint8_t coreType, uint16_t coreId);

private:
    struct CacheParam {
        uint8_t coreType;
        uint16_t coreId;
        uint64_t memSize;
        uint64_t memAddr;
        uint32_t sectionIndex;
        rtDebugMemoryType_t cacheType;
        CacheParam() : coreType(0), coreId(0), memSize(0), memAddr(0), sectionIndex(0), cacheType(RT_MEM_TYPE_MAX) {}
        CacheParam(uint8_t type, uint16_t id, uint64_t size, uint64_t addr, uint32_t index, rtDebugMemoryType_t memType)
            : coreType(type), coreId(id), memSize(size), memAddr(addr), sectionIndex(index), cacheType(memType)
        {}
    };

    void DumpCoreInfo(uint32_t devId);

    void DumpGlobalMemory(const rtExceptionInfo& exception, const ExceptionRegInfo& regInfo);
    int32_t ProcessGlobalMemory(GlobalMemInfo& memInfo, std::vector<GlobalMemInfo>& memInfoList, bool checkAddr = true);
    void DumpArgsInfo(const rtExceptionArgsInfo_t& exceptionArgsInfo, std::vector<GlobalMemInfo>& memInfoList);
    void DumpInput(const DumpArgs& args, std::vector<GlobalMemInfo>& memInfoList);
    void DumpTensorBuffer(const DumpArgs& args, std::vector<GlobalMemInfo>& memInfoList);
    void DumpWorkSpace(const DumpArgs& args, std::vector<GlobalMemInfo>& memInfoList);
    void DumpStack(const rtBinHandle& binHandle, std::vector<GlobalMemInfo>& memInfoList);
    void DumpCoreStack(
        const rtBinHandle& binHandle, const uint8_t coreType, const uint16_t coreId, bool checkAddr,
        const rtStackType_t rtStackType, DfxTensorType dumpStackType, std::vector<GlobalMemInfo>& memInfoList);
    void DumpHostKernelBin(const rtExceptionKernelInfo_t& kernelInfo);
    void DumpDeviceKernelBin(const rtExceptionKernelInfo_t& kernelInfo, std::vector<GlobalMemInfo>& memInfoList);
    void DumpHostFile(const rtExceptionArgsInfo_t& argsInfo);
    void DumpHostFile(const std::string& filePath, uint32_t sectionType, const std::string& sectionName);
    void DumpKernelInfo(const std::string& kernelName);
    void DumpGlobalAuxInfo(const std::vector<GlobalMemInfo>& memInfoList);
    int32_t D2HMemcpyWithCheck(const GlobalMemInfo& memInfo, std::string& data) const;
    int32_t D2HMemcpyWithNoCheck(const GlobalMemInfo& memInfo, std::string& data) const;
    void DumpResourceInit();
    void DumpLocalMemory(uint8_t coreType, uint16_t coreId);
    void DumpCache(
        uint8_t coreType, uint16_t coreId, const std::string& sectionName, std::vector<LocalMemInfo>& localMemInfoList);
    void DumpCache(
        uint8_t coreType, uint16_t coreId, const CacheParam& cacheParam, const std::string& sectionName,
        std::vector<LocalMemInfo>& localMemInfoList);
    void DumpBuffer(
        uint8_t coreType, uint16_t coreId, const std::string& sectionName, std::vector<LocalMemInfo>& localMemInfoList);
    void DumpLocalAuxInfo(const std::string& coreIdStr, std::vector<LocalMemInfo>& localMemInfoList);
    void DumpRegister(uint8_t coreType, uint16_t coreId);
    // 寄存器 dump 主流程：V2/V4 仅记录条目宽度不同（RegInfo 16 字节 / RegInfoWide 32 字节 value），
    // 表的选取、读取通道与错误寄存器处理完全一致，故共用此模板。
    template <typename T>
    void DumpRegisterImpl(uint8_t coreType, uint16_t coreId);
    bool DumpReadDebugAICoreRegister(
        uint8_t coreType, uint16_t coreId, RegisterType regType, const RegisterTable& table,
        std::vector<uint8_t>& data) const;
    std::string FormatRegisterData(const uint8_t* valAddr, uint8_t valSize) const;
    template <typename T>
    void DumpDebugRegisterImpl(
        uint8_t coreType, uint16_t coreId, RegisterType regType, const std::vector<RegisterTable>& tables,
        std::vector<T>& regData) const;
    template <typename T>
    void DumpErrorRegisterImpl(
        uint8_t coreType, uint16_t coreId, const std::vector<ErrorRegisterTable>& tables,
        std::vector<T>& regData) const;
    uint16_t ConvertCoreId(uint8_t coreType, uint16_t coreId) const;
    void SaveCoreFile(const rtExceptionInfo& exception);
    std::string path_;
    uint32_t devId_;
    ELF::DumpELF coreFile_;
    std::vector<uint16_t> aiCoreIds_;
    std::vector<uint16_t> aiVectorCoreIds_;
    BufferSize bufferSize_{};

    CacheParam binParam_;
    CacheParam argsParam_;
    CacheParam tilingDataParam_;
    std::vector<CacheParam> stackParamList_;
    ExceptionRegInfo exceptionRegInfo_{};
    std::shared_ptr<RegisterInterface> register_;
};
} // namespace Adx
#endif
