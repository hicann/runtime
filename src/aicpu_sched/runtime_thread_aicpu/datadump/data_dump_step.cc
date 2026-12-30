/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "data_dump_step.hpp"

#include <algorithm>
#include <regex>
#include <stdexcept>
#include <utility>

namespace cce {
namespace runtime_thread_aicpu {
namespace datadump {
namespace {

bool ParseOneStep(const std::string& value, DumpStepFilter& filter)
{
    static const std::regex SINGLE_STEP_PATTERN(R"(\s*(\d+)\s*)");
    static const std::regex INTERVAL_STEP_PATTERN(R"(\s*(\d+)\s*-\s*(\d+)\s*)");
    std::smatch match;
    if (std::regex_match(value, match, SINGLE_STEP_PATTERN)) {
        filter.singleSteps.insert(std::stoull(match[1].str()));
        return true;
    }
    if (!std::regex_match(value, match, INTERVAL_STEP_PATTERN)) {
        return false;
    }
    DumpStepInterval interval;
    interval.start = std::stoull(match[1].str());
    interval.end = std::stoull(match[2].str());
    if (interval.start > interval.end) {
        std::swap(interval.start, interval.end);
    }
    filter.intervals.emplace_back(interval);
    return true;
}

} // namespace

bool ParseDumpStep(const std::string& value, DumpStepFilter& filter)
{
    filter = DumpStepFilter();
    if (value.empty()) {
        return true;
    }
    try {
        size_t begin = 0U;
        while (begin <= value.size()) {
            const size_t separator = value.find('|', begin);
            const std::string step = value.substr(begin, separator - begin);
            if (!ParseOneStep(step, filter)) {
                filter = DumpStepFilter();
                return false;
            }
            if (separator == std::string::npos) {
                break;
            }
            begin = separator + 1U;
        }
    } catch (const std::invalid_argument&) {
        filter = DumpStepFilter();
        return false;
    } catch (const std::out_of_range&) {
        filter = DumpStepFilter();
        return false;
    }
    return true;
}

bool IsDumpStepSelected(const DumpStepFilter& filter, const uint64_t dumpNumber)
{
    if (filter.Empty() || (filter.singleSteps.find(dumpNumber) != filter.singleSteps.end())) {
        return true;
    }
    for (const DumpStepInterval& interval : filter.intervals) {
        if ((dumpNumber >= interval.start) && (dumpNumber <= interval.end)) {
            return true;
        }
    }
    return false;
}

} // namespace datadump
} // namespace runtime_thread_aicpu
} // namespace cce
