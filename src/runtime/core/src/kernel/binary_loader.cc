/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "binary_loader.hpp"
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include "error_message_manage.hpp"
#include "elf.hpp"
#include "enum_desc.hpp"
#include "runtime.hpp"
#include "utils.h"
#include "program.hpp"
#include "context.hpp"
#include "json_parse.hpp"

namespace cce {
namespace runtime {
constexpr uint32_t LOAD_OPTION_LAZY_LOAD_ENABLE = 1U;
constexpr uint32_t LOAD_OPTION_LAZY_LOAD_DISABLE = 0U;

static std::set<std::string> g_soNameCache;
static std::mutex g_soNameCacheMutex;

BinaryLoader::BinaryLoader(const char_t* const binPath, const rtLoadBinaryConfig_t* const optionalCfg)
    : loadOptions_(optionalCfg)
{
    this->binPath_ = std::string(binPath);
    this->isLoadFromFile_ = true;
}

BinaryLoader::BinaryLoader(const void* const data, const uint64_t length, const rtLoadBinaryConfig_t* const optionalCfg)
    : loadOptions_(optionalCfg), binarySize_(static_cast<uint64_t>(length))
{
    this->binaryBuffer_ = const_cast<void*>(data);
}

static uint32_t ConvertMagic(const std::string& magicStr)
{
    if (magicStr == "RT_DEV_BINARY_MAGIC_ELF") {
        return RT_DEV_BINARY_MAGIC_ELF;
    } else if (magicStr == "RT_DEV_BINARY_MAGIC_ELF_AICUBE") {
        return RT_DEV_BINARY_MAGIC_ELF_AICUBE;
    } else if (
        (magicStr == "RT_DEV_BINARY_MAGIC_ELF_AIVEC") || (magicStr == "FFTS_BINARY_MAGIC_ELF_MIX_AIC") ||
        (magicStr == "FFTS_BINARY_MAGIC_ELF_MIX_AIV")) {
        return RT_DEV_BINARY_MAGIC_ELF_AIVEC;
    } else {
        RT_LOG(
            RT_LOG_ERROR,
            "Invalid magic=%s, supported values=[RT_DEV_BINARY_MAGIC_ELF, RT_DEV_BINARY_MAGIC_ELF_AICUBE, "
            "RT_DEV_BINARY_MAGIC_ELF_AIVEC, FFTS_BINARY_MAGIC_ELF_MIX_AIC, FFTS_BINARY_MAGIC_ELF_MIX_AIV].",
            magicStr.c_str());
        return 0U;
    }
}

static uint32_t ParseMagic(const nlohmann::json& kernelJson)
{
    if (kernelJson.find("magic") == kernelJson.end()) {
        RT_LOG(RT_LOG_ERROR, "Magic not found in json file");
        return 0U;
    }

    try {
        const auto& magicStr = kernelJson["magic"].get<std::string>();
        return ConvertMagic(magicStr);
    } catch (nlohmann::json::exception& e) {
        RT_LOG(RT_LOG_ERROR, "Invalid magic in json file, because %s.", e.what());
        return 0U;
    }
}

static void ParseInterCrossSync(const nlohmann::json& kernelJson, ElfProgram* const prog)
{
    if (kernelJson.contains("intercoreSync") && kernelJson["intercoreSync"] == 1U) {
        RT_LOG(RT_LOG_DEBUG, "support inter core sync");
        prog->SetIsSupportInterCoreSync(true);
    }
}

static rtError_t ParseDebugOptions(const nlohmann::json& kernelJson)
{
    if (kernelJson.find("debugOptions") == kernelJson.end()) {
        return RT_ERROR_NONE;
    }
    try {
        const auto& debugOptions = kernelJson["debugOptions"].get<std::string>();
        if (debugOptions.find("printf") != std::string::npos) {
            RT_LOG(
                RT_LOG_ERROR, "Kernel debug option 'printf' is not supported, debugOptions=[%s]", debugOptions.c_str());
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1006, "Parsing the operator binary debug options",
                RtFmtMsg("debugOptions=%s", debugOptions.c_str()),
                "The current binary loading path does not support the printf debug option");
            return RT_ERROR_FEATURE_NOT_SUPPORT;
        }
    } catch (nlohmann::json::exception& e) {
        RT_LOG(RT_LOG_ERROR, "Invalid debugOptions in json file, because %s.", e.what());
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1003, "Parsing the operator binary debug options", kernelJson["debugOptions"].dump(),
            "debugOptions", "a JSON string");
        return RT_ERROR_INVALID_VALUE;
    }

