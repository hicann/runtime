/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "api_error.hpp"
#include "capture_model_enum_desc.hpp"
#include "cond_enum_desc.hpp"
#include "stream.hpp"
#include "capture_adapt.hpp"

namespace cce {
namespace runtime {

static rtError_t StreamBeginCaptureMdlCheck(Model* const mdl)
{
    COND_RETURN_WITH_NOLOG((mdl == nullptr), RT_ERROR_NONE);

    COND_RETURN_AND_MSG_OUTER(
        mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
        "Stream begin capture", "Non ACL Graph mode is not supported");

    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_RETURN_ERROR(captureModel == nullptr, RT_ERROR_MODEL_NULL, "the ACL Graph is null.");
    COND_RETURN_AND_MSG_OUTER(
        !captureModel->IsSubCaptureModel(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1017, "Stream begin capture",
        "modelRI", RtFmtMsg("The modelRI (model_id=%u) is not a sub ACL Graph", mdl->Id_()));

    return RT_ERROR_NONE;
}

rtError_t ApiErrorDecorator::StreamBeginCapture(Stream* const stm, const rtStreamCaptureMode mode, Model* const mdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_INVALID_VALUE, "Starting capturing tasks delivered to a stream");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        ((mode >= RT_STREAM_CAPTURE_MODE_MAX) || (mode < RT_STREAM_CAPTURE_MODE_GLOBAL)), RT_ERROR_INVALID_VALUE,
        "Starting capturing tasks delivered to a stream", StreamCaptureModeToString(mode), "mode",
        "[" + std::to_string(RT_STREAM_CAPTURE_MODE_GLOBAL) + ", " + std::to_string(RT_STREAM_CAPTURE_MODE_MAX) + ")");

    const char_t* const unsupportedFlag = GetUnsupportedCaptureStreamFlag(stm->Flags());
    COND_RETURN_AND_MSG_OUTER(
        unsupportedFlag != nullptr, RT_ERROR_STREAM_INVALID, ErrorCode::EE1006, "Stream begin capture",
        RtFmtMsg("Stream flag value %#x", stm->Flags()),
        RtFmtMsg("Stream (stream_id=%d) with the flag %s cannot be used for ACL Graph", stm->Id_(), unsupportedFlag));
    COND_RETURN_ERROR(
        StreamBeginCaptureMdlCheck(mdl) != RT_ERROR_NONE, RT_ERROR_INVALID_VALUE,
        "Stream begin capture failed, the modelRI is invalid.");

    return impl_->StreamBeginCapture(stm, mode, mdl);
}

rtError_t ApiErrorDecorator::StreamEndCapture(Stream* const stm, Model** const captureMdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Ending the capture of a stream");
    const char_t* const unsupportedFlag = GetUnsupportedCaptureStreamFlag(stm->Flags());
    COND_RETURN_AND_MSG_OUTER(
        unsupportedFlag != nullptr, RT_ERROR_STREAM_INVALID, ErrorCode::EE1006, "Stream end capture",
        RtFmtMsg("Stream flag value %#x", stm->Flags()),
        RtFmtMsg("Stream (stream_id=%d) with the flag %s cannot be used for ACL Graph", stm->Id_(), unsupportedFlag));
    return impl_->StreamEndCapture(stm, captureMdl);
}

rtError_t ApiErrorDecorator::StreamGetCaptureInfo(
    const Stream* const stm, rtStreamCaptureStatus* const status, Model** const captureMdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_INVALID_VALUE, "Obtaining the capture information of a stream");
    COND_RETURN_AND_MSG_OUTER(
        (status == nullptr) && (captureMdl == nullptr), RT_ERROR_INVALID_VALUE, ErrorCode::EE1022,
        "rtStreamGetCaptureInfo", "nullptr and nullptr", "status and captureMdl",
        "Parameters status and captureMdl cannot both be nullptr");

    return impl_->StreamGetCaptureInfo(stm, status, captureMdl);
}

rtError_t ApiErrorDecorator::StreamBeginTaskUpdate(Stream* const stm, TaskGroup* handle)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_INVALID_VALUE, "Marking the start of the task to be updated");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        handle, RT_ERROR_INVALID_VALUE, "Marking the start of the task to be updated");

    COND_RETURN_AND_MSG_OUTER(
        (stm->IsCapturing()), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016,
        "Marking the start of the task to be updated",
        RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", stm->Id_()));

    COND_RETURN_AND_MSG_OUTER(
        stm->IsModelStream(), RT_ERROR_STREAM_MODEL, ErrorCode::EE1016, "Marking the start of the task to be updated",
        "Only single operator stream is supported");

    return impl_->StreamBeginTaskUpdate(stm, handle);
}

