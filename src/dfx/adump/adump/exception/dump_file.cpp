/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "dump_file.h"
#include <sstream>
#include "runtime/mem.h"
#include "sys_utils.h"
#include "str_utils.h"
#include "dump_datatype.h"
#include "dump_memory.h"
#include "log/hdc_log.h"
#include "log/adx_log.h"
#include "adump_dsmi.h"
#include "adump_platform_manager.h"
#include "dump_tensor_plugin.h"
#include "adump_cc_mode.h"
#include "hccl_mc2_define.h"
#include "proto/dump_task.pb.h"

namespace Adx {
namespace {
constexpr char DUMP_FILE_VERSION[] = "2.0";
} // namespace

void DumpFile::SetHeader(const std::string& opName)
{
    header_.set_version(DUMP_FILE_VERSION);
    header_.set_dump_time(SysUtils::GetTimestamp());
    header_.set_op_name(opName);
}

void DumpFile::SetOpAttr(const std::string& name, const std::string& value)
{
    toolkit::dump::OpAttr attr;
    attr.set_name(name);
    attr.set_value(value);
    header_.mutable_attr()->Add(std::move(attr));
    IDE_LOGI("[Set][DumpData] Set op attr, name=%s.", name.c_str());
}

void DumpFile::SetInputTensors(const std::vector<DumpTensor>& inputTensors)
{
    for (size_t i = 0U; i < inputTensors.size(); ++i) {
        const DumpTensor& tensor = inputTensors[i];
        if (tensor.GetAddress() == nullptr) {
            continue;
        }
        toolkit::dump::OpInput input;
        auto ir_data_type = DumpDataType::GetIrDataType(static_cast<GeDataType>(tensor.GetDataType()));
        input.set_data_type(static_cast<toolkit::dump::OutputDataType>(ir_data_type));
        input.set_format(static_cast<toolkit::dump::OutputFormat>(tensor.GetFormat()));
        std::vector<int64_t> shape = tensor.GetShape();
        for (auto dim : shape) {
            input.mutable_shape()->add_dim(static_cast<uint64_t>(dim));
        }
        uint64_t size = static_cast<uint64_t>(tensor.GetSize());
        input.set_size(size);
        input.set_arg_index(tensor.GetArgsOffSet());
        input.set_input_type(static_cast<uint32_t>(DfxTensorType::INPUT_TENSOR));
        IDE_LOGI(
            "[Set][DumpData] The input tensor size is %llu bytes, shape=%s, index=%zu, argIndex=%u.", size,
            StrUtils::ToString(shape).c_str(), i, tensor.GetArgsOffSet());
        header_.mutable_input()->Add(std::move(input));

        inputs_.emplace_back(tensor.GetAddress(), size);
    }
}

void DumpFile::SetOutputTensors(const std::vector<DumpTensor>& outputTensors)
{
    for (size_t i = 0U; i < outputTensors.size(); ++i) {
        const DumpTensor& tensor = outputTensors[i];
        if (tensor.GetAddress() == nullptr) {
            continue;
        }
        toolkit::dump::OpOutput output;
        auto ir_data_type = DumpDataType::GetIrDataType(static_cast<GeDataType>(tensor.GetDataType()));
        output.set_data_type(static_cast<toolkit::dump::OutputDataType>(ir_data_type));
        output.set_format(static_cast<toolkit::dump::OutputFormat>(tensor.GetFormat()));
        std::vector<int64_t> shape = tensor.GetShape();
        for (auto dim : shape) {
            output.mutable_shape()->add_dim(static_cast<uint64_t>(dim));
        }
        uint64_t size = static_cast<uint64_t>(tensor.GetSize());
        output.set_size(size);
        output.set_arg_index(tensor.GetArgsOffSet());
        IDE_LOGI(
            "[Set][DumpData] The output tensor size is %llu bytes, shape=%s, index=%zu, argIndex=%u.", size,
            StrUtils::ToString(shape).c_str(), i, tensor.GetArgsOffSet());
        header_.mutable_output()->Add(std::move(output));

        outputs_.emplace_back(tensor.GetAddress(), size);
    }
}

void DumpFile::SetWorkspaces(const std::vector<DumpWorkspace>& workspaces)
{
    IDE_LOGI("[Set][DumpData] Workspace tensor count is %zu.", workspaces.size());
    for (size_t i = 0U; i < workspaces.size(); ++i) {
        const DumpWorkspace& workspace = workspaces[i];
        if (workspace.addr == nullptr) {
            continue;
        }
        toolkit::dump::Workspace ws;
        ws.set_size(workspace.bytes);
        ws.set_arg_index(workspace.argsOffset);
        IDE_LOGI(
            "[Set][DumpData] The workspace tensor size is %llu bytes, index=%zu, argIndex=%u.", workspace.bytes, i,
            workspace.argsOffset);
        ws.set_type(toolkit::dump::Workspace::LOG);
        header_.mutable_space()->Add(std::move(ws));

        workspaces_.emplace_back(workspace.addr, workspace.bytes);
    }
}

void DumpFile::SetTensors(const std::vector<TensorInfo>& tensors, std::vector<std::string>& record)
{
    std::vector<DumpTensor> inputTensors;
    std::vector<DumpTensor> outputTensors;
    std::vector<DumpWorkspace> workspaces;
    for (size_t index = 0U; index < tensors.size(); ++index) {
        const TensorInfo& tensor = tensors[index];
        // 仅过滤非法空地址，size=0 的占位条目保留
        if (tensor.tensorAddr == nullptr) {
            if (tensor.tensorSize != 0) {
                LogInvalidAddress(
                    index, tensor.argsOffSet, tensor.tensorAddr, static_cast<uint64_t>(tensor.tensorSize));
            }
            continue;
        }

        std::string info = StrUtils::Format(
            "[Dump][Exception] Exception info dump tensor data, type=%s; index=%zu; shape=%s; format=%s; "
            "dtype=%s; address=%p; size=%zu bytes",
            DumpDataType::TensorTypeToSerialString(tensor.type).c_str(), index,
            StrUtils::ToString(tensor.shape).c_str(), DumpDataType::FormatToSerialString(tensor.format).c_str(),
            DumpDataType::DataTypeToSerialString(tensor.dataType).c_str(), tensor.tensorAddr, tensor.tensorSize);
        IDE_LOGE("%s", info.c_str());
        record.emplace_back(info + "\n");

        if (tensor.type == TensorType::INPUT) {
            inputTensors.emplace_back(tensor);
        } else if (tensor.type == TensorType::OUTPUT) {
            outputTensors.emplace_back(tensor);
        } else if (tensor.type == TensorType::WORKSPACE) {
            workspaces.emplace_back(tensor.tensorAddr, static_cast<uint64_t>(tensor.tensorSize), tensor.argsOffSet);
        }
    }
    SetInputTensors(inputTensors);
    SetOutputTensors(outputTensors);
    SetWorkspaces(workspaces);
}

#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
void DumpFile::SetMc2spaces(const std::vector<DumpWorkspace>& mc2Spaces)
{
    IDE_CTRL_VALUE_WARN(SupportDumpMc2spaces(), return, "Dumping mc2 spaces data is not supported.");
    IDE_LOGI("[Set][DumpData] mc2 space count is %zu.", mc2Spaces.size());
    for (size_t i = 0U; i < mc2Spaces.size(); ++i) {
        const DumpWorkspace& mc2Space = mc2Spaces[i];
        if (mc2Space.addr == nullptr) {
            continue;
        }
        uint64_t opParamSize = 0;
        uint64_t newSize = GetMc2DataSize(mc2Space.addr, i, opParamSize);
        if (opParamSize == 0 || newSize == 0) {
            continue;
        }
        toolkit::dump::Workspace workspace;
        workspace.set_size(newSize);
        workspace.set_arg_index(mc2Space.argsOffset);
        workspace.set_type(toolkit::dump::Workspace::LOG);
        header_.mutable_space()->Add(std::move(workspace));
        IDE_LOGI(
            "[Set][DumpData] The mc2 space size is %llu bytes, index=%zu, argIndex=%u.", newSize, i,
            mc2Space.argsOffset);

        mc2Spaces_.emplace_back(mc2Space.addr, opParamSize);
    }
}
#endif

void DumpFile::SetInputBuffer(const std::vector<InputBuffer>& input)
{
    IDE_LOGI("[Set][DumpData] input buffer count is %zu.", input.size());
    for (size_t i = 0U; i < input.size(); ++i) {
        const InputBuffer& inputBuf = input[i];
        // 仅过滤非法空地址，size=0 的占位条目保留
        if (inputBuf.addr == nullptr) {
            if (inputBuf.length != 0) {
                LogInvalidAddress(i, inputBuf.argIndex, inputBuf.addr, inputBuf.length);
            }
            continue;
        }
        toolkit::dump::OpInput opInput;
        opInput.set_data_type(toolkit::dump::OutputDataType::DT_UNDEFINED);
        opInput.set_size(inputBuf.length);
        opInput.set_arg_index(inputBuf.argIndex);
        opInput.set_input_type(static_cast<uint32_t>(DfxTensorType::GENERAL_TENSOR));
        IDE_LOGI(
            "[Set][DumpData] The input buffer size is %llu bytes, index=%zu, argIndex=%u.", inputBuf.length, i,
            inputBuf.argIndex);
        header_.mutable_input()->Add(std::move(opInput));

        inputBuffer_.emplace_back(inputBuf.addr, inputBuf.length);
    }
}

void DumpFile::SetTensorBuffer(const std::vector<TensorBuffer>& tensorBuffer)
{
    IDE_LOGI("[Set][DumpData] tensor buffer count is %zu.", tensorBuffer.size());
    for (size_t i = 0U; i < tensorBuffer.size(); ++i) {
        const TensorBuffer& buf = tensorBuffer[i];
        // 仅过滤非法空地址，size=0 的占位条目保留
        if (buf.addr == nullptr) {
            if (buf.size != 0) {
                LogInvalidAddress(i, buf.argIndex, buf.addr, buf.size);
            }
            continue;
        }
        if (buf.tensorType <= DfxTensorType::INPUT_TENSOR) {
            toolkit::dump::OpInput input;
            input.set_data_type(toolkit::dump::OutputDataType::DT_UNDEFINED);
            for (uint64_t j = 0; j < buf.dimension; ++j) {
                input.mutable_shape()->add_dim(buf.shape[j]);
            }
            uint64_t size = buf.GetTotalByteSize();
            input.set_size(size);
            input.set_arg_index(buf.argIndex);
            input.set_input_type(static_cast<uint32_t>(buf.tensorType));
            IDE_LOGI(
                "[Set][DumpData] The input tensor size is %llu bytes, shape=%s, index=%zu, argIndex=%u.", size,
                StrUtils::ToString(buf.shape).c_str(), i, buf.argIndex);
            header_.mutable_input()->Add(std::move(input));

            inputs_.emplace_back(buf.addr, size);
        } else if (buf.tensorType == DfxTensorType::OUTPUT_TENSOR || buf.tensorType == DfxTensorType::SHAPE_TENSOR) {
            toolkit::dump::OpOutput output;
            output.set_data_type(toolkit::dump::OutputDataType::DT_UNDEFINED);
            for (uint64_t j = 0; j < buf.dimension; ++j) {
                output.mutable_shape()->add_dim(buf.shape[j]);
            }
            uint64_t size = buf.GetTotalByteSize();
            output.set_size(size);
            output.set_arg_index(buf.argIndex);
            IDE_LOGI(
                "[Set][DumpData] The output tensor size is %llu bytes, shape=%s, index=%zu, argIndex=%u.", size,
                StrUtils::ToString(buf.shape).c_str(), i, buf.argIndex);
            header_.mutable_output()->Add(std::move(output));

            outputs_.emplace_back(buf.addr, size);
        } else if (buf.tensorType == DfxTensorType::TILING_DATA) {
            toolkit::dump::OpInput input;
            input.set_data_type(toolkit::dump::OutputDataType::DT_UNDEFINED);
            uint64_t size = buf.GetTotalByteSize();
            input.set_size(size);
            input.set_arg_index(buf.argIndex);
            input.set_input_type(static_cast<uint32_t>(buf.tensorType));
            IDE_LOGI(
                "[Set][DumpData] The tiling data size is %llu bytes, index=%zu, argIndex=%u.", size, i, buf.argIndex);
            header_.mutable_input()->Add(std::move(input));

            inputs_.emplace_back(buf.addr, size);
        }
    }
}

bool DumpFile::HasDumpData() const
{
    if (!inputs_.empty() || !outputs_.empty() || !workspaces_.empty() || !inputBuffer_.empty()) {
        return true;
    }
#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
    if (!mc2Spaces_.empty()) {
        return true;
    }
#endif
    return false;
}

int32_t DumpFile::Dump(std::vector<std::string>& record)
{
    if (!HasDumpData()) {
        IDE_LOGI("No dump data, skip dump file.");
        return ADUMP_SUCCESS;
    }

    if (IsCcDumpRestricted(static_cast<int32_t>(deviceId_))) {
        return ADUMP_SUCCESS;
    }

    int32_t ret = file_.EnsureOpen();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    SetAicInfo(record);

    ret = WriteHeader();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    ret = WriteInputTensors();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    ret = WriteOutputTensors();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    ret = WriteWorkspace();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    ret = WriteMc2Space();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }

