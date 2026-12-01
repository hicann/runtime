/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cinttypes>
#include "stream.hpp"
#include "runtime_dump_task.h"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {

#if F_DESC("FusionDumpAddrSetTask")
rtError_t FusionDumpAddrSetTaskInit(
    TaskInfo* taskInfo, const uint16_t modelIndex, const void* const address, const uint32_t dumpDataSize,
    const uint32_t fusionFlag)
{
    COND_RETURN_ERROR_MSG_INNER(
        (dumpDataSize == 0U), RT_ERROR_DUMP_ADDR_SET_FAILED, "FusionDumpAddrSetTaskInit failed, dumpDataSize is 0.");

    FusionDumpAddrSetTaskInfo* fusionDumpAddrSet = &(taskInfo->u.fusionDumpAddrSetTask);
    TaskCommonInfoInit(taskInfo);
    taskInfo->type = TS_TASK_TYPE_FUSIONDUMP_ADDR_SET;
    taskInfo->typeName = "FUSIONDUMP_ADDR_SET";
    fusionDumpAddrSet->dumpSize = dumpDataSize;
    fusionDumpAddrSet->modelId = modelIndex;
    fusionDumpAddrSet->addr = RtPtrToValue(address);
    fusionDumpAddrSet->flag = static_cast<uint8_t>(fusionFlag);
    fusionDumpAddrSet->combAddr = 0U;
    return RT_ERROR_NONE;
}

void ToCommandBodyForFusionDumpAddrSetTask(TaskInfo* taskInfo, rtCommand_t* const command)
{
    FusionDumpAddrSetTaskInfo* fusionDumpAddrSet = &(taskInfo->u.fusionDumpAddrSetTask);
    const uint64_t addr = fusionDumpAddrSet->addr;
    const rtError_t error = taskInfo->stream->Device_()->Driver_()->MemAddressTranslate(
        static_cast<int32_t>(taskInfo->stream->Device_()->Id_()), addr, &(fusionDumpAddrSet->combAddr));
    COND_RETURN_VOID(error != RT_ERROR_NONE, "translate failed, retCode=%#x, address=%#" PRIx64 ".", error, addr);
    RT_LOG(
        RT_LOG_INFO, "vir_addr=%#" PRIx64 ", comb_addr=%#" PRIx64 ", dumpSize=%u bytes, modelID=%u.", addr,
        fusionDumpAddrSet->combAddr, fusionDumpAddrSet->dumpSize, fusionDumpAddrSet->modelId);

    command->u.fusionDumpAddrSetTask.dumpAddrPtr = fusionDumpAddrSet->combAddr;
    command->u.fusionDumpAddrSetTask.dumpSize = fusionDumpAddrSet->dumpSize;
    command->u.fusionDumpAddrSetTask.model_id = static_cast<uint16_t>(fusionDumpAddrSet->modelId);
    command->u.fusionDumpAddrSetTask.flag = fusionDumpAddrSet->flag;
}

#endif

} // namespace runtime
} // namespace cce
