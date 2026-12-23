/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "common/api_enum_log.hpp"
#include "kernel.hpp"
#include "runtime/base.h"
#include "program_common.hpp"
#include "npu_driver.hpp"
#include <thread>
#include "securec.h"
#include "context.hpp"
#include "drv/driver.hpp"
#include "aicpu_c.hpp"
#include "runtime.hpp"
#include "elf.hpp"
#include "printf.hpp"
#include "aicpu_dfx.hpp"
#include "error_message_manage.hpp"
#include "utils.h"
#include <vector>
#include <string>
#include <map>
#include "base.hpp"
#include "elf.hpp"
#include "osal.hpp"
#include "stream_factory.hpp"
#include "enum_desc.hpp"

namespace cce {
namespace runtime {
namespace {
constexpr uint32_t AICORE_END_INSTRUCTION = 0x41600000U;
constexpr uint32_t AICORE_BREAK_INSTRUCTION = 0x41800000U;
constexpr uint32_t AICORE_INSTRUCTION_SIZE = sizeof(uint32_t);
} // namespace

static rtError_t AllocAndCopyHbmBufImpl(
    const Device* const dev, const void* const hostBuf, const size_t bufSize, void** const devBuf,
    std::vector<void*>& allocMem, const char* const copyOperation)
{
    const uint32_t devId = dev->Id_();
    Driver* const drv = dev->Driver_();
    rtError_t ret =
        drv->DevMemAllocWithBackupFlag(devBuf, bufSize, RT_MEMORY_HBM, devId, DevMemBackupType::SNAPSHOT_NO_BACKUP);
    ERROR_RETURN(
        ret, "DevMemAlloc failed, deviceId=%u, size=%zu, ret=%#x.", devId, bufSize, static_cast<uint32_t>(ret));
    allocMem.push_back(*devBuf);

    ret = drv->MemCopySync(*devBuf, bufSize, hostBuf, bufSize, RT_MEMCPY_HOST_TO_DEVICE);
    COND_PROC(
        (ret == RT_ERROR_DRV_NOT_SUPPORT) && (copyOperation != nullptr),
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1016, copyOperation, "The driver does not support synchronous host-to-device memory copy"));
    COND_PROC_RETURN_ERROR(
        ret != RT_ERROR_NONE, ret, (drv->DevMemFree(*devBuf, devId), *devBuf = nullptr, allocMem.pop_back()),
        "MemCopySync H2D failed, deviceId=%u, size=%zu, ret=%#x.", devId, bufSize, static_cast<uint32_t>(ret));
    return RT_ERROR_NONE;
}

rtError_t AllocAndCopyHbmBuf(
    const Device* const dev, const void* const hostBuf, const size_t bufSize, void** const devBuf,
    std::vector<void*>& allocMem)
{
    return AllocAndCopyHbmBufImpl(dev, hostBuf, bufSize, devBuf, allocMem, nullptr);
}

Program::Program(const rtKernelAttrType kernelAttrType)
    : NoCopy(),
      KernelTable_(nullptr),
      kernelCount_(0U),
      kernelPos_(0U),
      binary_(nullptr),
      binarySize_(0UL),
      machine_(0U),
      kernelNames_(),
      progId_(UINT32_MAX),
      progType_(PLAIN_PROGRAM),
      progMemType_(PROGRAM_MEM_DDR),
      defaultBinaryType_(kernelAttrType)
{
    kernelNameMap_.clear();
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        soNameDevAddrMap_[i].clear();
        funcNameDevAddrMap_[i].clear();
    }
}

Program::~Program()
{
    ReleaseKernelsOnDestroy();
    ReleaseBinaryOnDestroy();
    ResetProgramAllocatorOnDestroy();
    CloseBinaryHandleOnDestroy();
}

void Program::ReleaseKernelsOnDestroy()
{
    kernelMapLock_.Lock();
    const auto isKernelInTable = [this](const Kernel* const targetKernel) {
        if ((targetKernel == nullptr) || (KernelTable_ == nullptr)) {
            return false;
        }
        for (uint32_t i = 0U; i < kernelPos_; i++) {
            if (KernelTable_[i].kernel == targetKernel) {
                return true;
            }
        }
        return false;
    };

    if (KernelTable_ != nullptr) {
        for (uint32_t i = 0U; i < kernelPos_; i++) {
            Kernel* const delKernel = KernelTable_[i].kernel;
            ResetEmbeddedInnerHandle<Kernel>(delKernel);
            delete delKernel;
        }
    }

    for (auto iter = kernelNameMap_.begin(); iter != kernelNameMap_.end(); ++iter) {
        Kernel* const kernel = iter->second;
        if (!isKernelInTable(kernel)) {
            ResetEmbeddedInnerHandle<Kernel>(kernel);
            delete kernel;
        }
    }

    delete[] KernelTable_;
    KernelTable_ = nullptr;

    kernelMapLock_.Unlock();
}

void Program::ReleaseBinaryOnDestroy()
{
    if ((!isUserData_) && (binary_ != nullptr) && (fileBinaryBuffer_ == nullptr)) {
        char_t* buff = RtPtrToPtr<char_t*>(binary_);
        DELETE_A(buff);
    }
    fileBinaryBuffer_.reset();
    binary_ = nullptr;
}

void Program::ResetProgramAllocatorOnDestroy() const
{
    if (progId_ >= Runtime::maxProgramNum_) {
        RT_LOG(
            RT_LOG_WARNING, "Skip program allocator reset on destroy, prog=%p, progId=%u, maxProgramNum=%u", this,
            progId_, Runtime::maxProgramNum_);
        return;
    }

    ObjAllocator<RefObject<Program*>>* programAllocator = Runtime::Instance()->GetProgramAllocator();
    COND_PROC((programAllocator == nullptr), return);
    RefObject<Program*>* const programItem = programAllocator->GetDataToItem(progId_);
    if (programItem == nullptr) {
        return;
    }

    const uint64_t refCount = programItem->GetRef();
    Program* programInst = programItem->GetVal(false);
    if (programInst == nullptr) {
        RT_LOG(
            RT_LOG_WARNING, "Program allocator slot already empty on destroy, prog=%p, progId=%u, ref=%llu", this,
            progId_, refCount);
        return;
    }

    if (programInst->IsNewBinaryLoadFlow()) {
        bool needReset = false;
        (void)programItem->TryDecRef(needReset);
    }
    programInst = nullptr;
    programItem->ResetVal();

    const uint32_t poolIdx = progId_ / DEFAULT_PROGRAM_NUMBER;
    const uint32_t count = programAllocator->DecActiveCount(poolIdx);
    RT_LOG(RT_LOG_INFO, "progId=%u, poolIdx=%u, activeCount=%d", progId_, poolIdx, count);
    COND_PROC((programAllocator->IsPoolEmpty(poolIdx) == false), return);

    RefObject<Program*>** pool = programAllocator->GetObjAllocatorPool();
    COND_PROC((pool == nullptr), return);

    std::mutex* progMtx = programAllocator->GetObjAllocatorMutex();
    COND_PROC((progMtx == nullptr), return);

    std::lock_guard<std::mutex> poolLock(progMtx[poolIdx]);
    RefObject<Program*>* poolSlot = pool[poolIdx];
    COND_PROC((poolSlot == nullptr), return);

    bool needRecyleFlag = true;
    for (uint32_t headIdx = 0U, tailIdx = DEFAULT_PROGRAM_NUMBER - 1U; headIdx <= tailIdx; headIdx++, tailIdx--) {
        if ((poolSlot[headIdx].GetRef() != 0U) || (poolSlot[tailIdx].GetRef() != 0U)) {
            needRecyleFlag = false;
            break;
        }
    }
    if (needRecyleFlag) {
        programAllocator->RecyclePool(poolIdx);
    }
}

void Program::CloseBinaryHandleOnDestroy()
{
    if (binHandle_ != nullptr) {
        (void)mmDlclose(binHandle_);
        binHandle_ = nullptr;
    }
}

void Program::Dereference()
{
    // dereference modules
    rtError_t err = RT_ERROR_NONE;
    while (!mapUsedCtx_.empty() && err == RT_ERROR_NONE) {
        const auto iter = mapUsedCtx_.begin();
        if (iter->first == nullptr) {
            RT_LOG(RT_LOG_ERROR, "Null module attached to context.");
            break;
        }

        Context* const dereferenceCtx = iter->second;
        err = dereferenceCtx->ReleaseModule(progId_);
    }
    if (!dependencies_.empty()) {
        // dereference depended program
        for (Program* const prog : dependencies_) {
            Runtime::Instance()->PutProgram(prog);
        }
        dependencies_.clear();
    }
}

void Program::Insert2CtxMap(Module** const moduleItem, Context* const ctxItem)
{
    mapLock_.Lock();
    mapUsedCtx_[moduleItem] = ctxItem;
    mapLock_.Unlock();
}

void Program::Remove2CtxMap(Module** const moduleItem)
{
    mapLock_.Lock();

    const size_t eraseNum = mapUsedCtx_.erase(moduleItem);
    if (eraseNum == 0ULL) {
        RT_LOG(RT_LOG_ERROR, "Can not find context which the module attached to.");
    }

    mapLock_.Unlock();
}

void Program::SaveBinaryData(const void* data, uint64_t length, const bool isLoadFromFile)
{
    binarySize_ = length;
    isUserData_ = true;
    if (isLoadFromFile) {
        binary_ = const_cast<void*>(data);
        isUserData_ = false;
        return;
    }

    auto buffer = std::unique_ptr<char_t[]>(new (std::nothrow) char_t[length]());
    if (buffer != nullptr) {
        if (memcpy_s(buffer.get(), length, data, length) == EOK) {
            RT_LOG(RT_LOG_INFO, "Allocated buffer for elfData, len=%llu bytes", length);
            binary_ = RtPtrToPtr<void*>(buffer.release());
            isUserData_ = false;
            return;
        }
    }
    binary_ = const_cast<void*>(data);
}

rtError_t Program::PrepareAndRegister(const void* data, const uint64_t length, const bool isLoadFromFile)
{
    if (isLoadFromFile) {
        fileBinaryBuffer_.reset(RtPtrToPtr<char_t*>(const_cast<void*>(data)));
    }
    COND_RETURN_AND_MSG_OUTER(
        data == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Registering a binary", "the binary data pointer");
    isFatBinary_ = cce::runtime::IsFatBinary(data, length);
    const void* binaryData = data;
    uint64_t binaryLength = length;
    if (isFatBinary_) {
        COND_RETURN_AND_MSG_OUTER(
            (progType_ != ELF_PROGRAM) || (defaultBinaryType_ == RT_KERNEL_ATTR_TYPE_AICPU),
            RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006, "Loading an operator binary",
            "Fatbin for the requested program type", "Fatbin loading supports only non-AI CPU ELF programs");
        const rtError_t error = GetElfFromFatBinary(binaryData, binaryLength);
        COND_RETURN_WITH_NOLOG(error != RT_ERROR_NONE, error);
    } else if ((progType_ == ELF_PROGRAM) && (!isLoadFromFile)) {
        COND_RETURN_AND_MSG_OUTER(
            length < sizeof(Elf64_External_Ehdr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Loading the operator binary data", "length",
            RtFmtMsg(
                "Binary data length is %" PRIu64 " bytes, but at least %zu bytes are required for an ELF64 header",
                length, sizeof(Elf64_External_Ehdr)));
        const uint8_t* const ident = static_cast<const uint8_t*>(data);
        COND_RETURN_AND_MSG_OUTER(
            (ident[0] != 0x7FU) || (ident[1] != 'E') || (ident[2] != 'L') || (ident[3] != 'F'), RT_ERROR_INVALID_VALUE,
            ErrorCode::EE1017, "Loading the operator binary data", "data", "invalid ELF magic");
        COND_RETURN_AND_MSG_OUTER(
            ident[EI_CLASS] != ELFCLASS64, RT_ERROR_INVALID_VALUE, ErrorCode::EE1017,
            "Loading the operator binary data", "data", "Only ELF64 binary data is supported");
    }
    return Register(binaryData, binaryLength, isLoadFromFile);
}

rtError_t Program::Register(const void* data, const uint64_t length, const bool isLoadFromFile)
{
    COND_RETURN_AND_MSG_OUTER(
        data == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1004, "Registering operator binary data",
        "the binary data pointer");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        length == 0ULL, RT_ERROR_INVALID_VALUE, "Registering operator binary data", length, "greater than 0");
    SaveBinaryData(data, length, isLoadFromFile);
    rtError_t error = ParserBinary();
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "parse binary failed, retCode=%#x", error);
    error = Runtime::Instance()->AddProgramToPool(this);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "add program to pool failed, retCode=%#x", error);
    return RT_ERROR_NONE;
}

