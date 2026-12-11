/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include "singleton/singleton.h"
#include <cstdlib>
#include <new>
#include <sys/wait.h>
#include <unistd.h>

using namespace analysis::dvvp::common::singleton;

class SingletonClass : public Singleton<SingletonClass> {};

// 另一个单例类型，用于验证标志在多个单例类型间共享。
class AnotherSingletonClass : public Singleton<AnotherSingletonClass> {};

// 多继承场景：Singleton<T> 不是首个基类，基类子对象地址与完整对象地址不同。
class PolymorphicFirstBase {
public:
    virtual ~PolymorphicFirstBase() {}
};

class MultiBaseSingleton : public PolymorphicFirstBase, public Singleton<MultiBaseSingleton> {};

// 仅供子进程内首次构造，用于验证真实 exit 静态析构路径。
class ExitPathSingleton : public Singleton<ExitPathSingleton> {};

// 标志置位后不可复位，因此相关用例在 fork 子进程内执行，通过退出码回传断言结果。
#ifdef MSPROF_UT_GCOV_ENABLED
extern "C" void __gcov_dump(void);
#endif

constexpr int32_t kChildExitSuccess = 0;
constexpr int32_t kChildExitFlagNotSet = 42;
constexpr int32_t kChildExitUnexpected = 43;

class COMMON_SINGLETON_TEST : public testing::Test {
protected:
    virtual void SetUp() override {}

    virtual void TearDown() override {}

    bool RunChildAndExpectSuccess(void (*childBody)())
    {
        pid_t pid = fork();
        if (pid == 0) {
            childBody();
            _exit(kChildExitUnexpected);
        }
        if (pid < 0) {
            return false;
        }
        int32_t status = 0;
        if (waitpid(pid, &status, 0) != pid) {
            return false;
        }
        return WIFEXITED(status) && WEXITSTATUS(status) == kChildExitSuccess;
    }
};

TEST_F(COMMON_SINGLETON_TEST, instance)
{
    GlobalMockObject::verify();

    EXPECT_NE((SingletonClass*)NULL, SingletonClass::instance());
    EXPECT_NE((SingletonClass*)NULL, SingletonClass::instance());
}

// 栈对象析构不应置位全局标志。
TEST_F(COMMON_SINGLETON_TEST, StackObjectDestructionDoesNotSetDestroyedFlag)
{
    ASSERT_FALSE(SingletonClass::destroyed());
    {
        SingletonClass stackObject;
        EXPECT_FALSE(SingletonClass::destroyed());
    }
    EXPECT_FALSE(SingletonClass::destroyed());
}

namespace {
void DestroyInstanceAndCheckGlobalFlag()
{
    SingletonClass* inst = SingletonClass::instance();
    inst->~SingletonClass();
    new (inst) SingletonClass();
    const bool destroyed = SingletonClass::destroyed() && AnotherSingletonClass::destroyed();
#ifdef MSPROF_UT_GCOV_ENABLED
    __gcov_dump();
#endif
    _exit(destroyed ? kChildExitSuccess : kChildExitFlagNotSet);
}

void DestroyMultiBaseInstanceAndCheckFlag()
{
    MultiBaseSingleton* inst = MultiBaseSingleton::instance();
    inst->~MultiBaseSingleton();
    new (inst) MultiBaseSingleton();
    const bool destroyed = Singleton<MultiBaseSingleton>::destroyed();
#ifdef MSPROF_UT_GCOV_ENABLED
    __gcov_dump();
#endif
    _exit(destroyed ? kChildExitSuccess : kChildExitFlagNotSet);
}

// atexit 回调：先注册本回调再构造单例，按 LIFO 顺序执行时单例已析构。
void ExpectDestroyedAfterExitHandlers()
{
    const bool destroyed = Singleton<ExitPathSingleton>::destroyed();
#ifdef MSPROF_UT_GCOV_ENABLED
    __gcov_dump();
#endif
    _exit(destroyed ? kChildExitSuccess : kChildExitFlagNotSet);
}

void ConstructInstanceThenExit()
{
    atexit(ExpectDestroyedAfterExitHandlers);
    (void)ExitPathSingleton::instance();
    exit(kChildExitUnexpected); // 必须用 exit 触发静态析构
}
} // namespace

// instance() 持有的单例析构后，标志全局置位。
TEST_F(COMMON_SINGLETON_TEST, InstanceDestructionSetsGlobalDestroyedFlag)
{
    ASSERT_FALSE(SingletonClass::destroyed());
    EXPECT_TRUE(RunChildAndExpectSuccess(DestroyInstanceAndCheckGlobalFlag));
    EXPECT_FALSE(SingletonClass::destroyed());
}

// 多继承场景下，instance() 持有的单例析构后标志置位。
TEST_F(COMMON_SINGLETON_TEST, MultiInheritanceInstanceDestructionSetsDestroyedFlag)
{
    ASSERT_FALSE(Singleton<MultiBaseSingleton>::destroyed());
    EXPECT_TRUE(RunChildAndExpectSuccess(DestroyMultiBaseInstanceAndCheckFlag));
    EXPECT_FALSE(Singleton<MultiBaseSingleton>::destroyed());
}

// 真实 exit 静态析构路径下标志置位。
TEST_F(COMMON_SINGLETON_TEST, StaticInstanceDestructionOnExitSetsDestroyedFlag)
{
    EXPECT_TRUE(RunChildAndExpectSuccess(ConstructInstanceThenExit));
}