    return RT_ERROR_NONE;
}

rtError_t BinaryLoader::ParseLoadOptions()
{
    if (loadOptions_ == nullptr) {
        RT_LOG(RT_LOG_DEBUG, "Load options is empty, no need to parse.");
        return RT_ERROR_NONE;
    }
    if (loadOptions_->options == nullptr) {
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1004, "Parsing the loading options of the operator binary data", "options->options");
        return RT_ERROR_INVALID_VALUE;
    }

    for (size_t idx = 0U; idx < loadOptions_->numOpt; idx++) {
        const rtLoadBinaryOption optionId = loadOptions_->options[idx].optionId;
        if (optionId == RT_LOAD_BINARY_OPT_LAZY_LOAD) {
            const uint32_t lazyLoadCfg = loadOptions_->options[idx].value.isLazyLoad;
            if (lazyLoadCfg == LOAD_OPTION_LAZY_LOAD_ENABLE) { // lazy load
                isLazyLoad_ = true;
            } else if (lazyLoadCfg == LOAD_OPTION_LAZY_LOAD_DISABLE) {
                isLazyLoad_ = false;
            } else {
                RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                    ErrorCode::EE1003, "Parsing the loading options of the operator binary data", lazyLoadCfg,
                    RtFmtMsg("options->options[%zu].value.isLazyLoad", idx), "{0, 1}");
                return RT_ERROR_INVALID_VALUE;
            }
            RT_LOG(RT_LOG_DEBUG, "Parse binary load option isLazyLoad=%u", lazyLoadCfg);
        } else if (optionId == RT_LOAD_BINARY_OPT_MAGIC) {
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                isLoadFromFile_, RT_ERROR_INVALID_VALUE, "Parsing the loading options of the operator binary data",
                RtFmtMsg("ACL_RT_BINARY_LOAD_OPT_MAGIC(%d)", static_cast<int32_t>(optionId)),
                RtFmtMsg("options->options[%zu].type", idx),
                RtFmtMsg(
                    "{ACL_RT_BINARY_LOAD_OPT_LAZY_LOAD(%d), ACL_RT_BINARY_LOAD_OPT_CPU_KERNEL_MODE(%d)}",
                    static_cast<int32_t>(RT_LOAD_BINARY_OPT_LAZY_LOAD),
                    static_cast<int32_t>(RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE)));
            const uint32_t magic = loadOptions_->options[idx].value.magic;
            COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
                (magic != RT_DEV_BINARY_MAGIC_ELF) && (magic != RT_DEV_BINARY_MAGIC_ELF_AICUBE) &&
                    (magic != RT_DEV_BINARY_MAGIC_ELF_AIVEC),
                RT_ERROR_INVALID_VALUE, "Parsing the loading options of the operator binary data",
                RtFmtMsg("%#x", magic), RtFmtMsg("options->options[%zu].value.magic", idx),
                RtFmtMsg(
                    "{ACL_RT_BINARY_MAGIC_ELF_AICORE(%#x), ACL_RT_BINARY_MAGIC_ELF_CUBE_CORE(%#x), "
                    "ACL_RT_BINARY_MAGIC_ELF_VECTOR_CORE(%#x)}",
                    RT_DEV_BINARY_MAGIC_ELF, RT_DEV_BINARY_MAGIC_ELF_AICUBE, RT_DEV_BINARY_MAGIC_ELF_AIVEC));
            magic_ = magic;
            RT_LOG(RT_LOG_DEBUG, "Parse binary load option magic=%#x", magic);
        } else if (optionId == RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE) {
            const rtError_t ret = SetCpuBinInfo(loadOptions_->options[idx].value);
            ERROR_RETURN(ret, "set cpu bin info failed! ret=%#x", ret);
        } else {
            RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
                ErrorCode::EE1003, "Parsing the loading options of the operator binary data",
                (optionId == RT_LOAD_BINARY_OPT_MAX) ? "LOAD_BINARY_OPT_MAX(4)" :
                                                       RtFmtMsg("UNKNOWN(%d)", static_cast<int32_t>(optionId)),
                RtFmtMsg("options->options[%zu].type", idx),
                RtFmtMsg(
                    "[%d, %d)", static_cast<int32_t>(RT_LOAD_BINARY_OPT_LAZY_LOAD),
                    static_cast<int32_t>(RT_LOAD_BINARY_OPT_MAX)));
            return RT_ERROR_INVALID_VALUE;
        }
    }

    return RT_ERROR_NONE;
}