void Program::HalfSearch(const uint32_t searchLen, const uint64_t target, rtHalfSearchResult_t* halfSearchResult) const
{
    int32_t topIndex = searchLen - 1;
    int32_t bottomIndex = 0;
    int32_t middleIndex = 0;
    constexpr uint32_t half = 2;
    RT_LOG(RT_LOG_DEBUG, "Program HalfSearch searchLen=%u, target=%llu.", searchLen, target);

    while (topIndex >= bottomIndex) {
        middleIndex = (topIndex + bottomIndex) / half;
        if (KernelTable_[middleIndex].TilingKey == target) {
            halfSearchResult->matchFlag = true;
            halfSearchResult->matchIndex = middleIndex;
            return;
        } else if (KernelTable_[middleIndex].TilingKey > target) {
            topIndex = middleIndex - 1;
        } else {
            bottomIndex = middleIndex + 1;
        }
    }

    halfSearchResult->matchFlag = false;
    halfSearchResult->matchIndex = bottomIndex;
}

Kernel* Program::SearchKernelByPcAddr(const uint64_t pcAddr) const
{
    RT_LOG(RT_LOG_ERROR, "pc_addr=0x%llx, kernelTable pos=%u, kernel count=%u.", pcAddr, kernelPos_, kernelCount_);
    if (pcAddr == 0ULL) {
        return nullptr;
    }

    const uint64_t pcAddrWithoutOffset = (pcAddr & 0x7FFFFFFFFFFFFFFULL);
    for (uint32_t i = 0; i < kernelPos_; i++) {
        Kernel* const k = KernelTable_[i].kernel;
        uint32_t length1;
        uint32_t length2;
        uint64_t func1 = 0ULL;
        uint64_t func2 = 0ULL;
        rtError_t err = RT_ERROR_NONE;
        k->GetKernelLength(length1, length2);
        err = k->GetFunctionDevAddr(func1, func2);
        COND_PROC(err != RT_ERROR_NONE, continue);

        RT_LOG(
            RT_LOG_DEBUG, "list kernel_name=%s, func1=0x%llx, func2=0x%llx, length1=0x%llx, length2=0x%llx",
            k->Name_().c_str(), func1, func2, length1, length2);
        if ((pcAddrWithoutOffset - func1) <= length1) {
            RT_LOG(RT_LOG_ERROR, "kernel_name=%s", k->Name_().c_str());
            return k;
        }
        if ((func2 != 0ULL) && (length2 != 0UL) && (pcAddrWithoutOffset - func2) <= length2) {
            RT_LOG(RT_LOG_ERROR, "kernel_name=%s", k->Name_().c_str());
            return k;
        }
    }
    RT_LOG(RT_LOG_ERROR, "Not found the kernel by pc_addr=0x%llx", pcAddr);
    return nullptr;
}

rtError_t Program::ArrayInsert(
    const int32_t insertIndex, const uint64_t tilingKey, Kernel*& addKernel, const uint32_t curLen)
{
    const uint32_t copySize =
        static_cast<uint32_t>(sizeof(rtKernelArray_t)) * (curLen - static_cast<uint32_t>(insertIndex));
    RT_LOG(RT_LOG_DEBUG, "Program ArrayInsert insertIndex=%d, curLen=%u, copySize=%u", insertIndex, curLen, copySize);

    if (copySize > 0U) {
        const errno_t ret = memmove_s(KernelTable_ + insertIndex + 1, copySize, KernelTable_ + insertIndex, copySize);

        COND_RETURN_ERROR_MSG_INNER(
            ret != EOK, RT_ERROR_SEC_HANDLE,
            "Failed to call memmove_s to move kernel table, dest=%p, destsz=%u, src=%p, count=%u, retCode=%d.",
            KernelTable_ + insertIndex + 1, copySize, KernelTable_ + insertIndex, copySize, ret);
    }

    KernelTable_[insertIndex].TilingKey = tilingKey;
    KernelTable_[insertIndex].kernel = addKernel;

    return RT_ERROR_NONE;
}

rtError_t Program::AllKernelAdd(Kernel*& addKernel, bool& isRepeated)
{
    rtError_t error = RT_ERROR_NONE;
    rtHalfSearchResult_t halfSearchResult;
    const uint64_t kernelInfoExt = addKernel->TilingKey();

    kernelMapLock_.Lock();
    HalfSearch(kernelPos_, kernelInfoExt, &halfSearchResult);
    if (!halfSearchResult.matchFlag) {
        error = ArrayInsert(halfSearchResult.matchIndex, kernelInfoExt, addKernel, kernelPos_);
        COND_PROC_RETURN_ERROR(error != RT_ERROR_NONE, error, kernelMapLock_.Unlock();
                               , "Program AllKernelAdd failed, retCode=%#x.", static_cast<uint32_t>(error));
        kernelPos_ += 1;
    } else {
        RT_LOG(
            RT_LOG_WARNING, "Add all kernels repeatedly, programId=%u, kernelInfoExt=%" PRIu64,
            addKernel->Program_()->Id_(), kernelInfoExt);
        kernelMapLock_.Unlock();
        isRepeated = true;
        return RT_ERROR_NONE;
    }
    kernelMapLock_.Unlock();

    RT_LOG(
        RT_LOG_DEBUG, "Add kernel success, prog=%p, programId=%u, kernelInfoExt=%" PRIu64, addKernel->Program_(),
        addKernel->Program_()->Id_(), kernelInfoExt);
    return error;
}

rtError_t Program::KernelNameMapAdd(Kernel*& addKernel)
{
    kernelMapLock_.Lock();
    const auto iter = kernelNameMap_.find(addKernel->Name_());
    if (iter != kernelNameMap_.end()) {
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            RtFmtMsg("The operator binary file contains duplicate kernel name %s", addKernel->Name_().c_str()));
        kernelMapLock_.Unlock();
        return RT_ERROR_KERNEL_DUPLICATE;
    }

    kernelNameMap_[addKernel->Name_()] = addKernel;

    RT_LOG(RT_LOG_DEBUG, "add mix kernel success, kernel_name=%s", addKernel->Name_().c_str());

    kernelMapLock_.Unlock();
    return RT_ERROR_NONE;
}

const Kernel* Program::GetKernelByName(const char_t* kernelName)
{
    kernelMapLock_.Lock();
    const Kernel* retKernel = nullptr;
    const auto iter = kernelNameMap_.find(std::string(kernelName));
    if (iter != kernelNameMap_.end()) {
        retKernel = iter->second;
    }

    kernelMapLock_.Unlock();
    return retKernel;
}

Kernel* Program::AllKernelLookup(const uint64_t tilingKey, const bool getProgFlag)
{
    Kernel* retKernel = nullptr;
    rtHalfSearchResult_t halfSearchResult;
    kernelMapLock_.Lock();
    HalfSearch(kernelPos_, tilingKey, &halfSearchResult);
    retKernel = halfSearchResult.matchFlag ? KernelTable_[halfSearchResult.matchIndex].kernel : nullptr;
    if ((retKernel != nullptr) && (getProgFlag)) {
        const bool notReleased = Runtime::Instance()->GetProgram(this);
        // Program was releasing and kernel will be deleted later.
        if (!notReleased) {
            retKernel = nullptr;
        }
    }
    kernelMapLock_.Unlock();
    RT_LOG(RT_LOG_DEBUG, "AllKernelLookup end, tilingKey=%lu, programid=%u.", tilingKey, Id_());
    return retKernel;
}

const Kernel* Program::GetKernelByTillingKey(const uint64_t tilingKey)
{
    const Kernel* retKernel = nullptr;
    rtHalfSearchResult_t halfSearchResult;
    kernelMapLock_.Lock();
    HalfSearch(kernelPos_, tilingKey, &halfSearchResult);
    retKernel = halfSearchResult.matchFlag ? KernelTable_[halfSearchResult.matchIndex].kernel : nullptr;
    kernelMapLock_.Unlock();
    RT_LOG(
        RT_LOG_DEBUG, "AllKernelLookup end, tilingKey=%lu, programId=%u. kernelRegType=" RT_ENUM_LOG_FORMAT("%d"),
        tilingKey, Id_(),
        RT_ENUM_LOG_VALUE(static_cast<int32_t>(GetKernelRegType()), KernelRegisterTypeToString(GetKernelRegType())));

    return retKernel;
}

void Program::DependencyRegister(Program* const prog)
{
    const bool success = Runtime::Instance()->GetProgram(prog);
    if (unlikely(!success)) {
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "The required program may have been released.");
        return;
    }

    dependencies_.push_back(prog);
}

void Program::LoadDependencies(Context* const ctxItem)
{
    rtKernelAttrType kernelAttrType = GetDefaultKernelAttrType();
    if (kernelAttrType == RT_KERNEL_ATTR_TYPE_AICPU) {
        for (Program* const prog : dependencies_) {
            Module* moduleItem = RtPtrToPtr<Module*>(ctxItem->GetModule(prog));
            COND_LOG_DEBUG(moduleItem == nullptr, "get module failed, progId_=%u", prog->progId_);
        }
    }
}

uint32_t Program::AppendKernelName(const char_t* kernelName)
{
    const uint32_t offset = kernelNames_.size();
    if (kernelName != nullptr) {
        while (*kernelName != '\0') {
            kernelNames_.push_back(*kernelName);
            kernelName++;
        }
        kernelNames_.push_back('\0');
    }
    return offset;
}

rtError_t Program::BuildTilingTbl(TilingTabl** tilingTab, uint32_t* kernelLen)
{
    RT_LOG(RT_LOG_INFO, "kernelPos_ = %u tilingTab size=%u.", kernelPos_, sizeof(TilingTabl));
    if (kernelPos_ == 0) {
        RT_LOG(RT_LOG_ERROR, "kernelPos_ == 0.");
        return RT_ERROR_PROGRAM_SIZE;
    }

    kernelMapLock_.Lock();
    const uint32_t size = kernelPos_;
    TilingTabl* tilingTabInfo = (TilingTabl*)malloc(sizeof(TilingTabl) * size);
    if (tilingTabInfo == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(TilingTabl) * size, "malloc");
        kernelMapLock_.Unlock();
        return RT_ERROR_PROGRAM_SIZE;
    }

    for (uint32_t i = 0; i < size; i++) {
        uint64_t function1 = 0;
        uint64_t function2 = 0;
        const rtError_t error = KernelTable_[i].kernel->GetFunctionDevAddr(function1, function2);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR,
                "Failed to get kernel device address when building tiling table, "
                "program_id=%u, kernel_name=%s, index=%u, retCode=%#x.",
                Id_(), KernelTable_[i].kernel->Name_().c_str(), i, static_cast<uint32_t>(error));
            free(tilingTabInfo);
            kernelMapLock_.Unlock();
            return error;
        }
        tilingTabInfo[i].tilingKey = KernelTable_[i].TilingKey;
        tilingTabInfo[i].pcInfo[0] = function1;
        tilingTabInfo[i].pcInfo[1] = function2;
        tilingTabInfo[i].taskRation = KernelTable_[i].kernel->GetTaskRation();
        tilingTabInfo[i].mixType = KernelTable_[i].kernel->GetMixType();
        tilingTabInfo[i].rsv = {0U};
        RT_LOG(
            RT_LOG_INFO,
            "tilingKey=0x%llx,function1=0x%llx,function2=0x%llx,taskRation=%u,mixType=" RT_ENUM_LOG_FORMAT(
                "%u") ",i=%u.",
            tilingTabInfo[i].tilingKey, tilingTabInfo[i].pcInfo[0], tilingTabInfo[i].pcInfo[1],
            tilingTabInfo[i].taskRation,
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(tilingTabInfo[i].mixType),
                RtMixTypeToString(static_cast<RtMixType>(tilingTabInfo[i].mixType))),
            i);
    }

    *tilingTab = tilingTabInfo;
    *kernelLen = size;
    kernelMapLock_.Unlock();
    return RT_ERROR_NONE;
}

void Program::DestroyTilingTbl(TilingTabl* tilingTab) const
{
    if (tilingTab != nullptr) {
        free(tilingTab);
    }

    return;
}