    ret = WriteInputBuffer();
    if (ret != ADUMP_SUCCESS) {
        return ret;
    }
    return ADUMP_SUCCESS;
}

void DumpFile::SetAicInfo(std::vector<std::string>& record)
{
    IDE_LOGI("[Set][DumpData] Start to set aic info.");
    std::ostringstream oss;
    for (const auto& str : record) {
        oss << str;
    }
    for (const auto& str : logRecord_) {
        oss << str;
    }
    header_.set_dfx_message(oss.str());
    record.clear();
    logRecord_.clear();
}

void DumpFile::LogInvalidAddress(uint32_t index, uint32_t argIndex, const void* addr, uint64_t size)
{
    std::string info = StrUtils::Format(
        "[Dump][Exception] The tensor address is null, skip dump, index=%u, argIndex=%u, addr=%p, size=%llu.", index,
        argIndex, addr, size);
    IDE_LOGE("%s", info.c_str());
    logRecord_.emplace_back(info + "\n");
}

int32_t DumpFile::WriteHeader() const
{
    std::string protoHeader;
    uint64_t protoHeaderSize = header_.ByteSizeLong();
    const bool pbRet = header_.SerializeToString(&protoHeader);
    if ((!pbRet) || (protoHeaderSize == 0U)) {
        IDE_LOGE("Serialize dump header proto msg failed, size=%llu.", protoHeaderSize);
        return ADUMP_FAILED;
    }

    int64_t ret = file_.Write(reinterpret_cast<char*>(&protoHeaderSize), sizeof(protoHeaderSize));
    if (ret == EN_ERROR || ret == EN_INVALID_PARAM) {
        IDE_LOGE(
            "Write header proto msg size to dump file failed, file=%s, ret=%ld.", file_.GetRealFilePath().c_str(), ret);
        return ADUMP_FAILED;
    }

    ret = file_.Write(protoHeader.c_str(), protoHeaderSize);
    if (ret == EN_ERROR || ret == EN_INVALID_PARAM) {
        IDE_LOGE("Write header proto msg to dump file failed, file=%s, ret=%ld.", file_.GetRealFilePath().c_str(), ret);
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}

int32_t DumpFile::WriteInputTensors()
{
    IDE_LOGI("[Dump][ExceptionInput] Start to dump exception input.");
    for (size_t i = 0U; i < inputs_.size(); ++i) {
        const auto ret = WriteDeviceDataToFile(inputs_[i]);
        IDE_CTRL_VALUE_FAILED(
            ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Dump][ExceptionInput] Dump %zu input data failed.", i);
    }
    return ADUMP_SUCCESS;
}

int32_t DumpFile::WriteOutputTensors()
{
    IDE_LOGI("[Dump][ExceptionOutput] Start to dump exception output.");
    for (size_t i = 0U; i < outputs_.size(); ++i) {
        const auto ret = WriteDeviceDataToFile(outputs_[i]);
        IDE_CTRL_VALUE_FAILED(
            ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Dump][ExceptionOutput] Dump %zu output data failed.", i);
    }
    return ADUMP_SUCCESS;
}

int32_t DumpFile::WriteWorkspace()
{
    IDE_LOGI("[Dump][ExceptionWorkspace] Start to dump exception workspace.");
    for (size_t i = 0U; i < workspaces_.size(); ++i) {
        const auto ret = WriteDeviceDataToFile(workspaces_[i]);
        IDE_CTRL_VALUE_FAILED(
            ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Dump][ExceptionWorkspace] Dump %zu workspace data failed.", i);
    }
    return ADUMP_SUCCESS;
}

int32_t DumpFile::WriteMc2Space() const
{
#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
    IDE_LOGI("[Dump][ExceptionMc2Space] Start to dump exception mc2 space on device %u.", deviceId_);
    for (size_t i = 0U; i < mc2Spaces_.size(); ++i) {
        const auto ret = WriteDeviceDataToFile(mc2Spaces_[i]);
        IDE_CTRL_VALUE_FAILED(
            ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Dump][ExceptionMc2Space] Dump %zu mc2 space failed.", i);

        auto it = mc2Ctx_.find(i);
        if (it != mc2Ctx_.end()) {
            size_t j = 0U;
            for (const DeviceData& devData : it->second) {
                const auto ctxRet = WriteDeviceDataToFile(devData);
                IDE_CTRL_VALUE_FAILED(
                    ctxRet == ADUMP_SUCCESS, return ADUMP_FAILED,
                    "[Dump][ExceptionMc2Space] Dump %zu mc2 space ctx data failed.", j);
                ++j;
            }
        }
    }
#endif
    return ADUMP_SUCCESS;
}

int32_t DumpFile::WriteInputBuffer()
{
    IDE_LOGI("[Dump][ExceptionInput] Start to dump exception input args.");
    for (size_t i = 0U; i < inputBuffer_.size(); ++i) {
        const auto ret = WriteDeviceDataToFile(inputBuffer_[i]);
        IDE_CTRL_VALUE_FAILED(
            ret == ADUMP_SUCCESS, return ADUMP_FAILED, "[Dump][ExceptionInput] Dump %zu input args failed.", i);
    }
    return ADUMP_SUCCESS;
}

#if !defined(ADUMP_SOC_HOST) || ADUMP_SOC_HOST == 1
bool DumpFile::SupportDumpMc2spaces() const
{
    auto* plat = ExceptionDumpManager::Get();
    IDE_CTRL_VALUE_WARN(
        plat != nullptr, return false, "[Dump][Exception] Platform unavailable, mc2 spaces dump disabled.");
    return plat->SupportMc2SpacesDump();
}

uint64_t DumpFile::ComputeStructSize() const
{
    auto* plat = ExceptionDumpManager::Get();
    IDE_CTRL_VALUE_FAILED(
        plat != nullptr, return 0, "[Dump][Exception] Platform unavailable, cannot determine mc2 struct size.");
    return plat->GetMc2StructSize();
}

void DumpFile::HandleMc2CtxV1(const void* hostData, uint64_t& totalSize, std::vector<DeviceData>& dataList) const
{
    const HcclCombinOpParam* param = static_cast<const HcclCombinOpParam*>(hostData);
    dataList.emplace_back(
        reinterpret_cast<const void*>(param->mc2WorkSpace.workSpace), param->mc2WorkSpace.workSpaceSize);
    IDE_LOGI(
        "[Dump][Exception] MC2 workspace addr 0x%llx and size %llu bytes, rankId %u.", param->mc2WorkSpace.workSpace,
        param->mc2WorkSpace.workSpaceSize, param->rankId);

    if (param->rankId < RANK_NUM) {
        dataList.emplace_back(reinterpret_cast<const void*>(param->windowsIn[param->rankId]), param->winSize);
        dataList.emplace_back(reinterpret_cast<const void*>(param->windowsOut[param->rankId]), param->winSize);
        IDE_LOGI(
            "[Dump][Exception] MC2 winSize %llu bytes, windowsIn addr 0x%llx, windowsOut addr 0x%llx.", param->winSize,
            param->windowsIn[param->rankId], param->windowsOut[param->rankId]);
    } else {
        dataList.emplace_back(nullptr, param->winSize); // windowsIn 占位
        dataList.emplace_back(nullptr, param->winSize); // windowsOut 占位
        IDE_LOGW(
            "[Dump][Exception] MC2 winSize %llu bytes, rankId %u is invalid, valid range [0, %u).", param->winSize,
            param->rankId, RANK_NUM);
    }
    const void* deviceDataPtr = reinterpret_cast<const void*>(param->ibverbsData);
    dataList.emplace_back(deviceDataPtr, param->ibverbsDataSize);
    totalSize += param->mc2WorkSpace.workSpaceSize + param->winSize + param->winSize + param->ibverbsDataSize;

    IDE_CTRL_VALUE_WARN(
        param->rankId < param->ibverbsDataSize / sizeof(IbVerbsData), return,
        "[Dump][Exception] MC2 ibverbsData size %llu bytes, rankId %u is out of range, valid range [0, %llu).",
        param->ibverbsDataSize, param->rankId,
        static_cast<unsigned long long>(param->ibverbsDataSize / sizeof(IbVerbsData)));

    IDE_CTRL_VALUE_WARN(
        DumpMemory::CheckDeviceMemory(deviceId_, deviceDataPtr) == ADUMP_SUCCESS, return,
        "[Dump][Exception] MC2 ibverbsData addr is not valid device memory, addr=0x%llx, size=%llu.",
        param->ibverbsData, param->ibverbsDataSize);

    void* hostDataPtr = DumpMemory::CopyDeviceToHostDirect(deviceDataPtr, param->ibverbsDataSize);
    IDE_CTRL_VALUE_WARN(
        hostDataPtr != nullptr, return, "[Dump][Exception] MC2 ibverbsData D2H failed, addr=0x%llx, size=%llu.",
        param->ibverbsData, param->ibverbsDataSize);

    IbVerbsData* ibverbsData = static_cast<IbVerbsData*>(hostDataPtr);
    dataList.emplace_back(
        reinterpret_cast<const void*>(ibverbsData[param->rankId].localInput.addr),
        ibverbsData[param->rankId].localInput.size);
    dataList.emplace_back(
        reinterpret_cast<const void*>(ibverbsData[param->rankId].localOutput.addr),
        ibverbsData[param->rankId].localOutput.size);
    totalSize += ibverbsData[param->rankId].localInput.size + ibverbsData[param->rankId].localOutput.size;
    IDE_LOGI(
        "[Dump][Exception] MC2 ibverbsData localInput addr 0x%llx and size %llu bytes, "
        "localOutput addr 0x%llx and size %llu bytes.",
        ibverbsData[param->rankId].localInput.addr, ibverbsData[param->rankId].localInput.size,
        ibverbsData[param->rankId].localOutput.addr, ibverbsData[param->rankId].localOutput.size);
    DumpMemory::FreeHost(hostDataPtr);
}

uint64_t DumpFile::HandleMc2Ctx(const void* hostData, uint64_t opParamSize, size_t index)
{
    std::vector<DeviceData> dataList;
    uint64_t totalSize = opParamSize;
    if (opParamSize == sizeof(HcclOpResParam)) {
        const HcclOpResParam* param = static_cast<const HcclOpResParam*>(hostData);
        dataList.emplace_back(
            reinterpret_cast<const void*>(param->mc2WorkSpace.workSpace), param->mc2WorkSpace.workSpaceSize);
        dataList.emplace_back(reinterpret_cast<const void*>(param->localWindowsExp), param->winExpSize);
        totalSize += param->mc2WorkSpace.workSpaceSize + param->winExpSize;
        IDE_LOGI(
            "[Dump][Exception] MC2 workspace addr 0x%llx and size %llu bytes, windowsExp addr 0x%llx and "
            "size %llu bytes.",
            param->mc2WorkSpace.workSpace, param->mc2WorkSpace.workSpaceSize, param->localWindowsExp,
            param->winExpSize);
    } else {
        HandleMc2CtxV1(hostData, totalSize, dataList);
    }
    mc2Ctx_.emplace(index, dataList);
    return totalSize;
}

uint64_t DumpFile::GetMc2DataSize(const void* addr, size_t index, uint64_t& opParamSize)
{
    IDE_CTRL_VALUE_WARN(addr != nullptr, return 0, "The mc2 space address from index %zu is null, skip it.", index);
    void* hostData = nullptr;
    opParamSize = ComputeStructSize();
    IDE_CTRL_VALUE_FAILED(opParamSize != 0, return 0, "Get mc2 struct size failed, size is 0.");

    IDE_CTRL_VALUE_FAILED(
        DumpMemory::CheckDeviceMemory(deviceId_, addr) == ADUMP_SUCCESS, return 0,
        "The mc2 space address from index %zu is not valid device memory, addr info=%p;%llu.", index, addr,
        opParamSize);

    hostData = DumpMemory::CopyDeviceToHostDirect(addr, opParamSize);
    // 同款定界措辞：本处预检已过，拷贝失败同为"驱动拷贝路径拒绝"（507899 同源）。
    IDE_CTRL_VALUE_FAILED(
        hostData != nullptr, return 0,
        "D2H failed after precheck passed (driver rejected on copy path, typical 507899), addr info=%p;%llu.", addr,
        opParamSize);
    HOST_RT_MEMORY_GUARD(hostData);

    uint64_t totalSize = HandleMc2Ctx(hostData, opParamSize, index);

    return totalSize;
}
#endif

void DumpFile::LogIsOtherDeviceAddress(const DeviceData& devData, rtMemInfo_t& memInfo) const
{
    const uint32_t devNum = AdumpDsmi::DrvGetDevNum();
    IDE_CTRL_VALUE_FAILED(devNum != 0, return, "[Dump][Exception] DrvGetDevNum failed.");

    std::vector<uint32_t> deviceIds;
    IDE_CTRL_VALUE_FAILED(AdumpDsmi::DrvGetDevIds(devNum, deviceIds), return, "[Dump][Exception] DrvGetDevIds failed.");

    for (const uint32_t devId : deviceIds) {
        if (devId == deviceId_) {
            continue;
        }
        rtError_t ret = rtMemGetInfoByType(devId, RT_MEM_INFO_TYPE_ADDR_CHECK, &memInfo);
        if ((ret == RT_ERROR_NONE) && (memInfo.addrInfo.flag == true)) {
            IDE_LOGE(
                "[Dump][Exception] The address[%p] is the valid address of device[%u], not current device[%u].",
                devData.addr, devId, deviceId_);
            return;
        }
    }
}

int32_t DumpFile::AllocDefaultMemory(void** hostPtr, uint64_t size) const
{
    const rtError_t rtRet = rtMallocHost(hostPtr, size, static_cast<uint16_t>(IDEDD));
    IDE_CTRL_VALUE_FAILED(
        rtRet == RT_ERROR_NONE, return ADUMP_FAILED, "Call rtMallocHost failed, size=%llu, ret=0x%X.", size, rtRet);

    errno_t ret = memset_s(*hostPtr, size, 0, size);
    IDE_CTRL_VALUE_FAILED(ret == EOK, DumpMemory::FreeHost(*hostPtr);
                          return ADUMP_FAILED, "Call memset_s failed, ret=%d.", ret);

    return ADUMP_SUCCESS;
}

// precheckPassed/precheckErr 透出预检结论供拷贝失败侧的 507899 定界日志使用
bool DumpFile::CheckDeviceDataAddr(
    const DeviceData& devData, bool& isPcieThrough, bool& precheckPassed, int32_t& precheckErr) const
{
    // pcie-through 地址不校验（属于Host地址范畴，校验体系不认它）
    isPcieThrough = DumpMemory::IsPcieThroughAddr(devData.addr, devData.bytes, deviceId_);
    if (isPcieThrough) {
        return true;
    }

    rtMemInfo_t memInfo{};
    uint64_t* deviceAddr[1] = {static_cast<uint64_t*>(const_cast<void*>(devData.addr))};
    memInfo.addrInfo.addr = static_cast<uint64_t**>(deviceAddr);
    memInfo.addrInfo.cnt = 1;
    memInfo.addrInfo.memType = RT_MEM_MASK_DEV_TYPE | RT_MEM_MASK_RSVD_TYPE;
    memInfo.addrInfo.flag = true;
    const rtError_t err = rtMemGetInfoByType(deviceId_, RT_MEM_INFO_TYPE_ADDR_CHECK, &memInfo);
    precheckErr = static_cast<int32_t>(err);
    precheckPassed = (err == RT_ERROR_NONE) && (memInfo.addrInfo.flag == true);
    if ((err != RT_ERROR_NONE) || (memInfo.addrInfo.flag == false)) {
        IDE_LOGE(
            "[Dump][Exception] The address may be invalid, check addr failed, ret=%d, addr info=%p;%llu.",
            static_cast<int32_t>(err), devData.addr, devData.bytes);
        LogIsOtherDeviceAddress(devData, memInfo);
        return false;
    }
    return true;
}

int32_t DumpFile::WriteDeviceDataToFile(const DeviceData& devData) const
{
    if (devData.bytes == 0) {
        IDE_LOGW("Skip dump addr %p because size is 0.", devData.addr);
        return ADUMP_SUCCESS;
    }

    void* hostData = nullptr;
    bool isPcieThrough = false;
    bool precheckPassed = false;
    int32_t precheckErr = 0;
    if (CheckDeviceDataAddr(devData, isPcieThrough, precheckPassed, precheckErr)) {
        hostData = isPcieThrough ? DumpMemory::CopyPcieThroughToHost(devData.addr, devData.bytes) :
                                   DumpMemory::CopyDeviceToHostDirect(devData.addr, devData.bytes);
        if (hostData == nullptr) {
            // 预检已过而拷贝失败 = 驱动拷贝路径拒绝（典型 507899）；真非法走
            // CheckDeviceDataAddr 失败分支已有日志。
            IDE_LOGE(
                "[Dump][Exception] D2H failed after precheck passed (driver rejected on copy path, "
                "typical 507899), addr info=%p;%llu; precheck: passed=%d, err=%d.",
                devData.addr, devData.bytes, static_cast<int32_t>(precheckPassed), precheckErr);
        }
    }
    // 头部 proto 已按原 size 声明，少写一段后面全错位，所以拷贝/校验失败也要写等长 0 占位。
    if (hostData == nullptr) {
        if (AllocDefaultMemory(&hostData, devData.bytes) != ADUMP_SUCCESS) {
            return ADUMP_FAILED;
        }
    }

    HOST_RT_MEMORY_GUARD(hostData);

    const int64_t ret = file_.Write(reinterpret_cast<char*>(hostData), devData.bytes);
    if (ret == EN_ERROR || ret == EN_INVALID_PARAM) {
        IDE_LOGE("Write data to dump file failed, file=%s, ret=%ld.", file_.GetRealFilePath().c_str(), ret);
        return ADUMP_FAILED;
    }
    return ADUMP_SUCCESS;
}
} // namespace Adx
