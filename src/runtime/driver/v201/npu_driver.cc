/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "driver.hpp"
#include "npu_driver_base.hpp"
#include "errcode_manage.hpp"
#include "error_message_manage.hpp"
#include "runtime.hpp"
#include "context.hpp"
#include "raw_device.hpp"
#include "model.hpp"

namespace cce {
namespace runtime {

constexpr uint32_t TS_STATUS_ENABLE = 1U;
constexpr uint32_t TS_STATUS_DISABLE = 0U;

rtError_t GetIpcNotifyVa(
    const uint32_t notifyId, Driver* const curDrv, const uint32_t deviceId, const uint32_t phyId, uint64_t& Va)
{
    UNUSED(curDrv);
    UNUSED(phyId);
    UNUSED(Va);
    UNUSED(notifyId);
    UNUSED(deviceId);
    return RT_ERROR_NONE;
}

rtError_t GetCrossEventVa(uint32_t notifyId, uint32_t deviceId, uint32_t phyId, bool isCountNotify, uint64_t& addr)
{
    UNUSED(notifyId);
    UNUSED(deviceId);
    UNUSED(phyId);
    UNUSED(isCountNotify);
    UNUSED(addr);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t ReleaseCrossEventVa(uint32_t notifyId, uint32_t deviceId, uint32_t phyId, bool isCountNotify)
{
    UNUSED(notifyId);
    UNUSED(deviceId);
    UNUSED(phyId);
    UNUSED(isCountNotify);
    return RT_ERROR_FEATURE_NOT_SUPPORT;
}

rtError_t GetConnectUbFlagFromDrv(const uint32_t deviceId, bool& connectUbFlag)
{
    UNUSED(deviceId);
    connectUbFlag = false;
    return RT_ERROR_NONE;
}

rtError_t InitDrvEventThread(const uint32_t deviceId)
{
    COND_RETURN_AND_MSG_OUTER(
        &halDrvEventThreadInit == nullptr, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1015,
        "Initializing the driver event thread", "The driver interface halDrvEventThreadInit does not exist.");

    const drvError_t err = halDrvEventThreadInit(deviceId);
    COND_RETURN_WARN(
        err == DRV_ERROR_NOT_SUPPORT, RT_GET_DRV_ERRCODE(err), "[drv api] halDrvEventThreadInit does not support");
    DRV_PROCESS_ERROR_RETURN(
        err, "Failed to init drv event thread, error=%#x, devId=%u", RT_GET_DRV_ERRCODE(err), deviceId);
    return RT_GET_DRV_ERRCODE(err);
}

static rtError_t GetTsStatus(const uint32_t deviceId, const uint32_t tsId, uint32_t& tsStatus)
{
    ts_ctrl_msg_body_t statusIn = {};
    ts_ctrl_msg_body_t statusAck = {};
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);
    statusIn.type = OP_QUERY_TS_STATUS;
    statusIn.u.query_ts_status_info.ts_id = tsId;

    struct tsdrv_ctrl_msg para = {};
    para.tsid = tsId;
    para.msg_len = sizeof(ts_ctrl_msg_body_t);
    para.msg = static_cast<void*>(&statusIn);

    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&statusAck), &ackCount);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "Call driver api halTsdrvCtl failed, device_id=%u, ts_id=%u, drvRetCode=%d.", deviceId, tsId,
        static_cast<int32_t>(drvRet));
    tsStatus = statusAck.u.query_ts_status_info.status;

    return RT_ERROR_NONE;
}

rtError_t GetDrvSentinelMode(void)
{
    uint32_t tsStatus = TS_STATUS_DISABLE;
    const rtError_t err = GetTsStatus(0U, static_cast<uint32_t>(RT_TSC_ID), tsStatus);
    COND_RETURN_ERROR_MSG_INNER(err != RT_ERROR_NONE, err, "Failed to get TS status, error=%#x.", err);
    const bool sentinelMode = tsStatus != TS_STATUS_ENABLE;
    Runtime::Instance()->SetSentinelMode(sentinelMode);
    RT_LOG(
        RT_LOG_INFO, "Get sentinel mode info success, tsId=%u, tsStatus=%u.", static_cast<uint32_t>(RT_TSC_ID),
        tsStatus);

    return RT_ERROR_NONE;
}

bool IsOfflineNotSupportMemType(const rtMemType_t& type)
{
    UNUSED(type);
    return false;
}

bool isNeedOpenDevice(const bool isTscOpen, const bool isTsvOpen, const uint32_t tsId)
{
    UNUSED(tsId);
    return !(isTscOpen || isTsvOpen);
}

bool isNeedCloseDevice(const bool isTscOpen, const bool isTsvOpen) { return !(isTscOpen && isTsvOpen); }

rtError_t SetModelNameWithCtrlMsg(Model* const mdl)
{
    ts_ctrl_msg_body_t modelNameIn = {};
    ts_ctrl_msg_body_t modelNameAck = {};
    size_t ackCount = sizeof(ts_ctrl_msg_body_t);

    modelNameIn.type = OP_SET_MODEL_NAME;
    uint32_t tsId = mdl->Context_()->Device_()->DevGetTsId();
    modelNameIn.u.set_model_name_info.ts_id = tsId;
    modelNameIn.u.set_model_name_info.model_id = mdl->Id_();
    const std::string& modelName = mdl->GetName();
    constexpr size_t modelNameMaxLen = sizeof(modelNameIn.u.set_model_name_info.model_name);
    const size_t copyLen = std::min(modelName.length(), modelNameMaxLen - 1);
    const errno_t ret = memcpy_s(
        RtPtrToUnConstPtr<char*>(modelNameIn.u.set_model_name_info.model_name), modelNameMaxLen, modelName.c_str(),
        copyLen);
    if (ret != EOK) {
        RT_LOG(RT_LOG_ERROR, "memcpy_s model name failed, retCode=%d, srcLen=%zu", ret, copyLen);
        return RT_ERROR_SEC_HANDLE;
    }
    uint32_t deviceId = mdl->Context_()->Device_()->Id_();
    struct tsdrv_ctrl_msg para;
    para.tsid = tsId;
    para.msg_len = sizeof(ts_ctrl_msg_body_t);
    para.msg = static_cast<void*>(&modelNameIn);

    COND_RETURN_WARN(&halTsdrvCtl == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halTsdrvCtl does not exist.");
    RT_LOG(RT_LOG_INFO, "device_id=%u, ts_id=%u.", deviceId, tsId);
    const drvError_t drvRet = halTsdrvCtl(
        deviceId, TSDRV_CTL_CMD_CTRL_MSG, static_cast<void*>(&para), sizeof(tsdrv_ctrl_msg),
        static_cast<void*>(&modelNameAck), &ackCount);
    COND_RETURN_ERROR_MSG_CALL(
        ERR_MODULE_DRV, drvRet != DRV_ERROR_NONE, RT_GET_DRV_ERRCODE(drvRet),
        "Call driver api halTsdrvCtl failed, device_id=%u, ts_id=%u, drvRetCode=%d.", deviceId, tsId,
        static_cast<int32_t>(drvRet));

    return RT_ERROR_NONE;
}
} // namespace runtime
} // namespace cce