rtError_t Program::DavidBuildTilingTblForNewFlow(TilingTablForDavid** tilingTab, uint32_t* kernelLen)
{
    RT_LOG(RT_LOG_INFO, "kernelPos_ = %u tilingTab size=%u.", kernelPos_, sizeof(TilingTablForDavid));
    if (kernelPos_ == 0) {
        RT_LOG(RT_LOG_ERROR, "kernelPos_ == 0.");
        return RT_ERROR_PROGRAM_SIZE;
    }

    kernelMapLock_.Lock();
    const uint32_t size = kernelPos_;
    TilingTablForDavid* tilingTabInfo = (TilingTablForDavid*)malloc(sizeof(TilingTablForDavid) * size);
    COND_PROC_RETURN_AND_MSG_OUTER(
        tilingTabInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, kernelMapLock_.Unlock(),
        sizeof(TilingTablForDavid) * size, "malloc");
    for (uint32_t i = 0; i < size; i++) {
        uint64_t function1 = 0;
        uint64_t function2 = 0;
        const rtError_t error = KernelTable_[i].kernel->GetFunctionDevAddr(function1, function2);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR,
                "Failed to get kernel device address when building tiling table, "
                "program_id=%u, kernel_name=%s, index=%u, retCode=%#x.",
                Id_(), KernelTable_[i].kernel->Name_().c_str(), i, static_cast<uint32_t>(error));
            free(tilingTabInfo);
            kernelMapLock_.Unlock();
            return error;
        }
        tilingTabInfo[i].tilingKey = KernelTable_[i].TilingKey;
        tilingTabInfo[i].pcInfo[0] = function1;
        tilingTabInfo[i].pcInfo[1] = function2;
        tilingTabInfo[i].taskRation = KernelTable_[i].kernel->GetTaskRation();
        tilingTabInfo[i].mixType = KernelTable_[i].kernel->GetMixType();
        tilingTabInfo[i].rsv = {0U};
        tilingTabInfo[i].u.tilingInfoExt.kernelVfType = KernelTable_[i].kernel->KernelVfType_();
        tilingTabInfo[i].u.tilingInfoExt.shareMemSize = KernelTable_[i].kernel->ShareMemSize_();
        RT_LOG(
            RT_LOG_INFO,
            "tilingKey=%" PRIu64 ",function1=%#" PRIu64 ",function2=%#" PRIu64
            ",taskRation=%u,mixType=" RT_ENUM_LOG_FORMAT("%u") ",i=%u.",
            tilingTabInfo[i].tilingKey, tilingTabInfo[i].pcInfo[0], tilingTabInfo[i].pcInfo[1],
            tilingTabInfo[i].taskRation,
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(tilingTabInfo[i].mixType),
                RtMixTypeToString(static_cast<RtMixType>(tilingTabInfo[i].mixType))),
            i);
    }

    *tilingTab = tilingTabInfo;
    *kernelLen = size;
    kernelMapLock_.Unlock();
    return RT_ERROR_NONE;
}

rtError_t Program::BuildTilingTblForDavid(const Module* mdl, TilingTablForDavid** tilingTab, uint32_t* kernelLen)
{
    // 新的注册流程 binHandle中不包含module信息，需要走兼容分支
    if (IsNewBinaryLoadFlow()) {
        return DavidBuildTilingTblForNewFlow(tilingTab, kernelLen);
    }

    NULL_PTR_RETURN_MSG(mdl, RT_ERROR_MODULE_NULL);
    RT_LOG(RT_LOG_INFO, "kernelPos_ = %u tilingTab size=%u.", kernelPos_, sizeof(TilingTablForDavid));
    if (kernelPos_ == 0) {
        RT_LOG(RT_LOG_ERROR, "kernelPos_ == 0.");
        return RT_ERROR_PROGRAM_SIZE;
    }

    kernelMapLock_.Lock();
    const uint32_t size = kernelPos_;
    TilingTablForDavid* tilingTabInfo = (TilingTablForDavid*)malloc(sizeof(TilingTablForDavid) * size);
    if (tilingTabInfo == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(TilingTablForDavid) * size, "malloc");
        kernelMapLock_.Unlock();
        return RT_ERROR_PROGRAM_SIZE;
    }

    for (uint32_t i = 0; i < size; i++) {
        uint64_t function1 = 0;
        uint64_t function2 = 0;
        const rtError_t error = mdl->GetFunction(KernelTable_[i].kernel, &function1, &function2);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR,
                "Failed to get module kernel function when building tiling table, "
                "program_id=%u, kernel_name=%s, index=%u, retCode=%#x.",
                Id_(), KernelTable_[i].kernel->Name_().c_str(), i, static_cast<uint32_t>(error));
            free(tilingTabInfo);
            kernelMapLock_.Unlock();
            return error;
        }
        tilingTabInfo[i].tilingKey = KernelTable_[i].TilingKey;
        tilingTabInfo[i].pcInfo[0] = function1;
        tilingTabInfo[i].pcInfo[1] = function2;
        (void)mdl->GetTaskRation(KernelTable_[i].kernel, tilingTabInfo[i].taskRation);
        tilingTabInfo[i].mixType = KernelTable_[i].kernel->GetMixType();
        tilingTabInfo[i].rsv = {0U};
        tilingTabInfo[i].u.tilingInfoExt.kernelVfType = KernelTable_[i].kernel->KernelVfType_();
        tilingTabInfo[i].u.tilingInfoExt.shareMemSize = KernelTable_[i].kernel->ShareMemSize_();
        RT_LOG(
            RT_LOG_INFO,
            "tilingKey=%" PRIu64 ",function1=%#" PRIu64 ",function2=%#" PRIu64
            ",taskRation=%u,mixType=" RT_ENUM_LOG_FORMAT("%u") ",i=%u.",
            tilingTabInfo[i].tilingKey, tilingTabInfo[i].pcInfo[0], tilingTabInfo[i].pcInfo[1],
            tilingTabInfo[i].taskRation,
            RT_ENUM_LOG_VALUE(
                static_cast<uint32_t>(tilingTabInfo[i].mixType),
                RtMixTypeToString(static_cast<RtMixType>(tilingTabInfo[i].mixType))),
            i);
    }

    *tilingTab = tilingTabInfo;
    *kernelLen = size;
    kernelMapLock_.Unlock();
    return RT_ERROR_NONE;
}

void Program::DestroyTilingTblForDavid(TilingTablForDavid* tilingTab) const
{
    if (tilingTab != nullptr) {
        free(tilingTab);
    }

    return;
}

const std::string& Program::GetKernelNamesBuffer() const { return kernelNames_; }

rtError_t Program::CheckLoaded2Device()
{
    if (!isLazyLoad_) {
        return RT_ERROR_NONE;
    }

    return Load2Device();
}

rtError_t Program::Load2Device()
{
    Runtime* runtime = Runtime::Instance();
    NULL_PTR_RETURN_MSG(runtime, RT_ERROR_INSTANCE_NULL);
    Context* const curCtx = runtime->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    Device* const device = curCtx->Device_();
    NULL_PTR_RETURN_MSG(device, RT_ERROR_DEVICE_NULL)

    if (GetBinBaseAddr(device->Id_()) != nullptr) {
        return RT_ERROR_NONE;
    }

    load2DeviceLock_.Lock();
    if (GetBinBaseAddr(device->Id_()) != nullptr) {
        load2DeviceLock_.Unlock();
        return RT_ERROR_NONE;
    }

    // load program binary to device
    const rtError_t error = runtime->BinaryLoad(device, this);
    if (error != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Load program to device failed, device_id=%u, program_id=%u, retCode=%#x.", device->Id_(),
            Id_(), static_cast<uint32_t>(error));
    }
    load2DeviceLock_.Unlock();
    RT_LOG(RT_LOG_DEBUG, "Program was loaded to device successfully.");
    return error;
}

rtError_t Program::PrepareOperatorBinaryForAiCoreTaskSyncCheck(
    const Device* const device, const void*& binaryDataToLoad, const uint32_t binarySize,
    std::unique_ptr<uint8_t[]>& patchedBinary)
{
    patchedBinary.reset();
    NULL_PTR_RETURN_MSG(device, RT_ERROR_DEVICE_NULL);
    if (!device->IsAiCoreTaskSyncCheckEnabled()) {
        return RT_ERROR_NONE;
    }

    NULL_PTR_RETURN_MSG(binaryDataToLoad, RT_ERROR_PROGRAM_DATA);
    std::unique_ptr<uint8_t[]> binaryCopy(new (std::nothrow) uint8_t[binarySize]);
    COND_RETURN_AND_MSG_OUTER(binaryCopy == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, binarySize, "new");

    const errno_t ret = memcpy_s(binaryCopy.get(), binarySize, binaryDataToLoad, binarySize);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to copy operator binary for AI Core task synchronization check, size=%u(bytes), retCode=%d.",
        binarySize, ret);

    PatchOperatorBinaryForAiCoreTaskSyncCheck(binaryCopy.get(), binarySize);
    binaryDataToLoad = binaryCopy.get();
    patchedBinary = std::move(binaryCopy);
    return RT_ERROR_NONE;
}

void Program::PatchOperatorBinaryForAiCoreTaskSyncCheck(void* const binaryData, const uint32_t binarySize)
{
    if ((binaryData == nullptr) || (binarySize < AICORE_INSTRUCTION_SIZE)) {
        RT_LOG(RT_LOG_DEBUG, "Operator binary has no complete 4-byte instruction, size=%u(bytes).", binarySize);
        return;
    }

    auto* const binaryBytes = RtPtrToPtr<uint8_t*>(binaryData);
    uint32_t replacedEndInstructionCount = 0U;

    for (uint32_t offset = 0U; offset <= (binarySize - AICORE_INSTRUCTION_SIZE); offset += AICORE_INSTRUCTION_SIZE) {
        uint32_t instruction = 0U;
        const errno_t readRet =
            memcpy_s(&instruction, AICORE_INSTRUCTION_SIZE, binaryBytes + offset, AICORE_INSTRUCTION_SIZE);
        if (readRet != EOK) {
            RT_LOG(
                RT_LOG_ERROR, "Read operator binary instruction failed, offset=%u(bytes), retCode=%d.", offset,
                readRet);
            return;
        }

        if (instruction == AICORE_END_INSTRUCTION) {
            instruction = AICORE_BREAK_INSTRUCTION;
            const errno_t writeRet =
                memcpy_s(binaryBytes + offset, AICORE_INSTRUCTION_SIZE, &instruction, AICORE_INSTRUCTION_SIZE);
            if (writeRet != EOK) {
                RT_LOG(RT_LOG_ERROR, "Replace END instruction failed, offset=%u(bytes), retCode=%d.", offset, writeRet);
                return;
            }
            replacedEndInstructionCount++;
        }

        RT_LOG(RT_LOG_DEBUG, "Operator binary instruction, offset=%u(bytes), data=%08x.", offset, instruction);
    }

    RT_LOG(
        RT_LOG_DEBUG, "Operator binary processing finished, size=%u(bytes), replaced END instruction count=%u.",
        binarySize, replacedEndInstructionCount);
}

uint32_t Program::GetMaxMinStackSize() const
{
    uint32_t maxMinStackSize = 0U;
    for (const auto& iter : kernelNameMap_) {
        const Kernel* kernel = iter.second;
        if (kernel != nullptr) {
            maxMinStackSize = std::max(
                maxMinStackSize, kernel->GetMinStackSize1() > kernel->GetMinStackSize2() ? kernel->GetMinStackSize1() :
                                                                                           kernel->GetMinStackSize2());
        }
    }
    return maxMinStackSize;
}

rtError_t Program::CopyKernelLiteralNameToDevice(
    const std::string& literalName, void** devAddrHandle, const Device* const dev) const
{
    // get current device
    Runtime* runtime = Runtime::Instance();
    NULL_PTR_RETURN_MSG(runtime, RT_ERROR_INSTANCE_NULL);
    const uint32_t devId = static_cast<uint32_t>(dev->Id_());
    Driver* curDrv = dev->Driver_();

    // alloc dev memory for soName and funcName
    size_t nameSize = literalName.size() + 1;
    void* devAddr = nullptr;
    const rtMemType_t memType = runtime->GetTsMemType(MEM_REQUEST_FEATURE_DEFAULT, static_cast<uint64_t>(nameSize));
    rtError_t ret = curDrv->DevMemAllocWithBackupFlag(&devAddr, nameSize, memType, devId);
    ERROR_RETURN(ret, "Failed to alloc device memory for literalName, ret=%d, devId=%u.", ret, devId);

    // copy soName and funcName to device
    ret = curDrv->MemCopySync(devAddr, nameSize, literalName.c_str(), nameSize, RT_MEMCPY_HOST_TO_DEVICE);
    if (ret != RT_ERROR_NONE) {
        COND_PROC(
            ret == RT_ERROR_DRV_NOT_SUPPORT, RT_LOG_OUTER_MSG_IMPL(
                                                 ErrorCode::EE1016, "Copying a kernel literal name to device memory",
                                                 "The driver does not support synchronous host-to-device memory copy"));
        RT_LOG(RT_LOG_ERROR, "Failed to copy literalName to device, ret=%d, devId=%u.", ret, devId);
        (void)curDrv->DevMemFree(devAddr, devId);
        return ret;
    }

    *devAddrHandle = devAddr;
    return RT_ERROR_NONE;
}

