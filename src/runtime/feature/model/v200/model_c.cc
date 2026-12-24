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
#include "stream.hpp"

namespace cce {
namespace runtime {

void ModelExecuteGroupLock(Stream* const stm) { UNUSED(stm); }

void ModelExecuteGroupUnLock(Stream* const stm) { UNUSED(stm); }

rtError_t ModelSerialSchedPreProc(Stream* const stm, Notify* const notify, Model* const model)
{
    UNUSED(stm);
    UNUSED(notify);
    UNUSED(model);
    return RT_ERROR_NONE;
}

rtError_t ModelSerialSchedPostProc(Stream* const stm, Notify* const notify, Model* const model)
{
    UNUSED(stm);
    UNUSED(notify);
    UNUSED(model);
    return RT_ERROR_NONE;
}

rtError_t ModelExecStreamAddEventRecord(Stream* const stm, int32_t timeout, SyncRecordInfo& recordId)
{
    UNUSED(stm);
    UNUSED(timeout);
    UNUSED(recordId);
    return RT_ERROR_NONE;
}

rtError_t ModelExecStreamSync(Stream* const stm, const SyncRecordInfo& recordId, int32_t timeout, uint32_t mode)
{
    UNUSED(recordId);
    return stm->Synchronize(false, timeout, mode);
}

} // namespace runtime
} // namespace cce