rtError_t ApiErrorDecorator::StreamEndTaskUpdate(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Marking the end of the task to be updated");

    COND_RETURN_AND_MSG_OUTER(
        (stm->IsCapturing()), RT_ERROR_STREAM_CAPTURED, ErrorCode::EE1016, "Marking the end of the task to be updated",
        RtFmtMsg("Stream (stream_id=%d) during the capture stage is not supported", stm->Id_()));

    COND_RETURN_AND_MSG_OUTER(
        stm->IsModelStream(), RT_ERROR_STREAM_MODEL, ErrorCode::EE1016, "Marking the end of the task to be updated",
        "Only single operator stream is supported");

    return impl_->StreamEndTaskUpdate(stm);
}

rtError_t ApiErrorDecorator::ModelGetNodes(const Model* const mdl, uint32_t* const num)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(mdl, RT_ERROR_INVALID_VALUE, "Obtaining model node information");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(num, RT_ERROR_INVALID_VALUE, "Obtaining model node information");

    return impl_->ModelGetNodes(mdl, num);
}

rtError_t ApiErrorDecorator::ModelDebugDotPrint(const Model* const mdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        mdl, RT_ERROR_INVALID_VALUE, "Exporting the model running instance information in DOT format");

    return impl_->ModelDebugDotPrint(mdl);
}

rtError_t ApiErrorDecorator::ModelDebugJsonPrint(const Model* const mdl, const char* path, const uint32_t flags)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        mdl, RT_ERROR_INVALID_VALUE, "Exporting the model running instance information in JSON format");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        path, RT_ERROR_INVALID_VALUE, "Exporting the model running instance information in JSON format");
    return impl_->ModelDebugJsonPrint(mdl, path, flags);
}

rtError_t ApiErrorDecorator::StreamAddToModel(Stream* const stm, Model* const captureMdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        stm, RT_ERROR_INVALID_VALUE, "Binding a model running instance to a stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        captureMdl, RT_ERROR_INVALID_VALUE, "Binding a model running instance to a stream");
    COND_RETURN_AND_MSG_OUTER(
        captureMdl->GetModelType() != RT_MODEL_CAPTURE_MODEL, RT_ERROR_INVALID_VALUE, ErrorCode::EE1016,
        "Binding a model running instance to a stream", "Non ACL Graph mode is not supported");

    const char_t* const unsupportedFlag = GetUnsupportedCaptureStreamFlag(stm->Flags());
    COND_RETURN_AND_MSG_OUTER(
        unsupportedFlag != nullptr, RT_ERROR_STREAM_INVALID, ErrorCode::EE1006, "rtStreamAddToModel",
        RtFmtMsg("Stream flag value %#x", stm->Flags()),
        RtFmtMsg("Stream (stream_id=%d) with the flag %s cannot be used for ACL Graph", stm->Id_(), unsupportedFlag));

    COND_RETURN_WARN(
        (dynamic_cast<CaptureModel*>(captureMdl))->IsSubCaptureModel(), RT_ERROR_FEATURE_NOT_SUPPORT,
        "sub ACL Graph does not support adding streams");

    return impl_->StreamAddToModel(stm, captureMdl);
}

rtError_t ApiErrorDecorator::ThreadExchangeCaptureMode(rtStreamCaptureMode* const mode)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        mode, RT_ERROR_INVALID_VALUE, "Switching the capture mode of the current thread");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (static_cast<uint32_t>(*mode) >= RT_STREAM_CAPTURE_MODE_MAX), RT_ERROR_INVALID_VALUE,
        "Switching the capture mode of the current thread", StreamCaptureModeToString(*mode), "mode",
        "less than " + std::to_string(RT_STREAM_CAPTURE_MODE_MAX));

    return impl_->ThreadExchangeCaptureMode(mode);
}

rtError_t ApiErrorDecorator::StreamBeginTaskGrp(Stream* const stm)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Marking the start of a task group");
    COND_RETURN_AND_MSG_OUTER(
        (!stm->IsCapturing()), RT_ERROR_STREAM_NOT_CAPTURED, ErrorCode::EE1016, "Marking the start of a task group",
        RtFmtMsg("Stream (stream_id=%d) is not in the capture stage", stm->Id_()));
    return impl_->StreamBeginTaskGrp(stm);
}

rtError_t ApiErrorDecorator::StreamEndTaskGrp(Stream* const stm, TaskGroup** const handle)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Marking the end of a task group");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(handle, RT_ERROR_INVALID_VALUE, "Marking the end of a task group");
    COND_RETURN_AND_MSG_OUTER(
        (!stm->IsCapturing()), RT_ERROR_STREAM_NOT_CAPTURED, ErrorCode::EE1016, "Marking the end of a task group",
        RtFmtMsg("Stream (stream_id=%d) is not in the capture stage", stm->Id_()));
    return impl_->StreamEndTaskGrp(stm, handle);
}

