/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef RT_UTEST_ERRMSG_HELPER_HPP
#define RT_UTEST_ERRMSG_HELPER_HPP

#include <initializer_list>
#include <string>
#include "gtest/gtest.h"
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
#include "error_manager.h"
#endif

namespace cce {
namespace runtime {
namespace ut {
// Normal PC UTs check business behavior. A separate build enables real ErrMsg reporting.
inline void ClearErrMsgIfEnabled()
{
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
    ASSERT_EQ(ErrorManager::GetInstance().Init(), 0);
    (void)ErrorManager::GetInstance().GetErrorMessage();
#endif
}

inline void ExpectErrMsgIfEnabled(const std::string& code, const std::string& expected)
{
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
    const std::string actual = ErrorManager::GetInstance().GetErrorMessage();
    EXPECT_NE(actual.find(code), std::string::npos) << actual;
    EXPECT_NE(actual.find(expected), std::string::npos) << actual;
#else
    (void)code;
    (void)expected;
#endif
}

inline void ExpectNoErrMsgIfEnabled()
{
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
    EXPECT_TRUE(ErrorManager::GetInstance().GetErrorMessage().empty());
#endif
}

inline void ExpectErrMsgFieldsIfEnabled(
    const std::string& code, std::initializer_list<std::string> expected,
    std::initializer_list<std::string> unexpected = {})
{
#if !defined(CFG_DEV_PLATFORM_PC) && !defined(WIN32)
    const std::string actual = ErrorManager::GetInstance().GetErrorMessage();
    testing::Test::RecordProperty("errmsg", actual);
    EXPECT_NE(actual.find(code), std::string::npos) << actual;
    for (const auto& field : expected) {
        EXPECT_NE(actual.find(field), std::string::npos) << actual;
    }
    for (const auto& field : unexpected) {
        EXPECT_EQ(actual.find(field), std::string::npos) << actual;
    }
#else
    (void)code;
    (void)expected;
    (void)unexpected;
#endif
}
} // namespace ut
} // namespace runtime
} // namespace cce
#endif