std::string BinaryLoader::GenerateSoNameFromData()
{
    const size_t hashSize = binarySize_ > 1024UL ? 1024UL : binarySize_;
    const uint64_t hash = GetQuickHash(binaryBuffer_, hashSize);

    std::string soName = std::to_string(hash) + "_" + std::to_string(binarySize_);
    std::lock_guard<std::mutex> lock(g_soNameCacheMutex);

    if (g_soNameCache.find(soName) != g_soNameCache.end()) {
        const uint64_t fullHash = GetQuickHash(binaryBuffer_, binarySize_);
        soName = std::to_string(fullHash) + "_" + std::to_string(binarySize_);
    }

    (void)g_soNameCache.insert(soName);
    return soName + ".so";
}

rtError_t BinaryLoader::SetCpuBinInfo(const rtLoadBinaryOptionValue_t& option)
{
    const int32_t mode = option.cpuKernelMode;
    // 0, 1 user for load from file
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (isLoadFromFile_ && (mode != 0) && (mode != 1)), RT_ERROR_INVALID_VALUE,
        "Setting the binary loading information of an AI CPU operator", mode, "cpuKernelMode", "{0, 1}");
    // 2 only user for load from data
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        !isLoadFromFile_ && (mode != 2), RT_ERROR_INVALID_VALUE,
        "Setting the binary loading information of an AI CPU operator", mode, "cpuKernelMode", "2");
    switch (mode) {
        case 0: // 0: only need .json
        case 1: // 1: need .so and .json
            binPath_ = GetFilePathByExtension(binPath_, ".so");
            soName_ = GetFileName(binPath_);
            break;
        case 2: // 2: load form data
            binPath_ = "";
            soName_ = GenerateSoNameFromData();
            break;
        default:
            // mode range only support [0, 1, 2]
            RT_LOG_OUTER_MSG_INVALID_PARAM_WITH_DESC(
                "Setting the binary loading information of an AI CPU operator", mode, "[0, 2]");
            return RT_ERROR_INVALID_VALUE;
    }

    isLoadCpu_ = true;
    cpuKernelMode_ = mode;

    RT_LOG(
        RT_LOG_DEBUG, "set cpu bin info, binPath_=[%s], soName=[%s], mode=%d", binPath_.c_str(), soName_.c_str(), mode);

    return RT_ERROR_NONE;
}

rtError_t BinaryLoader::ReadBinaryFile()
{
    binRealPath_ = RealPath(binPath_);
    if (binRealPath_.empty()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1012, "Read binary file", binPath_, "binPath",
            RtFmtMsg("Path %s cannot be accessed", binPath_.c_str()));
        return RT_ERROR_INVALID_VALUE;
    }

    RT_LOG(RT_LOG_DEBUG, "Binary file path, binPath=[%s], binRealPath=[%s]", binPath_.c_str(), binRealPath_.c_str());
    char_t* buffer;
    const rtError_t ret = Runtime::Instance()->GetKernelBinByFileName(binRealPath_.c_str(), &buffer, &binarySize_);
    binaryBuffer_ = static_cast<void*>(buffer);
    if (ret != RT_ERROR_NONE) {
        return RT_ERROR_INVALID_VALUE;
    }

    return RT_ERROR_NONE;
}

