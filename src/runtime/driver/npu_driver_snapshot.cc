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
rtError_t NpuDriver::ProcessResBackup(const uint32_t backupFlags)
{
    COND_RETURN_WARN(
        &halProcessResBackup == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halProcessResBackup does not exist.");

    halProcResBackupInfo info = {0};
    if (backupFlags == 1U) {
        info.reserve[0] = HAL_PROC_RES_BACKUP_INCLUDE_OPTIONAL;
    }
    const drvError_t drvRet = halProcessResBackup(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halProcessResBackup failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Process res backup success.");
    return RT_ERROR_NONE;
}

rtError_t NpuDriver::ProcessResRestore(const uint32_t restoreFlags)
{
    COND_RETURN_WARN(
        &halProcessResRestore == nullptr, RT_ERROR_DRV_NOT_SUPPORT, "[drv api] halProcessResRestore does not exist.");

    halProcResRestoreInfo info = {0};
    if (restoreFlags == 1U) {
        info.reserve[0] = HAL_PROC_RES_RESTORE_INCLUDE_OPTIONAL;
    }
    const drvError_t drvRet = halProcessResRestore(&info);
    if (drvRet != DRV_ERROR_NONE) {
        DRV_ERROR_PROCESS(
            drvRet, "Call driver api halProcessResRestore failed, drvRetCode=%d.", static_cast<int32_t>(drvRet));
        return RT_GET_DRV_ERRCODE(drvRet);
    }
    RT_LOG(RT_LOG_INFO, "Process res restore success.");
    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
