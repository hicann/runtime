/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef OPERATOR_DUMPER_H
#define OPERATOR_DUMPER_H
#include <string>
#include <vector>
#include "proto/op_mapping_v2.pb.h"
#include "adump_pub.h"
#include "dump_setting.h"
#include "dump_tensor.h"

namespace Adx {
class OperatorDumper {
public:
    OperatorDumper(const std::string& opType, const std::string& opName);
    OperatorDumper(const DumpSetting& setting);
    OperatorDumper& SetDumpSetting(const DumpSetting& setting);
    OperatorDumper& InputDumpTensor(const std::vector<DumpTensor>& inputTensors);
    OperatorDumper& OutputDumpTensor(const std::vector<DumpTensor>& outputTensors);
    OperatorDumper& RuntimeStream(aclrtStream stream);
    int32_t Launch();
    int32_t LaunchWithCfg(const DumpCfg& dumpCfg);
    int32_t UpdateDevMemCache();
    static void FreeDevMemCache();
    // 配置已变更（含同一 aclmdlInitDump 生命周期内重复 aclmdlSetDump）：置脏并递增配置版本，由持有
    // context 的下发路径在下次下发前刷新设备开关。本函数不访问设备，任意线程可调。
    static void MarkDevMemSwitchDirty();

private:
    int32_t FillOpMappingInfo();
    int32_t FillDumpPath(int32_t deviceId);
    int32_t FillDumpTask(int32_t deviceId);
    void DumpInput(toolkitV2::aicpu::dump::Task& task);
    void DumpOutput(toolkitV2::aicpu::dump::Task& task);
    void FillOpMappingInfoWithCfg(const DumpCfg& dumpCfg, bool& synchronize);
    toolkitV2::aicpu::dump::AddressType ConvertAddressType(const DumpTensor& dumpTensor);
    // const 化说明：GetDevMemDumpSwitch 只读成员 setting_，三个函数均可经 const 调用链（下发 新路径）复用
    int32_t InitDevMemDumpSwitch() const;
    int32_t SetDevMemDumpSwitch() const;
    uint64_t GetDevMemDumpSwitch() const;
    // 下发：任务键采集（老路 FillDumpTask 与新路径共用同一口径——last task id + 16 位平台掩码）
    int32_t CollectDumpTaskKeys(int32_t deviceId, uint32_t& taskId, uint32_t& streamId) const;
    // 下发 新路径四步。
    // true=新路径已接管（ret 为最终结果；launch 进流后不再降级，防同流双下发）；
    // false=未接管（前置步骤失败已回滚自身资源，调用方走老路原样）。
    bool TryLaunchDumpKernelWithId(bool synchronize, int32_t& ret) const;
    static void FreeDevMemProtoCache();
    // 判断流上的dump任务是否在host侧返回后才在设备上执行（延迟执行）
    bool IsDeferredExecutionStream() const;
    int32_t LaunchDumpKernel(bool synchronize = true) const;
    int32_t LaunchDumpKernel(
        const void* const protoMsgDevMem, const void* const protoMsgSizeDevMem, bool synchronize) const;

    std::string opType_;
    std::string opName_;
    DumpSetting setting_;
    std::vector<DumpTensor> inputTensors_;
    std::vector<DumpTensor> outputTensors_;
    aclrtStream stream_{nullptr};
    toolkitV2::aicpu::dump::OpMappingInfo opMappingInfo_;
};
} // namespace Adx
#endif // OPERATOR_DUMPER_H