rtError_t Program::StoreKernelLiteralNameToDevice(Kernel* const kernel)
{
    void* soNameDevAddr = nullptr;
    void* funcNameDevAddr = nullptr;
    COND_PROC(kernelRegType_ == RT_KERNEL_REG_TYPE_NON_CPU, return RT_ERROR_NONE);
    // get current device
    Runtime* runtime = Runtime::Instance();
    NULL_PTR_RETURN_MSG(runtime, RT_ERROR_INSTANCE_NULL);
    Context* const curCtx = runtime->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    const uint32_t devId = static_cast<uint32_t>(curCtx->Device_()->Id_());

    // copy soName to device
    const auto iterSoName = soNameDevAddrMap_[devId].find(kernel->GetCpuKernelSo());
    if (iterSoName != soNameDevAddrMap_[devId].end()) {
        soNameDevAddr = iterSoName->second;
    } else {
        const rtError_t ret =
            CopyKernelLiteralNameToDevice(kernel->GetCpuKernelSo(), &soNameDevAddr, curCtx->Device_());
        ERROR_RETURN(ret, "Failed to copy soName to device, ret=%d.", ret);
        soNameDevAddrMap_[devId][kernel->GetCpuKernelSo()] = soNameDevAddr;
    }

    // copy funcName to device
    const auto iterFuncName = funcNameDevAddrMap_[devId].find(kernel->GetCpuFuncName());
    if (iterFuncName != funcNameDevAddrMap_[devId].end()) {
        funcNameDevAddr = iterFuncName->second;
    } else {
        const rtError_t ret =
            CopyKernelLiteralNameToDevice(kernel->GetCpuFuncName(), &funcNameDevAddr, curCtx->Device_());
        ERROR_RETURN(ret, "Failed to copy funcName to device, ret=%d.", ret);
        funcNameDevAddrMap_[devId][kernel->GetCpuFuncName()] = funcNameDevAddr;
    }
    kernel->SetKernelLiteralNameDevAddr(soNameDevAddr, funcNameDevAddr, devId);
    return RT_ERROR_NONE;
}

rtError_t Program::FreeKernelLiteralNameDevMem(const Device* const device)
{
    const uint32_t deviceId = device->Id_();
    Driver* curDrv = device->Driver_();

    for (auto iter = soNameDevAddrMap_[deviceId].begin(); iter != soNameDevAddrMap_[deviceId].end();) {
        if (iter->second != nullptr) {
            const rtError_t ret = curDrv->DevMemFree(iter->second, deviceId);
            ERROR_RETURN(ret, "Failed to free soNameDevMem %s, ret=%d, devId=%u.", iter->first.c_str(), ret, deviceId);
        }
        iter = soNameDevAddrMap_[deviceId].erase(iter);
    }

    for (auto iter = funcNameDevAddrMap_[deviceId].begin(); iter != funcNameDevAddrMap_[deviceId].end();) {
        if (iter->second != nullptr) {
            const rtError_t ret = curDrv->DevMemFree(iter->second, deviceId);
            ERROR_RETURN(
                ret, "Failed to free funcNameDevMem %s, ret=%d, devId=%u.", iter->first.c_str(), ret, deviceId);
        }
        iter = funcNameDevAddrMap_[deviceId].erase(iter);
    }

    return RT_ERROR_NONE;
}

PlainProgram::PlainProgram(const rtKernelAttrType kernelAttrType) : Program(kernelAttrType)
{
    SetType(Program::PLAIN_PROGRAM);
}

PlainProgram::PlainProgram(const KernelRegisterType kernelRegType, const rtKernelAttrType kernelAttrType)
    : Program(kernelAttrType)
{
    SetKernelRegType(kernelRegType);
}

PlainProgram::~PlainProgram() {}

uint32_t PlainProgram::SymbolOffset(const void* const symbol, uint32_t& length)
{
    const auto symOffset = RtPtrToPtr<uintptr_t>(symbol);
    if (symOffset >= binarySize_) {
        length = 0U;
        return UINT32_MAX;
    } else {
        length = static_cast<uint32_t>(binarySize_ - symOffset);
        return static_cast<uint32_t>(symOffset);
    }
}

uint32_t PlainProgram::LoadSize() { return static_cast<uint32_t>(binarySize_); }

bool PlainProgram::IsReadOnly() { return false; }

rtError_t PlainProgram::LoadExtract(void* const output, const uint32_t size)
{
    NULL_PTR_RETURN_MSG(output, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(binary_, RT_ERROR_PROGRAM_DATA);

    const errno_t ret = memcpy_s(output, static_cast<size_t>(size), binary_, binarySize_);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to call memcpy_s to copy binary data, dest=%p, dest_max=%zu, src=%p, count=%" PRIu64 ", retCode=%d.",
        output, static_cast<size_t>(size), binary_, binarySize_, ret);
    return RT_ERROR_NONE;
}

void* PlainProgram::Data() { return binary_; }

rtError_t PlainProgram::GetKernel(const void* const symbol, RtKernel& kernel)
{
    UNUSED(symbol);
    UNUSED(kernel);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t PlainProgram::RefreshSymbolAddr() { return RT_ERROR_NONE; }

rtError_t PlainProgram::BinaryGetMetaNum(const rtBinaryMetaType type, size_t* numOfMeta)
{
    UNUSED(type);
    UNUSED(numOfMeta);
    return RT_ERROR_NONE;
}

rtError_t PlainProgram::BinaryGetMetaInfo(
    const rtBinaryMetaType type, const size_t numOfMeta, void** data, const size_t* dataSize)
{
    UNUSED(type);
    UNUSED(numOfMeta);
    UNUSED(data);
    UNUSED(dataSize);
    return RT_ERROR_NONE;
}

rtError_t PlainProgram::FunctionGetMetaInfo(
    const std::string& kernelName, const rtFunctionMetaType type, void* data, const uint32_t length)
{
    UNUSED(kernelName);
    UNUSED(type);
    UNUSED(data);
    UNUSED(length);
    return RT_ERROR_NONE;
}

rtError_t PlainProgram::FunctionGetMetaInfoSize(
    const std::string& kernelName, const rtFunctionMetaType type, size_t* size)
{
    UNUSED(kernelName);
    UNUSED(type);
    UNUSED(size);
    return RT_ERROR_NONE;
}

// 注册CPU算子
rtError_t Program::RegisterCpuKernel(const std::vector<CpuKernelInfo>& kernelInfos)
{
    constexpr uint64_t defaultTilingKey = 0ULL; // cpu kernel不使用tiling key，所以默认填值0
    kernelMapLock_.Lock();

    for (auto kernelInfo : kernelInfos) {
        const std::string key = kernelInfo.key;
        const auto iter = kernelNameMap_.find(key); // 如果已经注册，不重复注册
        if (iter != kernelNameMap_.end()) {
            RT_LOG(RT_LOG_WARNING, "[%s] has been registered, continue", key.c_str());
            continue;
        }

        Kernel* kernel = new (std::nothrow) Kernel(key.c_str(), defaultTilingKey, this, RT_KERNEL_ATTR_TYPE_AICPU, 0U);
        if (unlikely(kernel == nullptr)) {
            RT_LOG(RT_LOG_WARNING, "kernel new failed, continue");
            continue;
        }
        SetCpuKernelAttr(kernel, kernelInfo, key);
        kernelNameMap_[key] = kernel;
        RT_LOG(
            RT_LOG_DEBUG, "cpu kernel info:functionName[%s],kernelSo[%s],opType[%s]", kernel->GetCpuFuncName().c_str(),
            kernel->GetCpuKernelSo().c_str(), key.c_str());
    }

    kernelMapLock_.Unlock();
    const auto error = Runtime::Instance()->AddProgramToPool(this);
    COND_RETURN_ERROR(error != RT_ERROR_NONE, error, "add program to pool failed, retCode=%#x", error);
    return RT_ERROR_NONE;
}

// 通过funcName和opType单独注册单个cpu kernel
rtError_t Program::RegisterSingleCpuKernel(
    const char* const funcName, const char* const kernelName, Kernel** kernelHandle)
{
    *kernelHandle = nullptr;
    kernelMapLock_.Lock();
    const auto iter = kernelNameMap_.find(kernelName); // 如果已经注册，不重复注册
    if (iter != kernelNameMap_.end()) {
        RT_LOG(RT_LOG_WARNING, "[%s] has been registered, continue", kernelName);
        *kernelHandle = iter->second;
        kernelMapLock_.Unlock();
        return RT_ERROR_NONE;
    }

    std::unique_ptr<Kernel> kernel(new (std::nothrow) Kernel(kernelName, 0U, this, RT_KERNEL_ATTR_TYPE_AICPU, 0U));
    COND_PROC_RETURN_AND_MSG_OUTER(kernel == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
                                   kernelMapLock_.Unlock();
                                   , sizeof(Kernel), "new");

    kernel->SetKernelRegisterType(RT_KERNEL_REG_TYPE_CPU);
    std::string tmpFuncName = funcName;
    std::string tmpKernelName = kernelName;
    kernel->SetCpuFuncName(tmpFuncName);
    kernel->SetCpuKernelSo(soName_);
    kernel->SetCpuOpType(tmpKernelName);
    kernel->SetSystemParaNum(0U);
    kernel->SetUserParaNum(USER_ARGS_MAX_NUM);
    kernel->SetIsNeedSetFftsAddrInArg(false);
    kernel->SetIsSupportOverFlow(false);
    kernel->SetAicpuKernelType_(static_cast<uint32_t>(KERNEL_TYPE_AICPU_CUSTOM));
    kernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_AICPU);

    // Aicpu算子注册时，把KernelName, soname存储至device侧，并把devAddr记录至kernel，从而args区无须填入kernelName,
    // soname
    const rtError_t ret = StoreKernelLiteralNameToDevice(kernel.get());
    if (ret != RT_ERROR_NONE) {
        kernelMapLock_.Unlock();
        RT_LOG(RT_LOG_ERROR, "Failed to store kernel %s literal name to device, ret=%d", kernelName, ret);
        return ret;
    }
    auto* rawKernel = kernel.release();
    kernelNameMap_[kernelName] = rawKernel;
    kernelMapLock_.Unlock();

    *kernelHandle = rawKernel;
    return RT_ERROR_NONE;
}

ElfProgram::ElfProgram(const rtKernelAttrType kernelAttrType) : Program(kernelAttrType)
{
    kernels_ = nullptr;
    SetType(Program::ELF_PROGRAM);
    elfData_ = new (std::nothrow) rtElfData();
    if (elfData_ == nullptr) {
        RT_LOG_OUTER_MSG_IMPL(ErrorCode::EE1013, sizeof(rtElfData), "new");
    }
}

ElfProgram::~ElfProgram()
{
    if (elfData_ != nullptr) {
        for (uint32_t i = 0; i < elfData_->kernel_num; ++i) {
            if (kernels_ != nullptr) {
                DELETE_A(kernels_[i].name);
            }
        }
        delete[] elfData_->section_headers;
        elfData_->section_headers = nullptr;
        delete elfData_;
        elfData_ = nullptr;
    }

    delete[] kernels_;
    kernels_ = nullptr;
}

rtError_t ElfProgram::ParserBinary()
{
    NULL_PTR_RETURN_MSG(elfData_, RT_ERROR_PROGRAM_DATA);

    static const std::string ver("0.1");
    static const std::string sha256("");
    static const std::string property("exclusive");

    elfData_->obj_size = binarySize_;
    kernels_ = ProcessObject(RtPtrToPtr<char_t*>(binary_), elfData_);
    COND_RETURN_AND_MSG_OUTER(
        kernels_ == nullptr, RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
        "Kernel information could not be obtained from the ELF binary");

    const Runtime* const rtInstance = Runtime::Instance();
    const rtChipType_t chipType = rtInstance->GetChipType();
    if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_ELF_AICPU_MACHINE)) {
        if (elfData_->elf_header.e_machine == 183U) { // 183:aicpu machine
            SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_AICPU);
        } else {
            SetDefaultKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
        }
    }

    SetMachine(elfData_->elf_header.e_machine);

    if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_ELF_16K_STACK)) {
        SetStackSize(elfData_->stackSize);
    }

    if (elfData_->so_name != nullptr) {
        soName_ = elfData_->so_name;

        // runtime fake metadata
        (void)metadata_.append(soName_).append(1UL, ',');  // so name
        (void)metadata_.append(ver).append(1UL, ',');      // version
        (void)metadata_.append(sha256).append(1UL, ',');   // share256
        (void)metadata_.append(property).append(1UL, ';'); // shared
    }
    return RT_ERROR_NONE;
}

uint32_t ElfProgram::SymbolOffset(const void* const symbol, uint32_t& length)
{
    NULL_PTR_RETURN_MSG(elfData_, 0U);
    NULL_PTR_RETURN_MSG(symbol, UINT32_MAX);
    length = 0U;
    for (uint32_t idx = 0U; idx < elfData_->kernel_num; idx++) {
        if (kernels_ != nullptr) {
            if (strncmp(kernels_[idx].name, RtPtrToPtr<const char_t*>(symbol), NAME_MAX_LENGTH) == 0) {
                length = static_cast<uint32_t>(kernels_[idx].length);
                return static_cast<uint32_t>(kernels_[idx].offset);
            }
        }
    }
    return UINT32_MAX;
}

uint32_t ElfProgram::LoadSize() { return (elfData_ != nullptr) ? static_cast<uint32_t>(elfData_->text_size) : 0U; }