rtError_t BinaryLoader::ParseKernelJsonFile(ElfProgram* const prog) const
{
    nlohmann::json kernelJsonObj;
    std::string jsonFileRealPath;
    rtError_t error = GetJsonObj(binRealPath_, jsonFileRealPath, kernelJsonObj);
    if (error != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_WARNING, "kernel json does not exist. bin=[%s]", binRealPath_.c_str());
        return RT_ERROR_NONE;
    }

    ParseInterCrossSync(kernelJsonObj, prog);

    error = ParseDebugOptions(kernelJsonObj);
    ERROR_RETURN(error, "Parse debug options failed, json=[%s]", jsonFileRealPath.c_str());

    rtKernelAttrType kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);
    /* jsonMagic > optionMagic > defaultMagic */
    const uint32_t jsonMagic = ParseMagic(kernelJsonObj);
    if (jsonMagic != 0U) {
        kernelAttrType = Runtime::Instance()->Magic2KernelAttrType(jsonMagic);
        if (kernelAttrType != static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)) {
            prog->SetElfMagic(jsonMagic);
            prog->SetDefaultKernelAttrType(kernelAttrType);
            RT_LOG(
                RT_LOG_INFO, "Load binary from file, jsonMagic=%u, kernelAttrType=%s", jsonMagic,
                KernelAttrTypeToString(kernelAttrType).c_str());
            return RT_ERROR_NONE;
        }
    }

    const uint32_t optionMagic = magic_;
    if (optionMagic == 0U) {
        kernelAttrType = Runtime::Instance()->GetDefaultKernelAttrType();
        prog->SetDefaultKernelAttrType(kernelAttrType);
        RT_LOG(RT_LOG_INFO, "Load binary from file, kernelAttrType=%s", KernelAttrTypeToString(kernelAttrType).c_str());
        return RT_ERROR_NONE;
    }

    RT_LOG(
        RT_LOG_INFO, "Load binary from file, optionMagic=%u, kernelAttrType=%s", optionMagic,
        KernelAttrTypeToString(kernelAttrType).c_str());

    prog->SetElfMagic(optionMagic);
    return RT_ERROR_NONE;
}

ElfProgram* BinaryLoader::LoadFromFile()
{
    rtError_t ret = ReadBinaryFile();
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Read binary file failed, binPath=%s, retCode=%#x.", binPath_.c_str(),
            static_cast<uint32_t>(ret));
        return nullptr;
    }

    rtKernelAttrType kernelAttrType = Runtime::Instance()->GetDefaultKernelAttrType();
    // If user give the specified magic param, use to set the kernelAttrType.
    if (magic_ != 0) {
        kernelAttrType = Runtime::Instance()->Magic2KernelAttrType(magic_);
        if (kernelAttrType == static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)) {
            kernelAttrType = Runtime::Instance()->GetDefaultKernelAttrType();
        }
    }

    ElfProgram* prog = new (std::nothrow) ElfProgram(kernelAttrType);
    if (prog == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ElfProgram), "new");
        char_t* buffer = RtPtrToPtr<char_t*, void*>(binaryBuffer_);
        DELETE_A(buffer);
        return nullptr;
    }
    RT_LOG(RT_LOG_INFO, "New ElfProgram ok, Runtime_alloc_size %zu bytes", sizeof(ElfProgram));

    ret = prog->Register(binaryBuffer_, static_cast<uint64_t>(binarySize_), true);
    if (ret != RT_ERROR_NONE) {
        RT_LOG_CALL_MSG(ERR_MODULE_GE, "Program register failed, retCode=%#x.", static_cast<uint32_t>(ret));
        delete prog;
        return nullptr;
    }

    ret = ParseKernelJsonFile(prog);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "Parse kernel json file failed, ret=%#x", ret);
        delete prog;
        return nullptr;
    }
    return prog;
}

PlainProgram* BinaryLoader::LoadCpuKernelFromFile()
{
    PlainProgram* prog = nullptr;
    switch (cpuKernelMode_) {
        case 0:
            // RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE=0
            // 表示只加载json，自研算子仅需要加载json。做成自定义一样，自行检查是否已加载
            prog = LoadCpuMode0Program();
            break;
        case 1:
            // RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE=1  表示加载cpu so&json。
            // 并会读取配套同名json文件描述cpu算子信息func name和opType.
            prog = LoadCpuMode1Program();
            break;
        default:
            break;
    }

    return prog;
}

PlainProgram* BinaryLoader::LoadCpuKernelFromData()
{
    PlainProgram* prog = new (std::nothrow) PlainProgram(RT_KERNEL_REG_TYPE_CPU, RT_KERNEL_ATTR_TYPE_AICPU);
    if (prog == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(PlainProgram), "new");
        return nullptr;
    }

    prog->RegCpuProgInfo(binaryBuffer_, binarySize_, soName_, cpuKernelMode_, isLoadFromFile_);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    if ((curCtx != nullptr) && (curCtx->Device_() != nullptr) && curCtx->Device_()->IsAicpuDfxSupport()) {
        prog->SetHasPrintfTlv(ParseAicpuSoForPrintfTlv());
    }
    const rtError_t ret = Runtime::Instance()->AddProgramToPool(prog);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "add program to pool failed, ret=%#x", ret);
        DELETE_O(prog);
        return nullptr;
    }
    return prog;
}

