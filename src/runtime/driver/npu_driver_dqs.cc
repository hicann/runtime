/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "npu_driver.hpp"
#include "error_message_manage.hpp"

namespace cce {
namespace runtime {
rtError_t NpuDriver::GetDqsQueInfo(const uint32_t devId, const uint32_t qid, DqsQueueInfo* queInfo)
{
    COND_RETURN_WARN(
        &halQueueGetDqsQueInfo == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halQueueGetDqsQueInfo does not exist");

    const drvError_t drvRet = halQueueGetDqsQueInfo(devId, qid, queInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halQueueGetDqsQueInfo failed, drvRetCode=%d, qid=%u.",
            static_cast<int32_t>(drvRet), qid);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_INFO,
        "halQueueGetDqsQueInfo: qid=%u, type=%d, enqueOpAddr=%#llx, dequeOpAddr=%#llx, "
        "prodqOwAddr=%#llx, prodqStatAddr=%#llx",
        qid, queInfo->queType, queInfo->enqueOpAddr, queInfo->dequeOpAddr, queInfo->prodqOwAddr,
        queInfo->prodqStatAddr);

    return RT_ERROR_NONE;
}

rtError_t NpuDriver::GetDqsMbufPoolInfo(const uint32_t poolId, DqsPoolInfo* dqsPoolInfo)
{
    COND_RETURN_WARN(
        &halBuffGetDQSPoolInfoById == nullptr, RT_ERROR_DRV_NOT_SUPPORT,
        "[drv api] halBuffGetDQSPoolInfoById does not exist");

    const drvError_t drvRet = halBuffGetDQSPoolInfoById(poolId, dqsPoolInfo);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "halBuffGetDQSPoolInfoById call failed, drvRetCode=%d, poolId=%u.", static_cast<int32_t>(drvRet),
            poolId);
        return RT_GET_DRV_ERRCODE(drvRet);
    }

    RT_LOG(
        RT_LOG_INFO,
        "dqs mbuf pool info, pool_id=%u, dataPoolBaseAddr=%#llx, dataPoolBlkSize=%#x, "
        "dataPoolBlkOffset=%#x, headPoolBaseAddr=%#llx, headPoolBlkSize=%#x, headPoolBlkOffset=%#x, allocOpAddr=%#llx, "
        "freeOpAddr=%#llx",
        poolId, dqsPoolInfo->dataPoolBaseAddr, dqsPoolInfo->dataPoolBlkSize, dqsPoolInfo->dataPoolBlkOffset,
        dqsPoolInfo->headPoolBaseAddr, dqsPoolInfo->headPoolBlkSize, dqsPoolInfo->headPoolBlkOffset,
        dqsPoolInfo->allocOpAddr, dqsPoolInfo->freeOpAddr);

    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