rtError_t ElfProgram::GetKernel(const void* const symbol, RtKernel& kernel)
{
    for (uint32_t idx = 0U; idx < elfData_->kernel_num; idx++) {
        if (kernels_ != nullptr) {
            if (strncmp(kernels_[idx].name, RtPtrToPtr<const char_t*>(symbol), NAME_MAX_LENGTH) == 0) {
                kernel = kernels_[idx];
                return RT_ERROR_NONE;
            }
        }
    }
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t ElfProgram::LoadExtract(void* const output, const uint32_t size)
{
    NULL_PTR_RETURN_MSG(output, RT_ERROR_INVALID_VALUE);
    NULL_PTR_RETURN_MSG(elfData_, RT_ERROR_PROGRAM_DATA);
    NULL_PTR_RETURN_MSG(binary_, RT_ERROR_PROGRAM_DATA);

    const errno_t ret = memcpy_s(
        output, static_cast<size_t>(size), RtPtrToPtr<char_t*>(binary_) + elfData_->text_offset, elfData_->text_size);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_SYSTEM, ret != EOK, RT_ERROR_SEC_HANDLE,
        "Failed to call memcpy_s to copy text, dest=%p, dest_max=%zu, src=%p, count=%" PRIu64 ", retCode=%d.", output,
        static_cast<size_t>(size), RtPtrToPtr<char_t*>(binary_) + elfData_->text_offset, elfData_->text_size, ret);
    RT_LOG(
        RT_LOG_INFO, "text_offset:%" PRIu64 ", elfData_->text_size:%" PRIu64, elfData_->text_offset,
        elfData_->text_size);
    return RT_ERROR_NONE;
}

void* ElfProgram::Data()
{
    return ((binary_ != nullptr) && (elfData_ != nullptr)) ? (RtPtrToPtr<char_t*>(binary_) + elfData_->text_offset) :
                                                             nullptr;
}

bool ElfProgram::IsReadOnly()
{
    const rtChipType_t chipType = Runtime::Instance()->GetChipType();
    if (IS_SUPPORT_CHIP_FEATURE(chipType, RtOptionalFeatureType::RT_FEATURE_KERNEL_DATA_READ_ONLY)) {
        return false;
    }
    return (elfData_ != nullptr) ? (!elfData_->dataFlag) : true;
}

/**
 * Parse tiling key from kernel name. Make sure mix_aic/mix_aiv has been removed from the kernel name.
 * if there is no valid tiling key, will return RT_ERROR_INVALID_VALUE
 */
rtError_t ElfProgram::ParseTilingKey(const std::string& kernelName, uint64_t& tilingKey) const
{
    const auto pos = kernelName.rfind('_');
    const std::string tilingKeyStr = kernelName.substr(pos + 1U);
    if (tilingKeyStr.empty()) {
        return RT_ERROR_NONE;
    }

    if (!IsStringNumeric(tilingKeyStr)) {
        return RT_ERROR_NONE;
    }

    const rtError_t ret = Runtime::Instance()->GetTilingValue(tilingKeyStr, tilingKey);
    if (ret != RT_ERROR_NONE) {
        tilingKey = 0ULL;
    }
    return ret;
}

static void SwapMixKernelOffsetAndLength(Kernel* const kernelTmp, const RtKernel* const kernel)
{
    const RtKernelMetaInfo* const metaInfo = &(kernel->metaInfo);
    // swap offset
    kernelTmp->SetOffset2(kernelTmp->Offset_());
    kernelTmp->SetOffset(static_cast<uint32_t>(kernel->offset));

    // swap minStackSize
    kernelTmp->SetMinStackSize2(kernelTmp->GetMinStackSize1());
    kernelTmp->SetMinStackSize1(metaInfo->minStackSize);

    // swap length
    uint32_t kernelLen1;
    uint32_t kernelLen2; // useless
    kernelTmp->GetKernelLength(kernelLen1, kernelLen2);
    kernelTmp->SetKernelLength1(static_cast<uint32_t>(kernel->length));
    kernelTmp->SetKernelLength2(kernelLen1);
}

void ElfProgram::SetKernelAttribute(const RtKernel* const kernel, Kernel* const kernelObj)
{
    const RtKernelMetaInfo* const metaInfo = &(kernel->metaInfo);
    const uint32_t nameOffset = AppendKernelName(kernel->name);
    kernelObj->SetStlKernelByKernelName(kernel->name);
    kernelObj->SetNameOffset(nameOffset);
    kernelObj->SetDfxAddr(metaInfo->dfxAddr);
    kernelObj->SetDfxSize(metaInfo->dfxSize);
    kernelObj->SetElfDataFlag(metaInfo->elfDataFlag);
    kernelObj->SetKernelLength1(static_cast<uint32_t>(kernel->length));
    kernelObj->SetMinStackSize1(metaInfo->minStackSize);
    kernelObj->SetUserParaNum(metaInfo->userArgsNum);
    kernelObj->SetKernelVfType_(metaInfo->kernelVfType);
    kernelObj->SetShareMemSize_(metaInfo->shareMemSize);
    kernelObj->SetFuncType(metaInfo->funcType);
    kernelObj->SetTaskRation(metaInfo->taskRation);
    kernelObj->SetSchedMode(metaInfo->schedMode);
    kernelObj->SetFunctionEntryType(metaInfo->funcEntryType);
    kernelObj->SetParamTotalSize(metaInfo->paramTotalSize);
    kernelObj->SetParamInfos(metaInfo->paramInfos);
    kernelObj->SetParamCount(metaInfo->paramCount);
    kernelObj->SetHasParamSummary(metaInfo->hasParamSummary);
    kernelObj->SetEarlyStartEnable(metaInfo->earlyStartEnable);
    kernelObj->SetCompatMode(metaInfo->compatMode);

    uint16_t sysParamNum = 0U;
    if (kernelObj->IsSupportOverFlow()) {
        sysParamNum++;
    }
    const Runtime* const runtime = Runtime::Instance();
    NULL_PTR_RETURN_DIRECTLY(runtime);
    if ((IS_SUPPORT_CHIP_FEATURE(
            Runtime::Instance()->GetChipType(), RtOptionalFeatureType::RT_FEATURE_TASK_FFTS_PLUS)) &&
        !IsMetaFlagSupprotFfts() &&
        (IsSupportInterCoreSync() || (metaInfo->crossCoreSync == FUNC_USE_SYNC) ||
         (kernelObj->GetMixType() != NO_MIX))) {
        kernelObj->SetIsNeedSetFftsAddrInArg(true);
        sysParamNum++;
    }
    kernelObj->SetSystemParaNum(sysParamNum);
    RT_LOG(
        RT_LOG_INFO,
        "kernel_name=%s, kernelAttrType=%s, userParamNum=%hu, sysParamNum=%hu, "
        "IsNeedSetFftsAddrInArg=%u, isSupportOverFlow=%u, elfDataFlag=%d, earlyStartEnable=%d",
        kernel->name, KernelAttrTypeToString(kernelObj->GetKernelAttrType()).c_str(), kernelObj->GetUserParaNum(),
        kernelObj->GetSystemParaNum(), kernelObj->IsNeedSetFftsAddrInArg(), kernelObj->IsSupportOverFlow(),
        kernelObj->ElfDataFlag(), kernelObj->GetEarlyStartEnable());
    return;
}

rtError_t ElfProgram::UnifiedKernelRegister()
{
    rtError_t error = RegisterAllKernelCommon();
    ERROR_RETURN(error, "register all kernel failed, retCode=%#x.", static_cast<uint32_t>(error));

    const std::map<std::string, Kernel*>& kernelNameMap = GetKernelNameMap();
    for (auto iter = kernelNameMap.begin(); iter != kernelNameMap.end(); ++iter) {
        Kernel* kernelObj = iter->second;
        /* not support tilingKey and not support function entry */
        if (kernelObj->GetFunctionEntryType() == KernelFunctionEntryType::KERNEL_TYPE_NOT_SUPPORT_FUNCTION_ENTRY) {
            continue;
        }

        /* kernelTable_ will maintain kernel and the function PutProgram() will release memory. */
        if (KernelTable_ == nullptr) {
            KernelTable_ = new (std::nothrow) rtKernelArray_t[GetKernelsCount()];
            COND_RETURN_AND_MSG_OUTER(
                KernelTable_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013,
                sizeof(rtKernelArray_t) * GetKernelsCount(), "new");
        }

        /* add kernel to KernelTable */
        bool isRepeated = false;
        error = AllKernelAdd(kernelObj, isRepeated);
        ERROR_RETURN(
            error, "add kernel to tilingKey table failed, kernel_name=%s, tilingKey=%llu.", kernelObj->Name_().c_str(),
            kernelObj->TilingKey());
    }

    return RT_ERROR_NONE;
}

rtError_t ElfProgram::RefreshSymbolAddr() { return RefreshSymbolAddress(elfData_); }

rtError_t ElfProgram::BinaryGetMetaNum(const rtBinaryMetaType type, size_t* numOfMeta)
{
    return GetBinaryMetaNum(elfData_, type, numOfMeta);
}

rtError_t ElfProgram::BinaryGetMetaInfo(
    const rtBinaryMetaType type, const size_t numOfMeta, void** data, const size_t* dataSize)
{
    return GetBinaryMetaInfo(elfData_, type, numOfMeta, data, dataSize);
}

rtError_t ElfProgram::FunctionGetMetaInfo(
    const std::string& kernelName, const rtFunctionMetaType type, void* data, const uint32_t length)
{
    return GetFunctionMetaInfo(elfData_, kernelName, type, data, length);
}

rtError_t ElfProgram::FunctionGetMetaInfoSize(
    const std::string& kernelName, const rtFunctionMetaType type, size_t* size)
{
    return GetFunctionMetaInfoSize(elfData_, kernelName, type, size);
}

rtError_t ElfProgram::GetGlobalSymbol(const char* name, uint64_t* offset, uint64_t* size) const
{
    NULL_PTR_RETURN_MSG(elfData_, RT_ERROR_INVALID_VALUE);

    auto it = elfData_->globalSymbolMap.find(name);
    if (it == elfData_->globalSymbolMap.end()) {
        RT_LOG(RT_LOG_ERROR, "global symbol %s not found", name);
        RT_LOG_OUTER_MSG_WITH_FUNC_DESC(
            ErrorCode::EE1011, "Obtaining global symbol information", name, "name",
            "The global symbol was not found in the binary");
        return RT_ERROR_SYMBOL_NOT_FOUND;
    }
    *offset = it->second.first;
    *size = it->second.second;
    return RT_ERROR_NONE;
}

void Program::RegCpuProgInfo(
    const void* data, const uint64_t length, const std::string& soName, const int32_t cpuRegMode,
    const bool isLoadFromFile)
{
    SaveBinaryData(data, length, isLoadFromFile);
    SetSoName(soName);

    cpuRegMode_ = cpuRegMode;

    return;
}

rtError_t Program::FreeCpuSoH2dMem(Device* const device, std::vector<void*>& allocatedMem) const
{
    RT_LOG(RT_LOG_DEBUG, "free cpu so start");
    rtError_t error = RT_ERROR_NONE;
    Driver* drv = device->Driver_();
    const uint32_t devId = static_cast<uint32_t>(device->Id_());
    for (auto& mem : allocatedMem) {
        RT_LOG(RT_LOG_DEBUG, "cpu kernel proc recycle memory");
        error = drv->DevMemFree(mem, devId);
        COND_PROC((error != RT_ERROR_NONE), RT_LOG(RT_LOG_ERROR, "free dev mem failed! error=%#x", error));
    }

    RT_LOG(RT_LOG_DEBUG, "free cpu so end");

    return RT_ERROR_NONE;
}

static bool IsNoNeedProcCpuH2DMem(const KernelRegisterType kernelRegType, const int32_t cpuRegMode)
{
    // cpuRegMode : 1 代表注册方式为so & json  2 代表通过LoadFromData
    return ((kernelRegType != RT_KERNEL_REG_TYPE_CPU) || ((cpuRegMode != 1) && (cpuRegMode != 2)));
}