ElfProgram* BinaryLoader::LoadFromData() const
{
    rtKernelAttrType kernelAttrType = Runtime::Instance()->GetDefaultKernelAttrType();
    // If user give the specified magic param, use to set the kernelAttrType.
    if (magic_ != 0) {
        kernelAttrType = Runtime::Instance()->Magic2KernelAttrType(magic_);
        if (kernelAttrType == static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)) {
            kernelAttrType = Runtime::Instance()->GetDefaultKernelAttrType();
        }
    }

    ElfProgram* prog = new (std::nothrow) ElfProgram(kernelAttrType);
    if (prog == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(ElfProgram), "new");
        return nullptr;
    }
    RT_LOG(
        RT_LOG_INFO, "New ElfProgram ok, magic=%u, kernelAttrType=%s, Runtime_alloc_size=%zu bytes", magic_,
        KernelAttrTypeToString(kernelAttrType).c_str(), sizeof(ElfProgram));

    if (magic_ != 0) {
        prog->SetElfMagic(magic_);
    }
    const rtError_t ret = prog->Register(binaryBuffer_, static_cast<uint64_t>(binarySize_));
    if (ret != RT_ERROR_NONE) {
        RT_LOG_CALL_MSG(ERR_MODULE_GE, "Program register failed, retCode=%#x.", static_cast<uint32_t>(ret));
        delete prog;
        return nullptr;
    }

    return prog;
}

ElfProgram* BinaryLoader::LoadProgram()
{
    if (isLoadFromFile_) {
        return LoadFromFile();
    }

    return LoadFromData();
}

PlainProgram* BinaryLoader::ParseJsonAndRegisterCpuKernel()
{
    PlainProgram* prog = new (std::nothrow) PlainProgram(RT_KERNEL_REG_TYPE_CPU, RT_KERNEL_ATTR_TYPE_AICPU);
    if (prog == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(PlainProgram), "new");
        return nullptr;
    }
    RT_LOG(RT_LOG_INFO, "New PlainProgram ok, Runtime_alloc_size %zu bytes", sizeof(PlainProgram));

    std::string jsonFilePath = GetFilePathByExtension(binPath_, ".json");
    std::string jsonFileRealPath;
    nlohmann::json jsonObj;
    rtError_t ret = GetJsonObj(jsonFilePath, jsonFileRealPath, jsonObj);
    if (ret != RT_ERROR_NONE) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1012, "Parse kernel json file", jsonFilePath, "jsonFilePath",
            RtFmtMsg("Path %s cannot be accessed or file format is incorrect", jsonFilePath.c_str()));
        DELETE_O(prog);
        return nullptr;
    }

    std::vector<CpuKernelInfo> kernelInfos;
    GetCpuKernelFromJson(jsonObj, kernelInfos);

    ret = prog->RegisterCpuKernel(kernelInfos);
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "register cpu kernel failed, ret=%#x", ret);
        DELETE_O(prog);
        return nullptr;
    }
    return prog;
}

// RT_LOAD_BINARY_OPT_CPU_KERNEL_MODE=0  表示只加载json，自研算子仅需要加载json。做成自定义一样，自行检查是否已加载
PlainProgram* BinaryLoader::LoadCpuMode0Program()
{
    PlainProgram* prog = ParseJsonAndRegisterCpuKernel();
    if (prog == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Parse json and register cpu kernel failed");
        return nullptr;
    }

    return prog;
}

