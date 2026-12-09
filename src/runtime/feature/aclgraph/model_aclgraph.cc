/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "model.hpp"
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <tuple>
#include "context.hpp"
#include "stream.hpp"
#include "capture_model.hpp"
#include "capture_model_utils.hpp"
#include "cond_handle.hpp"
#include "utils.h"

namespace cce {
namespace runtime {

uint32_t Model::ModelGetNodes(void) const
{
    uint32_t nodeNum = 0U;
    for (Stream* const stm : streams_) {
        nodeNum += stm->GetDelayRecycleTaskSqeNum();
    }

    return nodeNum;
}

struct ModelDebugDotFrame {
    const Model* model;
    std::list<Stream*>::const_iterator nextStream;
    std::list<Stream*>::const_iterator endStream;
    const Stream* stream = nullptr;
    ModelDebugTaskCursor taskCursor{};
    const std::vector<Model*>* subModels = nullptr;
    size_t nextSubModel = 0U;
    bool printModelHeaderAndFooter = false;
    uint32_t deviceId = 0U;
};

void Model::DebugDotPrintStreams(
    std::list<Stream*>::const_iterator begin, std::list<Stream*>::const_iterator end,
    const bool printRootModelHeaderAndFooter) const
{
    std::vector<ModelDebugDotFrame> frames;
    const auto pushModel = [&frames](
                               const Model* const model, std::list<Stream*>::const_iterator first,
                               std::list<Stream*>::const_iterator last, const bool printModelHeaderAndFooter) {
        ModelDebugDotFrame frame{model, first, last};
        frame.printModelHeaderAndFooter = printModelHeaderAndFooter;
        if (printModelHeaderAndFooter) {
            frame.deviceId = model->Context_()->Device_()->Id_();
            RT_LOG_MODEL_DOT("model dot print begin, device_id=%u, model_id=%d.", frame.deviceId, model->id_);
        }
        frames.push_back(frame);
    };
    pushModel(this, begin, end, printRootModelHeaderAndFooter);
    while (!frames.empty()) {
        ModelDebugDotFrame& frame = frames.back();
        // Finish the condition's branches before resuming the stream at the next task.
        if (frame.subModels != nullptr) {
            if (frame.nextSubModel < frame.subModels->size()) {
                const Model* const subModel = (*frame.subModels)[frame.nextSubModel++];
                pushModel(subModel, subModel->streams_.cbegin(), subModel->streams_.cend(), true);
                continue;
            }
            frame.subModels = nullptr;
        }
        if (frame.stream == nullptr && frame.nextStream != frame.endStream) {
            const Stream* const stream = *frame.nextStream++;
            if (stream->StartModelDebugDotStream(frame.taskCursor)) {
                frame.stream = stream;
            }
            continue;
        }
        if (frame.stream != nullptr) {
            TaskInfo* const task = frame.stream->GetNextModelDebugTask(frame.taskCursor);
            if (task == nullptr) {
                frame.stream = nullptr;
                continue;
            }
            frame.stream->LogModelDebugDotTask(task, frame.taskCursor);
            if (task->type == TS_TASK_TYPE_CAPTURE_CONDITION) {
                frame.subModels = &task->u.captureConditionTask.condHandle->GetSubCaptureModels();
                frame.nextSubModel = 0U;
            }
            continue;
        }
        if (frame.printModelHeaderAndFooter) {
            if (frame.model->GetModelType() == RT_MODEL_CAPTURE_MODEL) {
                const auto* const captureModel = static_cast<const CaptureModel*>(frame.model);
                captureModel->DebugDotPrintTaskGroups(frame.deviceId);
            }
            RT_LOG_MODEL_DOT("model dot print end, device_id=%u, model_id=%d.", frame.deviceId, frame.model->id_);
        }
        frames.pop_back();
    }
}

rtError_t Model::ModelDebugDotPrint(void) const
{
    DebugDotPrintStreams(streams_.cbegin(), streams_.cend(), true);
    return RT_ERROR_NONE;
}

struct ModelDebugStream {
    const Model* model;
    const Stream* stream;
};

static void PushModelDebugStreams(const Model* const model, std::vector<ModelDebugStream>& pendingStreams)
{
    const auto streams = model->StreamList_();
    for (auto stm = streams.rbegin(); stm != streams.rend(); ++stm) {
        pendingStreams.push_back({model, *stm});
    }
}

static void PrintModelDebugStreamSortIndices(
    const Model* const model, const std::map<int32_t, const TraceEvent*>& streamRecords, std::ofstream& outputFile,
    uint32_t& sortIndex)
{
    std::vector<ModelDebugStream> pendingStreams;
    PushModelDebugStreams(model, pendingStreams);
    while (!pendingStreams.empty()) {
        const ModelDebugStream current = pendingStreams.back();
        pendingStreams.pop_back();
        const int32_t streamId = current.stream->Id_();
        const auto it = streamRecords.find(streamId);
        if (it == streamRecords.end()) {
            continue;
        }
        const TraceEvent& record = *it->second;
        outputFile << "{\"name\":\"thread_sort_index\",\"ph\":\"M\",\"pid\":\"" << record.pid << "\",\"tid\":\""
                   << record.tid << "\",\"args\":{\"sort_index\":" << sortIndex << "}},\n";
        ++sortIndex;

        if (current.model->GetModelType() != RT_MODEL_CAPTURE_MODEL) {
            continue;
        }
        // Push in reverse order so each stream is followed by its conditional subgraphs.
        const CaptureModel* const captureModel = static_cast<const CaptureModel*>(current.model);
        const auto& conditions = captureModel->GetCondHandleTaskMap();
        const auto first = conditions.lower_bound(std::make_tuple(streamId, static_cast<uint16_t>(0U)));
        auto condition = conditions.upper_bound(std::make_tuple(streamId, std::numeric_limits<uint16_t>::max()));
        while (condition != first) {
            --condition;
            const auto& subModels = condition->second->GetSubCaptureModels();
            for (auto subModel = subModels.rbegin(); subModel != subModels.rend(); ++subModel) {
                PushModelDebugStreams(*subModel, pendingStreams);
            }
        }
    }
}

rtError_t Model::ModelDebugJsonPrint(const char* path, const unsigned int flags) const
{
    const uint32_t deviceId = context_->Device_()->Id_();
    RT_LOG(RT_LOG_EVENT, "model json print begin, device_id=%u, model_id=%d.", deviceId, id_);

    std::string realFilePath = RealPathForFileNotExists(path);
    std::ofstream outputFile(realFilePath);
    COND_RETURN_AND_MSG_OUTER(
        !outputFile.is_open(), RT_ERROR_INVALID_VALUE, ErrorCode::EE1011,
        "Exporting the model running instance information in JSON format", path, "path",
        "Failed to open the JSON file path");
    outputFile << "[\n";
    std::vector<TraceEvent> recordArray;
    for (auto stream = streams_.cbegin(); stream != streams_.cend(); ++stream) {
        Stream* const stm = *stream;
        {
            const bool wasJsonDebugPrintActive = IsJsonDebugPrintActive();
            const ScopeGuard restoreLogMode(
                [wasJsonDebugPrintActive]() { IsJsonDebugPrintActive() = wasJsonDebugPrintActive; });
            IsJsonDebugPrintActive() = true;
            DebugDotPrintStreams(stream, std::next(stream), false);
        }
        (void)stm->CollectTraceEventsForModelStm(recordArray, Id_(), 0.0F, flags);
    }
    std::map<int32_t, const TraceEvent*> streamRecords;
    for (const TraceEvent& record : recordArray) {
        (void)streamRecords.emplace(record.args.streamId, &record);
    }
    uint32_t sortIndex = 0U;
    PrintModelDebugStreamSortIndices(this, streamRecords, outputFile, sortIndex);
    for (size_t i = 0U; i < recordArray.size(); ++i) {
        if (i != 0U) {
            outputFile << ",\n";
        }
        outputFile << Stream::TraceEventToJson(recordArray[i]);
    }
    outputFile << "\n";
    outputFile << "]";
    outputFile.close();

    if (modelType_ == RT_MODEL_CAPTURE_MODEL) {
        const CaptureModel* const captureMdl = dynamic_cast<CaptureModel const*>(this);
        captureMdl->DebugDotPrintTaskGroups(deviceId);
    }

    RT_LOG(RT_LOG_EVENT, "model json print end, device_id=%u, model_id=%d.", deviceId, id_);

    return RT_ERROR_NONE;
}

} // namespace runtime
} // namespace cce