// isLoadCpuSo  true 代表注册， false 代表卸载
rtError_t Program::ProcCpuKernelH2DMem(bool isLoadCpuSo, Device* const device)
{
    NULL_PTR_RETURN_MSG(device, RT_ERROR_DEVICE_NULL);
    if (IS_SUPPORT_CHIP_FEATURE(device->GetChipType(), RtOptionalFeatureType::RT_FEATURE_XPU)) {
        return RT_ERROR_NONE;
    }
    COND_RETURN_WITH_NOLOG(IsNoNeedProcCpuH2DMem(kernelRegType_, cpuRegMode_), RT_ERROR_NONE);
    rtError_t ret = RT_ERROR_NONE;
    std::vector<void*> allocMem;
    std::unique_ptr<Stream, void (*)(Stream*)> stm(
        StreamFactory::CreateStream(device, 0U, RT_STREAM_DEFAULT), [](Stream* ptr) { ptr->Destructor(); });
    COND_RETURN_AND_MSG_OUTER(stm == nullptr, RT_ERROR_STREAM_NEW, ErrorCode::EE1013, sizeof(Stream), "new");
    ret = stm->Setup();
    ERROR_RETURN_MSG_INNER(ret, "Stream setup failed, retCode=%#x.", static_cast<uint32_t>(ret));

    const std::function<void()> recycle = [&device, &allocMem, &stm, this]() {
        this->FreeCpuSoH2dMem(device, allocMem);
        const auto error = (stm->TearDown());
        // Disable thread stream destroy task will delete stream, other condition, we should delete stream here
        // Disable thread free in stream destroy task recycle, stream destroy task send in TearDown process.
        if ((error == RT_ERROR_NONE) && (!Runtime::Instance()->GetDisableThread())) {
            (void)stm.release();
        }
    };
    ScopeGuard procCpuKernelGuard(recycle);

    const uint32_t devId = static_cast<uint32_t>(device->Id_());
    void* devSoBuff = nullptr;
    if (isLoadCpuSo) {
        ret = AllocAndCopyHbmBufImpl(
            device, binary_, binarySize_, &devSoBuff, allocMem, "Copying an AI CPU shared object to device memory");
        ERROR_RETURN(ret, "devSoBuff alloc and copy failed! error=%#x", ret);
    }

    void* devSoName = nullptr;
    ret = AllocAndCopyHbmBufImpl(
        device, soName_.c_str(), soName_.size(), &devSoName, allocMem,
        "Copying an AI CPU shared object name to device memory");
    ERROR_RETURN(ret, "devSoName alloc and copy failed! error=%#x", ret);

    CpuSoBuf cpuSoBuf = {
        .kernelSoBuf = RtPtrToValue(devSoBuff),
        .kernelSoBufLen = static_cast<uint32_t>(binarySize_),
        .kernelSoName = RtPtrToValue(devSoName),
        .kernelSoNameLen = static_cast<uint32_t>(soName_.size())};

    void* args = nullptr;
    constexpr size_t argsSize = sizeof(CpuSoBuf);
    ret = AllocAndCopyHbmBufImpl(
        device, &cpuSoBuf, argsSize, &args, allocMem, "Copying AI CPU registration arguments to device memory");
    ERROR_RETURN(ret, "args alloc and copy failed! error=%#x", ret);

    const std::string opName = isLoadCpuSo ? LOAD_CPU_SO : DELETE_CPU_SO;
    const rtKernelLaunchNames_t launchName = {nullptr, opName.c_str(), ""};
    ERROR_RETURN_MSG_INNER(
        Runtime::Instance()->StartAicpuSd(device), "Failed to start the AI CPU service when launching a CPU kernel.");

    // only 1 so
    BatchProcCpuOpFromBufArgs batchCpuSo = {.soNum = 1U, .args = RtPtrToValue(args)};
    rtArgsEx_t argsInfo = {};
    argsInfo.args = &batchCpuSo;
    argsInfo.argsSize = static_cast<uint32_t>(sizeof(BatchProcCpuOpFromBufArgs));
    argsInfo.isNoNeedH2DCopy = 0U; // 0 is need h2d copy

    ret = LaunchAicpuKernelForCpuSo(&launchName, &argsInfo, stm.get());
    ERROR_RETURN(ret, "launch cpu kernel failed! error=%#x", ret);

    ret = stm->Synchronize(false, -1); // -1代表永不超时
    ERROR_RETURN(ret, "stream sync failed! error=%#x", ret);

    if (isLoadCpuSo && HasPrintfTlv() && device->IsAicpuDfxSupport() && !device->IsAicpuPrintfReady()) {
        RT_LOG(RT_LOG_DEBUG, "start to init aicpu printMem and send dfx task");
        ret = SetupAicpuPrintfDfx(device, devId);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_WARNING, "ProcAicpuPrintfDfx failed, retCode=%#x, aicpu printf will be disabled.", ret);
        }
    }
    return RT_ERROR_NONE;
}

rtError_t Program::CopySoAndNameToCurrentDevice()
{
    rtError_t ret = RT_ERROR_NONE;
    Context* curCtx = Runtime::Instance()->CurrentContext();
    CHECK_CONTEXT_VALID_WITH_RETURN(curCtx, RT_ERROR_CONTEXT_NULL);
    Device* device = curCtx->Device_();
    NULL_PTR_RETURN_MSG(device, RT_ERROR_DEVICE_NULL);
    if (!IsNewBinaryLoadFlow() || devicePtr_[device->Id_()] != nullptr) {
        RT_LOG(
            RT_LOG_DEBUG, "device_id=%u, handle=%p, isNewFlow=%d, already copied or copy not needed.", device->Id_(),
            static_cast<void*>(this), IsNewBinaryLoadFlow());
        return ret;
    }
    {
        const std::lock_guard<std::mutex> lock(devValidMutex_[device->Id_()]);
        if (devicePtr_[device->Id_()] != nullptr) {
            RT_LOG(RT_LOG_DEBUG, "device_id=%u, handle=%p, already copied.", device->Id_(), static_cast<void*>(this));
            return ret;
        }
        if (!isLazyLoad_ && (kernelRegType_ == RT_KERNEL_REG_TYPE_NON_CPU)) {
            ret = Load2Device();
            ERROR_RETURN(ret, "load program to device_id=%d failed, retCode=%#x", device->Id_(), ret);
        }
        kernelMapLock_.Lock();
        for (auto iter = kernelNameMap_.begin(); iter != kernelNameMap_.end();) {
            // Aicpu算子注册时，把KernelName,
            // soname存储至device侧，并把devAddr记录至kernel，从而args区无须填入kernelName, soname
            Kernel* kernel = iter->second;
            ret = StoreKernelLiteralNameToDevice(kernel);

            if (unlikely(ret != RT_ERROR_NONE)) {
                RT_LOG(
                    RT_LOG_ERROR, "Failed to store kernel %s literal name to device_id=%d, retCode=%#x",
                    iter->first.c_str(), device->Id_(), ret);
                kernelMapLock_.Unlock();
                return ret;
            } else {
                ++iter;
            }
        }
        kernelMapLock_.Unlock();

        ret = ProcCpuKernelH2DMem(true, device);
        ERROR_RETURN(ret, "cpu kernel send to aicpu failed device_id=%d, retCode=%#x", device->Id_(), ret);
        devicePtr_[device->Id_()] = device;
    }
    device->RegisterProgram(this);
    return RT_ERROR_NONE;
}

void Program::SetDeviceSoAndNameInvalid(const uint32_t deviceId)
{
    const std::lock_guard<std::mutex> lock(devValidMutex_[deviceId]);
    devicePtr_[deviceId] = nullptr;
    soNameDevAddrMap_[deviceId].clear();
    funcNameDevAddrMap_[deviceId].clear();
    baseAddr_[deviceId] = nullptr;
    baseAddrAlign_[deviceId] = nullptr;
}

bool Program::IsDeviceSoAndNameValid(const uint32_t deviceId)
{
    if (!IsNewBinaryLoadFlow()) {
        return true;
    }
    return devicePtr_[deviceId] != nullptr;
}

void Program::SetProgramInvalidToDevice(const uint32_t deviceId)
{
    RT_LOG(RT_LOG_DEBUG, "begin to delete program=%p from device_id=%u.", this, deviceId);
    while (true) {
        devValidMutex_[deviceId].lock();
        if (devicePtr_[deviceId] == nullptr) {
            devValidMutex_[deviceId].unlock();
            break;
        }
        Device* dev = devicePtr_[deviceId];
        if (dev->ProgramSetMutexTryLock()) {
            dev->UnRegisterProgram(this);
            devicePtr_[deviceId] = nullptr;
            dev->ProgramSetMutexUnLock();
            devValidMutex_[deviceId].unlock();
            break;
        } else {
            devValidMutex_[deviceId].unlock();
            std::this_thread::sleep_for(std::chrono::microseconds(10U));
        }
    }
    RT_LOG(RT_LOG_DEBUG, "delete program=%p from device_id=%u end.", this, deviceId);
    return;
}

rtError_t Program::FreeSoAndNameByDeviceId(const uint32_t deviceId)
{
    rtError_t error = RT_ERROR_NONE;
    {
        const std::lock_guard<std::mutex> lock(devValidMutex_[deviceId]);
        if (devicePtr_[deviceId] == nullptr) {
            return RT_ERROR_NONE;
        }
        error = Runtime::Instance()->BinaryUnLoad(devicePtr_[deviceId], this);
    }
    SetProgramInvalidToDevice(deviceId);
    return error;
}

rtError_t BinaryMemAdvise(
    void* const devMem, const uint64_t devSize, rtAdviseMemType adviseType, const Device* const device,
    const bool readonly)
{
    if (!readonly) {
        return RT_ERROR_NONE;
    }

    const uint32_t devId = device->Id_();
    Driver* const curDrv = device->Driver_();

    rtError_t error = curDrv->MemAdvise(devMem, devSize, static_cast<uint32_t>(adviseType), devId);
    // for compatibility between new and old packages, do not handle RT_ERROR_DRV_NOT_SUPPORT and RT_ERROR_DRV_INPUT.
    if ((error != RT_ERROR_NONE) && (error != RT_ERROR_DRV_NOT_SUPPORT) && (error != RT_ERROR_DRV_INPUT)) {
        RT_LOG(
            RT_LOG_ERROR,
            "advise memory, retCode=%#x, dev_mem=%p, dev_size=%" PRIu64 ", advise_type=%d(%s), device_id=%u.",
            static_cast<uint32_t>(error), devMem, devSize, adviseType,
            (adviseType == RT_ADVISE_ACCESS_READONLY) ? "ADVISE_ACCESS_READONLY" : "ADVISE_ACCESS_READWRITE", devId);
        return error;
    }

    RT_LOG(
        RT_LOG_INFO,
        "advise memory, dev_mem=%p, dev_size=%" PRIu64 ", advise_type=" RT_ENUM_LOG_FORMAT("%d") ", device_id=%u.",
        devMem, devSize, RT_ENUM_LOG_VALUE(static_cast<int32_t>(adviseType), RtAdviseMemTypeToString(adviseType)),
        devId);
    return RT_ERROR_NONE;
}

TIMESTAMP_EXTERN(BinaryMemCpy);

rtError_t Program::BinaryMemCopySync(
    void* const devMem, const uint32_t adviseSize, const uint32_t size, const void* const data,
    const Device* const device, const bool readonly)
{
    const uint32_t devId = device->Id_();
    Driver* const curDrv = device->Driver_();

    RT_LOG(
        RT_LOG_INFO, "binary memcpy to dev_mem, dev_mem=%p, adviseSize=%u, size=%u, device_id=%u, readonly=%d.", devMem,
        adviseSize, size, devId, readonly);

    // in the UB scenario, read-only memory cannot be directly copied from host to device (H2D).
    // the memory needs to be set as readable and writable first.
    rtError_t error = BinaryMemAdvise(devMem, adviseSize, RT_ADVISE_ACCESS_READWRITE, device, readonly);
    ERROR_RETURN(
        error,
        "advise dev_mem failed, adviseSize=%u(bytes),"
        "type=%s, retCode=%#x, device_id=%u.",
        adviseSize, "ADVISE_ACCESS_READWRITE(3)", static_cast<uint32_t>(error), devId);

    TIMESTAMP_BEGIN(BinaryMemCpy);
    error = curDrv->MemCopySync(
        devMem, static_cast<uint64_t>(size), data, static_cast<uint64_t>(size), RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN_MSG_INNER(
        error,
        "Failed to copy the binary to device memory, size=%u(bytes), "
        "type=%s, retCode=%#x, device_id=%u.",
        size, MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error), devId);
    TIMESTAMP_END(BinaryMemCpy);

    // after the host-to-device (H2D) transfer is completed, the memory needs to be set as read-only.
    error = BinaryMemAdvise(devMem, adviseSize, RT_ADVISE_ACCESS_READONLY, device, readonly);
    ERROR_RETURN(
        error,
        "advise dev_mem failed, adviseSize=%u(bytes),"
        "type=%s, retCode=%#x, device_id=%u.",
        adviseSize, "ADVISE_ACCESS_READONLY(2)", static_cast<uint32_t>(error), devId);

    return RT_ERROR_NONE;
}