PlainProgram* BinaryLoader::LoadCpuMode1Program()
{
    rtError_t ret = ReadBinaryFile();
    if (ret != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Read binary file failed, binPath=%s, retCode=%#x.", binPath_.c_str(),
            static_cast<uint32_t>(ret));
        return nullptr;
    }

    char_t* buffer = RtPtrToPtr<char_t*, void*>(binaryBuffer_);
    PlainProgram* prog = ParseJsonAndRegisterCpuKernel();
    if (prog == nullptr) {
        RT_LOG(RT_LOG_ERROR, "Parse json and register cpu kernel failed");
        DELETE_A(buffer); // 如果prog为空，无法释放，此处需要显示释放
        return nullptr;
    }

    prog->RegCpuProgInfo(binaryBuffer_, binarySize_, soName_, cpuKernelMode_, isLoadFromFile_);
    prog->SetBinPath(binRealPath_);

    Context* const curCtx = Runtime::Instance()->CurrentContext();
    if ((curCtx != nullptr) && (curCtx->Device_() != nullptr) && curCtx->Device_()->IsAicpuDfxSupport()) {
        prog->SetHasPrintfTlv(ParseAicpuSoForPrintfTlv());
    }

    return prog;
}

rtError_t BinaryLoader::LoadNonCpu(Program** prog)
{
    // check runtime instance for inner calls
    NULL_PTR_RETURN_MSG(Runtime::Instance(), RT_ERROR_INSTANCE_NULL);

    *prog = nullptr;
    if (!isLoadFromFile_) {
        // Reject malformed ELF headers before allocating or copying the full binary.
        NULL_PTR_RETURN_MSG(binaryBuffer_, RT_ERROR_INVALID_VALUE);
        COND_RETURN_AND_MSG_OUTER(
            binarySize_ < sizeof(Elf64_External_Ehdr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Loading the operator binary data", "length", "Binary data is shorter than an ELF64 header");
        const uint8_t* const ident = static_cast<const uint8_t*>(binaryBuffer_);
        COND_RETURN_AND_MSG_OUTER(
            (ident[0] != 0x7FU) || (ident[1] != 'E') || (ident[2] != 'L') || (ident[3] != 'F'), RT_ERROR_INVALID_VALUE,
            ErrorCode::EE1017, "Loading the operator binary data", "data", "invalid ELF magic");
        COND_RETURN_AND_MSG_OUTER(
            ident[EI_CLASS] != ELFCLASS64, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Loading the operator binary data", "data", "Only ELF64 binary data is supported");
    }

    // 1. Load binary file or data, parse elf, get the original kernel symbols and attributes.
    ElfProgram* program = LoadProgram();
    NULL_PTR_RETURN_MSG(program, RT_ERROR_INVALID_VALUE);

    // 2. Register all the kernels to kernel table in program
    rtError_t error = program->UnifiedKernelRegister();
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Register kernel failed, program_id=%u, retCode=%#x.", program->Id_(),
            static_cast<uint32_t>(error));
        delete program;
        return error;
    }

    // 3. If not lazy load, copy the kernels to the device
    program->SetIsLazyLoad(isLazyLoad_);
    program->SetIsNewBinaryLoadFlow(true);
    *prog = program;

    return RT_ERROR_NONE;
}

rtError_t BinaryLoader::LoadCpu(Program** prog)
{
    *prog = nullptr;
    PlainProgram* curProg = nullptr;
    if (isLoadFromFile_) {
        curProg = LoadCpuKernelFromFile();
    } else {
        curProg = LoadCpuKernelFromData();
    }

    NULL_PTR_RETURN_MSG(curProg, RT_ERROR_INVALID_VALUE);

    // 对于load from data的注册方式只做cpu so buff的H2D落盘没有soName，会hash一个值，所以需要在program handle中记录
    // rtsRegisterCpuFunc注册的时候，从program handle中获取注册到kernel handle中
    curProg->SetSoName(soName_);
    curProg->SetIsNewBinaryLoadFlow(true);
    *prog = curProg;

    return RT_ERROR_NONE;
}

rtError_t BinaryLoader::Load(Program** prog)
{
    const rtError_t ret = ParseLoadOptions();
    if (ret != RT_ERROR_NONE) {
        RT_LOG(RT_LOG_ERROR, "parse load options failed, ret=%#x", ret);
        return ret;
    }

    if (isLoadCpu_) {
        return LoadCpu(prog);
    }

    return LoadNonCpu(prog);
}

bool BinaryLoader::ParseAicpuSoForPrintfTlv() const
{
    bool hasPrintf = false;
    const rtError_t ret = CheckAicpuSoPrintfTlv(binaryBuffer_, binarySize_, hasPrintf);
    if (ret != RT_ERROR_NONE) {
        return false;
    }
    return hasPrintf;
}
} // namespace runtime
} // namespace cce
