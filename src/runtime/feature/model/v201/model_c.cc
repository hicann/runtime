/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "model_c.hpp"
#include "model_serial_sched_task.hpp"
#include "model.hpp"

namespace cce {
namespace runtime {

void ModelExecuteGroupLock(Stream* const stm)
{
    stm->ModelExecuteGroupLock();
    stm->StreamLock();
}

void ModelExecuteGroupUnLock(Stream* const stm)
{
    stm->StreamUnLock();
    stm->ModelExecuteGroupUnLock();
}

rtError_t ModelSerialSchedPreProc(Stream* const stm, Notify* const notify, Model* const model)
{
    NULL_PTR_RETURN(notify, RT_ERROR_INVALID_VALUE);
    if (!stm->Device_()->GetDevProperties().modelScheduleSoftware) {
        return RT_ERROR_NONE;
    }

    ModelSerialSchedTaskParam param = {stm, notify, model};

    rtError_t error = LaunchModelSerialSchedTaskByType(stm, TS_TASK_TYPE_MODEL_SERIAL_SCHED_PREPROC, &param);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Launch model serial sched preproc task failed, retCode=%#x",
        static_cast<uint32_t>(error));

    error = LaunchModelSerialSchedTaskByType(stm, TS_TASK_TYPE_MODEL_SERIAL_SCHED_NOTIFY_WAIT, &param);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Launch model serial sched notify wait task failed, retCode=%#x",
        static_cast<uint32_t>(error));

    return error;
}

rtError_t ModelSerialSchedPostProc(Stream* const stm, Notify* const notify, Model* const model)
{
    NULL_PTR_RETURN(notify, RT_ERROR_INVALID_VALUE);
    if (!stm->Device_()->GetDevProperties().modelScheduleSoftware) {
        return RT_ERROR_NONE;
    }

    ModelSerialSchedTaskParam param = {stm, notify, model};

    rtError_t error = LaunchModelSerialSchedTaskByType(stm, TS_TASK_TYPE_MODEL_SERIAL_SCHED_POSTPROC, &param);
    COND_RETURN_ERROR(
        (error != RT_ERROR_NONE), error, "Launch model serial sched postproc task failed, retCode=%#x",
        static_cast<uint32_t>(error));
    return error;
}

rtError_t ModelExecStreamAddEventRecord(Stream* const stm, int32_t timeout, SyncRecordInfo& recordId)
{
    return stm->SubmitSyncRecordTask(timeout, recordId);
}

rtError_t ModelExecStreamSync(Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, uint32_t mode)
{
    UNUSED(mode);
    return stm->WaitTaskFinished(recordId, timeout);
}

} // namespace runtime
} // namespace cce