rtError_t Program::BinaryPoolMemCopySync(
    void* const devMem, const uint32_t size, const void* const data, const Device* const device, const bool readonly)
{
    const uint32_t devId = device->Id_();
    Driver* const curDrv = device->Driver_();
    // 使用 GetPoolMemInfo 原子化获取 baseAddr 和 adviseMutex，消除 TOCTOU 竞争
    PoolMemInfo poolInfo = device->GetKernelMemoryPool()->GetPoolMemInfo(devMem);
    void* const baseAddr = const_cast<void*>(poolInfo.baseAddr);
    // lock the current memory pool block.
    std::lock_guard<std::mutex> lock(*(poolInfo.adviseMutex));

    RT_LOG(
        RT_LOG_INFO, "binary memcpy to pool_mem, dev_mem=%p, size=%u, device_id=%u, readonly=%d.", devMem, size, devId,
        readonly);

    // in the UB scenario, read-only memory cannot be directly copied from host to device (H2D).
    // the memory needs to be set as readable and writable first.
    rtError_t error = BinaryMemAdvise(baseAddr, size, RT_ADVISE_ACCESS_READWRITE, device, readonly);
    ERROR_RETURN(
        error,
        "advise pool_mem failed, size=%u(bytes),"
        "type=%s, retCode=%#x, device_id=%u.",
        size, "ADVISE_ACCESS_READWRITE(3)", static_cast<uint32_t>(error), devId);

    TIMESTAMP_BEGIN(BinaryMemCpy);
    error = curDrv->MemCopySync(
        devMem, static_cast<uint64_t>(size), data, static_cast<uint64_t>(size), RT_MEMCPY_HOST_TO_DEVICE);
    ERROR_RETURN_MSG_INNER(
        error,
        "Failed to copy the binary to device memory, size=%u(bytes), "
        "type=%s, retCode=%#x, device_id=%u.",
        size, MemcpyKindToStr(RT_MEMCPY_HOST_TO_DEVICE), static_cast<uint32_t>(error), devId);
    TIMESTAMP_END(BinaryMemCpy);

    // after the host-to-device (H2D) transfer is completed, the memory needs to be set as read-only.
    error = BinaryMemAdvise(baseAddr, size, RT_ADVISE_ACCESS_READONLY, device, readonly);
    ERROR_RETURN(
        error,
        "advise pool_mem failed, size=%u(bytes),"
        "type=%s, retCode=%#x, device_id=%u.",
        size, "ADVISE_ACCESS_READONLY(2)", static_cast<uint32_t>(error), devId);

    return RT_ERROR_NONE;
}

/* 剥离掉kernelName的_mix_aic/_mix_aiv的后缀 */
std::string ElfProgram::AdjustKernelName(const std::string& kernelName) const
{
    std::string tripKernelName = kernelName;
    const std::string mixAicName = "_mix_aic";
    const std::string mixAivName = "_mix_aiv";

    const auto mixAicPos = tripKernelName.rfind(mixAicName);
    if (mixAicPos != std::string::npos) {
        (void)tripKernelName.erase(mixAicPos, mixAicName.length());
        return tripKernelName;
    }

    const auto mixAivPos = tripKernelName.rfind(mixAivName);
    if (mixAivPos != std::string::npos) {
        (void)tripKernelName.erase(mixAivPos, mixAivName.length());
        return tripKernelName;
    }

    return tripKernelName;
}

/* the relation of kernelName/func type/kernel type/mix type:
   kernelName    funcType            coreCrossSync    kernelType                    mixType
   add           AICORE              NO               RT_KERNEL_ATTR_TYPE_AICORE    NO_MIX
   add           AIC                 NO               RT_KERNEL_ATTR_TYPE_CUBE      NO_MIX
   add           AIV                 NO               RT_KERNEL_ATTR_TYPE_VECTOR    NO_MIX
   add           AIC                 YES              RT_KERNEL_ATTR_TYPE_CUBE      MIX_AIC
   add           AIV                 YES              RT_KERNEL_ATTR_TYPE_VECTOR    MIX_AIV
   add_mic_aic   AIC_MAIN            /                RT_KERNEL_ATTR_TYPE_MIX       MIX_AIC_AIV_MAIN_AIC
   add_mic_aiv   AIC_MAIN            /                RT_KERNEL_ATTR_TYPE_MIX       MIX_AIC_AIV_MAIN_AIC
   add_mic_aic   AIV_MAIN            /                RT_KERNEL_ATTR_TYPE_MIX       MIX_AIC_AIV_MAIN_AIV
   add_mic_aiv   AIV_MAIN            /                RT_KERNEL_ATTR_TYPE_MIX       MIX_AIC_AIV_MAIN_AIV
   add_mic_aic   AIC_ROLLBACK        NO               RT_KERNEL_ATTR_TYPE_CUBE      NO_MIX
   add_mic_aiv   AIV_ROLLBACK        NO               RT_KERNEL_ATTR_TYPE_VECTOR    NO_MIX
   add_mic_aic   AIC_ROLLBACK        YES              RT_KERNEL_ATTR_TYPE_CUBE      MIX_AIC
   add_mic_aiv   AIV_ROLLBACK        YES              RT_KERNEL_ATTR_TYPE_VECTOR    MIX_AIV
 */
rtError_t ElfProgram::GetKernelTypeAndMixTypeByMetaInfo(
    const RtKernel* const elfkernelInfo, rtKernelAttrType& kernelAttrType, uint8_t& mixType)
{
    const RtKernelMetaInfo* const metaInfo = &(elfkernelInfo->metaInfo);
    uint32_t funcType = metaInfo->funcType;
    uint32_t crossCoreSync = metaInfo->crossCoreSync;
    std::string kernelName = elfkernelInfo->name;
    const std::string mixAicName = "_mix_aic";
    const std::string mixAivName = "_mix_aiv";
    rtError_t result = RT_ERROR_NONE;
    mixType = static_cast<uint8_t>(NO_MIX);

    switch (funcType) {
        case KERNEL_FUNCTION_TYPE_AICORE:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_AICORE;
            if (kernelName.rfind(mixAicName) != std::string::npos) {
                mixType = static_cast<uint8_t>(MIX_AIC);
            } else if (kernelName.rfind(mixAivName) != std::string::npos) {
                mixType = static_cast<uint8_t>(MIX_AIV);
            }
            break;
        case KERNEL_FUNCTION_TYPE_AIC:
        case KERNEL_FUNCTION_TYPE_AIC_ROLLBACK:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_CUBE;
            if (crossCoreSync == FUNC_USE_SYNC) {
                mixType = static_cast<uint8_t>(MIX_AIC);
            }
            break;
        case KERNEL_FUNCTION_TYPE_AIV:
        case KERNEL_FUNCTION_TYPE_AIV_ROLLBACK:
            kernelAttrType = RT_KERNEL_ATTR_TYPE_VECTOR;
            if (crossCoreSync == FUNC_USE_SYNC) {
                mixType = static_cast<uint8_t>(MIX_AIV);
            }
            break;
        case KERNEL_FUNCTION_TYPE_MIX_AIC_MAIN:
        case KERNEL_FUNCTION_TYPE_MIX_AIV_MAIN:
            if (kernelName.rfind(mixAicName) != std::string::npos) {
                kernelAttrType = RT_KERNEL_ATTR_TYPE_CUBE;
                mixType = static_cast<uint8_t>(MIX_AIC);
            } else if (kernelName.rfind(mixAivName) != std::string::npos) {
                kernelAttrType = RT_KERNEL_ATTR_TYPE_VECTOR;
                mixType = static_cast<uint8_t>(MIX_AIV);
            } else {
                result = RT_ERROR_INVALID_VALUE;
            }
            break;

        default:
            break;
    }

    if (result != RT_ERROR_NONE) {
        RT_LOG(
            RT_LOG_ERROR, "Get kernel type and mix type failed, kernelName=%s, funcType=%lu, crossCoreSync=%lu.",
            elfkernelInfo->name, funcType, crossCoreSync);
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            RtFmtMsg(
                "Kernel %s is marked as a mixed kernel, but its name contains neither _mix_aic nor _mix_aiv",
                elfkernelInfo->name));
    }

    return result;
}

void ElfProgram::GetKernelTypeAndMixTypeByName(
    const std::string& kernelName, rtKernelAttrType& kernelAttrType, uint8_t& mixType) const
{
    const std::string mixAicName = "_mix_aic";
    const std::string mixAivName = "_mix_aiv";

    const auto mixAicPos = kernelName.rfind(mixAicName);
    if (mixAicPos != std::string::npos) {
        kernelAttrType = RT_KERNEL_ATTR_TYPE_CUBE;
        mixType = static_cast<uint8_t>(MIX_AIC);
        return;
    }

    const auto mixAivPos = kernelName.rfind(mixAivName);
    if (mixAivPos != std::string::npos) {
        kernelAttrType = RT_KERNEL_ATTR_TYPE_VECTOR;
        mixType = static_cast<uint8_t>(MIX_AIV);
        return;
    }

    return;
}

rtError_t ElfProgram::GetKernelTypeAndMixType(
    const RtKernel* const elfkernelInfo, rtKernelAttrType& kernelAttrType, uint8_t& mixType) const
{
    const RtKernelMetaInfo* const metaInfo = &(elfkernelInfo->metaInfo);
    kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);
    mixType = static_cast<uint8_t>(NO_MIX);
    rtError_t error = GetKernelTypeAndMixTypeByMetaInfo(elfkernelInfo, kernelAttrType, mixType);
    ERROR_RETURN(error, "Get kernel type and mix type failed, retCode=%#x.", static_cast<uint32_t>(error));

    COND_RETURN_INFO(
        (kernelAttrType != static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)), RT_ERROR_NONE,
        "Get kernel type success, kernelName=%s, "
        "funcType=" RT_ENUM_LOG_FORMAT("%u") ", kernelAttrType=%s, mixType=" RT_ENUM_LOG_FORMAT("%hhu"),
        elfkernelInfo->name, RT_ENUM_LOG_VALUE(metaInfo->funcType, KernelFunctionTypeToString(metaInfo->funcType)),
        KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(mixType, RtMixTypeToString(static_cast<RtMixType>(mixType))));

    GetKernelTypeAndMixTypeByName(elfkernelInfo->name, kernelAttrType, mixType);
    COND_RETURN_INFO(
        (kernelAttrType != static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID)), RT_ERROR_NONE,
        "Get kernel type success, kernelName=%s, "
        "funcType=" RT_ENUM_LOG_FORMAT("%u") ", kernelAttrType=%s, mixType=" RT_ENUM_LOG_FORMAT("%hhu"),
        elfkernelInfo->name, RT_ENUM_LOG_VALUE(metaInfo->funcType, KernelFunctionTypeToString(metaInfo->funcType)),
        KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(mixType, RtMixTypeToString(static_cast<RtMixType>(mixType))));

    kernelAttrType = GetDefaultKernelAttrType();

    RT_LOG(
        RT_LOG_INFO,
        "Get kernel type success, kernelName=%s, "
        "funcType=" RT_ENUM_LOG_FORMAT("%u") ", kernelAttrType=%s, mixType=" RT_ENUM_LOG_FORMAT("%hhu"),
        elfkernelInfo->name, RT_ENUM_LOG_VALUE(metaInfo->funcType, KernelFunctionTypeToString(metaInfo->funcType)),
        KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(mixType, RtMixTypeToString(static_cast<RtMixType>(mixType))));

    return RT_ERROR_NONE;
}

rtError_t ElfProgram::BuildNewKernel(
    const std::string tripKernelName, const RtKernel* const elfkernelInfo, Kernel*& kernel)
{
    kernel = nullptr;
    const RtKernelMetaInfo* const metaInfo = &(elfkernelInfo->metaInfo);
    rtKernelAttrType kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);
    uint8_t mixType = static_cast<uint8_t>(NO_MIX);
    uint64_t tilingKey = 0UL;

    /* 获取kernelType和mixType */
    rtError_t error = GetKernelTypeAndMixType(elfkernelInfo, kernelAttrType, mixType);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    // 1. not support function entry info but support old tilingKey process
    (void)ParseTilingKey(tripKernelName, tilingKey);
    // 2. support function entry info
    if (metaInfo->funcEntryType == KernelFunctionEntryType::KERNEL_TYPE_FUNCTION_ENTRY) {
        RT_LOG(RT_LOG_INFO, "support function entry mode.");
        tilingKey = metaInfo->functionEntry;
    }

    Kernel* kernelObj = new (std::nothrow) Kernel(
        tripKernelName.c_str(), tilingKey, this, kernelAttrType, static_cast<uint32_t>(elfkernelInfo->offset), 0U,
        mixType);
    COND_RETURN_AND_MSG_OUTER((kernelObj == nullptr), RT_ERROR_KERNEL_NEW, ErrorCode::EE1013, sizeof(Kernel), "new");

    // set other attrs
    SetKernelAttribute(elfkernelInfo, kernelObj);
    (void)GetPrefetchCnt(kernelObj);

    RT_LOG(
        RT_LOG_INFO,
        // clang-format off
        "new kernel success, size=%zu, programId=%u, original kernel_name=%s, register kernel_name=%s, "
        "tilingKey=%llu, functionEntry=%llu, funcType=" RT_ENUM_LOG_FORMAT("%u")
        ", kernelAttrType=%s, mixType=" RT_ENUM_LOG_FORMAT("%hu") ", taskRation=%u, "
        "offset=%u, dfxAddr=%#" PRIu64 ", dfxSize=%u, earlyStartEnable=%d",
        // clang-format on
        sizeof(Kernel), Id_(), elfkernelInfo->name, tripKernelName.c_str(), tilingKey, metaInfo->functionEntry,
        RT_ENUM_LOG_VALUE(metaInfo->funcType, KernelFunctionTypeToString(metaInfo->funcType)),
        KernelAttrTypeToString(kernelAttrType).c_str(),
        RT_ENUM_LOG_VALUE(mixType, RtMixTypeToString(static_cast<RtMixType>(mixType))), metaInfo->taskRation,
        static_cast<uint32_t>(elfkernelInfo->offset), static_cast<uint64_t>(RtPtrToPtr<uintptr_t>(metaInfo->dfxAddr)),
        metaInfo->dfxSize, metaInfo->earlyStartEnable);
    kernel = kernelObj;
    return RT_ERROR_NONE;
}