rtError_t ApiErrorDecorator::TaskGetSeqId(rtTask_t task, uint32_t* id)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        task, RT_ERROR_INVALID_VALUE, "Obtaining the Submission Queue Entry (SQE) ID of a task");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        id, RT_ERROR_INVALID_VALUE, "Obtaining the Submission Queue Entry (SQE) ID of a task");
    return impl_->TaskGetSeqId(task, id);
}

rtError_t ApiErrorDecorator::ModelTaskDisable(rtTask_t task)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        task, RT_ERROR_INVALID_VALUE, "Setting the status of a specified task to disabled");
    return impl_->ModelTaskDisable(task);
}

rtError_t ApiErrorDecorator::ModelTaskEnable(rtTask_t task)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(task, RT_ERROR_INVALID_VALUE, "Enabling a captured task");
    return impl_->ModelTaskEnable(task);
}

rtError_t ApiErrorDecorator::ModelUpdate(Model* mdl)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(mdl, RT_ERROR_INVALID_VALUE, "Model update");
    COND_RETURN_AND_MSG_OUTER(
        mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1016, "Model update",
        "Non ACL Graph mode is not supported");
    CaptureModel* captureModel = dynamic_cast<CaptureModel*>(mdl);
    COND_RETURN_WARN(
        ((captureModel != nullptr) && captureModel->IsSubCaptureModel()), RT_ERROR_FEATURE_NOT_SUPPORT,
        "sub ACL Graph does not support updating model");
    return impl_->ModelUpdate(mdl);
}

rtError_t ApiErrorDecorator::ModelCondHandleCreate(
    Model* const mdl, uint32_t defaultValue, rtCondHandleFlag_t flag, CondHandle** const handle)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(mdl, RT_ERROR_INVALID_VALUE, "Conditional handle creation");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(handle, RT_ERROR_INVALID_VALUE, "Conditional handle creation");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        static_cast<uint32_t>(flag) > RT_COND_HANDLE_ASSIGN_DEFAULT, RT_ERROR_INVALID_VALUE,
        "Conditional handle creation", CondHandleFlagToString(flag), "flag",
        "[0, " + std::to_string(RT_COND_HANDLE_ASSIGN_DEFAULT) + "]");
    COND_RETURN_AND_MSG_OUTER(
        mdl->GetModelType() != RT_MODEL_CAPTURE_MODEL, RT_ERROR_FEATURE_NOT_SUPPORT, ErrorCode::EE1006,
        "Conditional handle creation", "Creating a conditional handle for the supplied model",
        "The modelRI argument must refer to an ACL Graph");

    return impl_->ModelCondHandleCreate(mdl, defaultValue, flag, handle);
}

rtError_t ApiErrorDecorator::ModelCondHandleGetCondPtr(CondHandle* const handle, uint64_t** const devPtr)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        handle, RT_ERROR_INVALID_VALUE, "Obtaining the device pointer of a conditional handle");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        devPtr, RT_ERROR_INVALID_VALUE, "Obtaining the device pointer of a conditional handle");
    return impl_->ModelCondHandleGetCondPtr(handle, devPtr);
}

rtError_t ApiErrorDecorator::StreamAddCondTask(rtCondTaskParams params, Stream* const stm, uint32_t flags)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(stm, RT_ERROR_INVALID_VALUE, "Adding a conditional task to a stream");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_NAME_AND_FUNC_DESC(
        (static_cast<uint32_t>(params.type) > RT_COND_TASK_TYPE_SWITCH), RT_ERROR_INVALID_VALUE,
        "Adding a conditional task to a stream", CondTaskTypeToString(params.type), "params.type",
        "[0, " + std::to_string(RT_COND_TASK_TYPE_SWITCH) + "]");
    COND_RETURN_AND_MSG_OUTER_WITH_PARAM_AND_FUNC_DESC(
        (flags != 0U), RT_ERROR_INVALID_VALUE, "Adding a conditional task to a stream", flags,
        "0 (reserved parameter)");

    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        params.handle, RT_ERROR_INVALID_VALUE, "Adding a conditional task to a stream");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(
        params.modelRIArray, RT_ERROR_INVALID_VALUE, "Adding a conditional task to a stream");

    return impl_->StreamAddCondTask(params, stm, flags);
}

rtError_t ApiErrorDecorator::ModelTaskGetEnabled(rtTask_t task, uint32_t* isEnabled)
{
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(task, RT_ERROR_INVALID_VALUE, "Getting the enabled status of a task");
    NULL_PTR_RETURN_MSG_OUTER_WITH_FUNC_DESC(isEnabled, RT_ERROR_INVALID_VALUE, "Getting the enabled status of a task");
    return impl_->ModelTaskGetEnabled(task, isEnabled);
}

} // namespace runtime
} // namespace cce
