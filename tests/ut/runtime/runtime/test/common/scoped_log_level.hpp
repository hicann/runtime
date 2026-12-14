/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RUNTIME_UTEST_SCOPED_LOG_LEVEL_HPP_
#define RUNTIME_UTEST_SCOPED_LOG_LEVEL_HPP_

namespace cce::runtime::ut {

class ScopedLogLevel {
public:
    explicit ScopedLogLevel(int enabled);
    ScopedLogLevel(int moduleId, int level, int enabled = 1);
    ~ScopedLogLevel();

    ScopedLogLevel(const ScopedLogLevel&) = delete;
    ScopedLogLevel& operator=(const ScopedLogLevel&) = delete;

private:
    const int previous_;
    const int previousModuleId_;
    const int previousLevel_;
};

} // namespace cce::runtime::ut

#endif // RUNTIME_UTEST_SCOPED_LOG_LEVEL_HPP_