rtError_t ElfProgram::MergeKernel(const RtKernel* const elfkernelInfo, Kernel* oldKernel)
{
    const RtKernelMetaInfo* const metaInfo = &(elfkernelInfo->metaInfo);
    rtKernelAttrType oldKernelAttrType = oldKernel->GetKernelAttrType();
    uint8_t oldMixType = oldKernel->GetMixType();
    rtKernelAttrType kernelAttrType = static_cast<rtKernelAttrType>(RT_KERNEL_ATTR_TYPE_INVALID);
    uint8_t mixType = static_cast<uint8_t>(NO_MIX);

    /* 获取kernelType和mixType */
    rtError_t error = GetKernelTypeAndMixType(elfkernelInfo, kernelAttrType, mixType);
    COND_RETURN_WITH_NOLOG((error != RT_ERROR_NONE), error);

    /* kernelName is same, check mix type and kernelAttrType
       1. old kernel offset2 must be 0
       2. mixType is cannot be no_mix, mix type must be mix_aic/mix_aiv
     */
    if ((oldKernel->Offset2_() != 0ULL) || (oldMixType == mixType) || (mixType == static_cast<uint8_t>(NO_MIX))) {
        RT_LOG(
            RT_LOG_ERROR,
            "found the previous mix kernel but conflict. "
            "found kernel name=[%s], kernelAttrType=%s, mixType=%s, offset2=%u, "
            "current kernel name=[%s], kernelAttrType=%s, mixType=%s",
            oldKernel->Name_().c_str(), KernelAttrTypeToString(oldKernelAttrType).c_str(),
            KernelMixTypeToString(oldMixType).c_str(), oldKernel->Offset2_(), elfkernelInfo->name,
            KernelAttrTypeToString(kernelAttrType).c_str(), KernelMixTypeToString(mixType).c_str());
        RT_LOG_OUTER_MSG_IMPL(
            ErrorCode::EE1014,
            RtFmtMsg("The mix kernel %s conflicts with another kernel of the same name", elfkernelInfo->name));
        return RT_ERROR_INVALID_VALUE;
    }

    const uint16_t kernelTmpMixType = oldKernel->GetMixType();
    if (unlikely(oldMixType == static_cast<uint8_t>(MIX_AIV))) {
        // make sure offset1 is always mix_aic and offset2 is mix_aiv.
        SwapMixKernelOffsetAndLength(oldKernel, elfkernelInfo);
    } else {
        // this is the major case.
        oldKernel->SetOffset2(static_cast<uint32_t>(elfkernelInfo->offset));
        oldKernel->SetKernelLength2(static_cast<uint32_t>(elfkernelInfo->length));
        oldKernel->SetMinStackSize2(metaInfo->minStackSize);

        // kernelVfType && shareMemSize is used for simt, need set value with aiv kernel
        oldKernel->SetKernelVfType_(metaInfo->kernelVfType);
        oldKernel->SetShareMemSize_(metaInfo->shareMemSize);
    }
    oldKernel->SetMixMinStackSize();

    const auto rtInstance = Runtime::Instance();
    DevProperties properties;
    const auto error1 = GET_DEV_PROPERTIES(rtInstance->GetChipType(), properties);
    if ((error1 == RT_ERROR_NONE) && (properties.cvArchType != DeviceCvArchType::CV_ARCH_SEPARATION)) {
        // case 1: cv is not separated
        oldKernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_AICORE);
        oldKernel->SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIC));
    } else if (
        (oldKernel->GetFuncType() == KERNEL_FUNCTION_TYPE_MIX_AIC_MAIN) ||
        (oldKernel->GetFuncType() == KERNEL_FUNCTION_TYPE_MIX_AIV_MAIN)) {
        // case 2: cv is separated, judge by functionType
        uint8_t mergeMixType = (metaInfo->funcType == static_cast<uint32_t>(KERNEL_FUNCTION_TYPE_MIX_AIC_MAIN)) ?
                                   static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIC) :
                                   static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIV);
        oldKernel->SetMixType(mergeMixType);
        oldKernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_MIX);
    } else {
        // case 3: cv is separated, old and traditional mix kernels, only judge by name
        oldKernel->SetMixType(static_cast<uint8_t>(MIX_AIC_AIV_MAIN_AIC));
        oldKernel->SetKernelAttrType(RT_KERNEL_ATTR_TYPE_MIX);
    }

    oldKernel->SetEarlyStartEnable(oldKernel->GetEarlyStartEnable() || metaInfo->earlyStartEnable);
    if (metaInfo->compatMode == 1U) {
        oldKernel->SetCompatMode(1U);
    }

    (void)GetPrefetchCnt(oldKernel);

    RT_LOG(
        RT_LOG_INFO,
        "merge kernel success, programId=%u, kernel name=[%s], offset1=%u, offset2=%u, "
        "mixType1=" RT_ENUM_LOG_FORMAT("%hu") ", mixType2=" RT_ENUM_LOG_FORMAT(
            "%hu") ", final mixType=" RT_ENUM_LOG_FORMAT("%hu") ", final kernelAttrType=%s, kernelVfType=%u, "
                                                                "shareMemSize=%u",
        Id_(), oldKernel->Name_().c_str(), oldKernel->Offset_(), oldKernel->Offset2_(),
        RT_ENUM_LOG_VALUE(kernelTmpMixType, RtMixTypeToString(static_cast<RtMixType>(kernelTmpMixType))),
        RT_ENUM_LOG_VALUE(mixType, RtMixTypeToString(static_cast<RtMixType>(mixType))),
        RT_ENUM_LOG_VALUE(oldKernel->GetMixType(), RtMixTypeToString(static_cast<RtMixType>(oldKernel->GetMixType()))),
        KernelAttrTypeToString(oldKernel->GetKernelAttrType()).c_str(), oldKernel->KernelVfType_(),
        oldKernel->ShareMemSize_());
    return RT_ERROR_NONE;
}

rtError_t ElfProgram::RegisterAllKernelCommon(void)
{
    if ((kernels_ == nullptr) || (GetKernelsCount() == 0U)) {
        RT_LOG(RT_LOG_INFO, "kernels is empty, kernelCount=%u", GetKernelsCount());
        return RT_ERROR_NONE;
    }

    for (uint32_t idx = 0U; idx < GetKernelsCount(); idx++) {
        const RtKernel* const elfKernelInfo = &kernels_[idx];

        /* 去掉kernelName的_mix_aic/_mix_aiv的后缀 */
        rtError_t error;
        const std::string tripKernelName = AdjustKernelName(elfKernelInfo->name);
        COND_RETURN_AND_MSG_OUTER(
            tripKernelName.empty(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1014,
            "The kernel name in the operator binary file is empty");

        Kernel* kernelTmp = const_cast<Kernel*>(GetKernelByName(tripKernelName.c_str()));
        if (kernelTmp != nullptr) {
            error = MergeKernel(elfKernelInfo, kernelTmp);
            ERROR_RETURN(
                error, "merge kernel failed, kernelName=%s. retCode=%#x.", tripKernelName.c_str(),
                static_cast<uint32_t>(error));
            continue;
        }

        Kernel* kernelObj = nullptr;
        error = BuildNewKernel(tripKernelName, elfKernelInfo, kernelObj);
        COND_RETURN_ERROR(
            (kernelObj == nullptr), error, "Kernel register failed, build new Kernel failed, kernelName=%s.",
            elfKernelInfo->name);

        error = KernelNameMapAdd(kernelObj);
        COND_PROC_RETURN_ERROR(error != RT_ERROR_NONE, error, ResetEmbeddedInnerHandle<Kernel>(kernelObj);
                               DELETE_O(kernelObj);, "Add kernel failed, retCode=%#x.", static_cast<uint32_t>(error));
    }
    return RT_ERROR_NONE;
}

rtError_t Program::CopyTilingTabToDev(
    Context* const sourceContext, const Device* const targetDevice, void** const devCopyMem,
    uint32_t* const tilingTabLen)
{
    rtError_t ret;
    rtError_t error;
    Module* const module = !IsNewBinaryLoadFlow() ? sourceContext->GetModule(this) : nullptr;
    uint32_t kernelLen;
    void* devMem = nullptr;
    uint32_t copyLen = 0U;
    Driver* const curDrv = targetDevice->Driver_();
    if (targetDevice->IsSupportFeature(RtOptionalFeatureType::RT_FEATURE_KERNEL_TILING_TAB_COPY_V2)) {
        /* 构建拷贝的内容 */
        TilingTablForDavid* tilingTab = nullptr;
        ret = BuildTilingTblForDavid(module, &tilingTab, &kernelLen);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "BuildTilingTblForDavid failed, program_id=%u, device_id=%u, retCode=%#x.", Id_(),
                targetDevice->Id_(), static_cast<uint32_t>(ret));
            return ret;
        }
        copyLen = static_cast<uint32_t>(kernelLen * sizeof(TilingTablForDavid));
        /* 拷贝内容到device */
        error = curDrv->DevMemAllocWithBackupFlag(
            &devMem, static_cast<uint64_t>(copyLen), RT_MEMORY_TS, targetDevice->Id_());
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "DevMemAlloc fail copyLen=%u.", copyLen);
            if (devMem != nullptr) {
                (void)curDrv->DevMemFree(devMem, targetDevice->Id_());
            }
            DestroyTilingTblForDavid(tilingTab);
            return error;
        }
        error = curDrv->MemCopySync(
            devMem, static_cast<uint64_t>(copyLen), tilingTab, static_cast<uint64_t>(copyLen),
            RT_MEMCPY_HOST_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "MemCopySync H2D failed, program_id=%u, device_id=%u, copyLen=%u bytes, retCode=%#x.",
                Id_(), targetDevice->Id_(), copyLen, static_cast<uint32_t>(error));
            if (devMem != nullptr) {
                (void)curDrv->DevMemFree(devMem, targetDevice->Id_());
            }
            DestroyTilingTblForDavid(tilingTab);
            return error;
        }
        RT_LOG(
            RT_LOG_INFO, "Load on device devMem=%p,copyLen=%u,deviceId=%u,kernelLen=%u", devMem, copyLen,
            targetDevice->Id_(), kernelLen);
        DestroyTilingTblForDavid(tilingTab);
    } else {
        /* 构建拷贝的内容 */
        TilingTabl* tilingTab = nullptr;
        ret = BuildTilingTbl(&tilingTab, &kernelLen);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "BuildTilingTbl fail");
            return ret;
        }
        copyLen = static_cast<uint32_t>(kernelLen * sizeof(TilingTabl));
        /* 拷贝内容到device */
        DevMemAllocConfig allocConfig = {};
        allocConfig.starsTillingFlag = sourceContext->Device_()->IsSupportFeature(
            RtOptionalFeatureType::RT_FEATURE_KERNEL_TILING_TABLE_PHY_CONTIGUOUS);
        allocConfig.type = DevMemBackupType::SNAPSHOT_REQUIRED_BACKUP;
        const uint64_t drvFlag = NpuDriver::BuildDevMemAllocFlag(targetDevice->Id_(), &allocConfig);
        error = curDrv->DevMemAllocWithFlag(
            &devMem, static_cast<uint64_t>(copyLen), RT_MEMORY_TS, targetDevice->Id_(), &allocConfig, drvFlag);
        if (error != RT_ERROR_NONE) {
            RT_LOG(RT_LOG_ERROR, "DevMemAlloc fail copyLen=%u.", copyLen);
            if (devMem != nullptr) {
                (void)curDrv->DevMemFree(devMem, targetDevice->Id_());
            }
            DestroyTilingTbl(tilingTab);
            return error;
        }
        error = curDrv->MemCopySync(
            devMem, static_cast<uint64_t>(copyLen), tilingTab, static_cast<uint64_t>(copyLen),
            RT_MEMCPY_HOST_TO_DEVICE);
        if (error != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "MemCopySync H2D failed, program_id=%u, device_id=%u, copyLen=%u bytes, retCode=%#x.",
                Id_(), targetDevice->Id_(), copyLen, static_cast<uint32_t>(error));
            if (devMem != nullptr) {
                (void)curDrv->DevMemFree(devMem, targetDevice->Id_());
            }
            DestroyTilingTbl(tilingTab);
            return error;
        }
        RT_LOG(
            RT_LOG_INFO, "Load on device devMem=%p,copyLen=%u,deviceId=%u,kernelLen=%u", devMem, copyLen,
            targetDevice->Id_(), kernelLen);
        DestroyTilingTbl(tilingTab);
    }
    *devCopyMem = devMem;
    *tilingTabLen = kernelLen;
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
