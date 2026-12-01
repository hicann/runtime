/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 参数内存池 UT：懒开池/领还格主链/池耗尽追加/追加失败降级（无效 SegRef）/
// 重复归还幂等/裸地址 SegRef 无操作/Reset 复位后可重开。
// 注：池块由实现直接 std::calloc 采 host 内存（不经 runtime 接口），故失败注入拦
// libc 的 calloc；其余用例均走真实分配，无桩。
#include <cstdlib>
#include <cstring>
#include <gtest/gtest.h>
#include "mockcpp/mockcpp.hpp"
#include "dump_param_pool.h"

using namespace Adx;

namespace {
// 池块专用 calloc 替身：仅对池块尺寸（256*36=9216B）返回空模拟分配失败，
// 其余尺寸转发 malloc+清零——拦截窗口内 libc 内部偶发的 calloc 不被误伤。
void* PoolBlockCallocFail(size_t nmemb, size_t size)
{
    const size_t bytes = nmemb * size;
    if (bytes == DumpParamPool::SEGS_PER_BLOCK * DumpParamPool::SEGMENT_SIZE) {
        return nullptr;
    }
    void* mem = std::malloc(bytes);
    if (mem != nullptr) {
        (void)std::memset(mem, 0, bytes);
    }
    return mem;
}
} // namespace

class DumpParamPoolUtest : public testing::Test {
protected:
    virtual void SetUp() { DumpParamPool::Instance().Reset(); }
    virtual void TearDown()
    {
        DumpParamPool::Instance().Reset();
        GlobalMockObject::verify();
    }
};

// 主链：首次 Acquire 懒开池（1 块 256 格），SegRef 有效、地址非空。
TEST_F(DumpParamPoolUtest, Test_Acquire_LazyInit)
{
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 0U); // 未开池零占用
    void* seg = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
    EXPECT_TRUE(ref.isPoolIndex);
    ASSERT_TRUE(seg != nullptr);
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 1U);
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), DumpParamPool::SEGS_PER_BLOCK - 1U);
    DumpParamPool::Instance().Release(ref);
    // 防御：出参空指针——无效 SegRef 且无池副作用（不消耗空闲格、不追加块）
    const size_t freeBefore = DumpParamPool::Instance().freeSegs_.size();
    const size_t blocksBefore = DumpParamPool::Instance().blocks_.size();
    DumpParamPool::SegRef nullRef = DumpParamPool::Instance().Acquire(nullptr);
    EXPECT_FALSE(nullRef.isPoolIndex);
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), freeBefore);
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), blocksBefore);
}

// 领还主链：Release 后空闲数回升，且格子可复用（再 Acquire 拿到同一格——首编号最小）。
TEST_F(DumpParamPoolUtest, Test_AcquireRelease_Reuse)
{
    void* seg1 = nullptr;
    DumpParamPool::SegRef ref1 = DumpParamPool::Instance().Acquire(&seg1);
    void* seg2 = nullptr;
    DumpParamPool::SegRef ref2 = DumpParamPool::Instance().Acquire(&seg2);
    EXPECT_NE(ref1.poolIndex, ref2.poolIndex); // 不重复发放
    DumpParamPool::Instance().Release(ref1);
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), DumpParamPool::SEGS_PER_BLOCK - 1U);
    void* seg3 = nullptr;
    DumpParamPool::SegRef ref3 = DumpParamPool::Instance().Acquire(&seg3);
    EXPECT_EQ(ref3.poolIndex, ref1.poolIndex); // 归还的格子优先复用（编号最小优先）
    DumpParamPool::Instance().Release(ref2);
    DumpParamPool::Instance().Release(ref3);
}

// 池耗尽自动追加：取光 256 格后再 Acquire → 第 2 块。
TEST_F(DumpParamPoolUtest, Test_Acquire_ExhaustAppendBlock)
{
    for (size_t i = 0; i < DumpParamPool::SEGS_PER_BLOCK; ++i) {
        void* seg = nullptr;
        DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
        ASSERT_TRUE(ref.isPoolIndex) << "seg #" << i;
    }
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 1U);
    void* seg = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
    ASSERT_TRUE(ref.isPoolIndex);                            // 追加成功
    EXPECT_EQ(ref.poolIndex, DumpParamPool::SEGS_PER_BLOCK); // 第 2 块首格
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 2U);
    // 清理：销毁重建太重，直接归还让 TearDown Reset 收尾
}

// 追加失败降级：池块 calloc 失败 → 无效 SegRef + 地址空（下发侧据此走老算子路径）。
// 桩说明：池块分配是 std::calloc 直采 host 内存（非 rtMalloc——device 内存 host 不可写），
// 故拦 calloc 注入失败；替身仅对池块尺寸（9216B）返回空，
// 其余尺寸转发真实分配，拦截窗口内 libc 偶发的 calloc 调用不受影响。
TEST_F(DumpParamPoolUtest, Test_Acquire_AppendFailDegrade)
{
    MOCKER(calloc).stubs().will(invoke(PoolBlockCallocFail));
    void* seg = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
    EXPECT_FALSE(ref.isPoolIndex); // 无效 SegRef
    EXPECT_TRUE(seg == nullptr);   // 调用方降级走老算子路径
    GlobalMockObject::verify();
}

// 裸地址 SegRef（isPoolIndex=false）：Release 无操作、不误入池（降级路径的参数由调用方自管）。
TEST_F(DumpParamPoolUtest, Test_Release_BareAddrNoop)
{
    void* seg = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
    const size_t freeBefore = DumpParamPool::Instance().freeSegs_.size();
    DumpParamPool::SegRef bare{};
    bare.isPoolIndex = false;                // 裸地址
    DumpParamPool::Instance().Release(bare); // 幂等无操作
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), freeBefore);
    DumpParamPool::Instance().Release(ref);
}

// 重复归还：同一 SegRef 还两次不重复入表（幂等），空闲数不虚增。
TEST_F(DumpParamPoolUtest, Test_Release_Idempotent)
{
    void* seg = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg);
    DumpParamPool::Instance().Release(ref);
    const size_t freeAfter = DumpParamPool::Instance().freeSegs_.size();
    DumpParamPool::Instance().Release(ref);                           // 重复归还
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), freeAfter); // 不虚增
    void* seg2 = nullptr;
    DumpParamPool::SegRef ref2 = DumpParamPool::Instance().Acquire(&seg2);
    EXPECT_EQ(ref2.poolIndex, ref.poolIndex); // 复用同一格
    DumpParamPool::Instance().Release(ref2);
}

// 非法编号归还：超界 poolIndex 忽略（不越界访问 blocks_）。
TEST_F(DumpParamPoolUtest, Test_Release_InvalidIndexIgnored)
{
    DumpParamPool::SegRef bogus{};
    bogus.isPoolIndex = true;
    bogus.poolIndex = 999999U;                // 超界
    DumpParamPool::Instance().Release(bogus); // 不崩、不入表
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), 0U);
}

TEST_F(DumpParamPoolUtest, Test_Reset_Reopenable)
{
    void* seg = nullptr;
    (void)DumpParamPool::Instance().Acquire(&seg);
    DumpParamPool::Instance().Reset();
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 0U);
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), 0U);
    void* seg2 = nullptr;
    DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&seg2); // 重开
    ASSERT_TRUE(ref.isPoolIndex);
    EXPECT_EQ(DumpParamPool::Instance().blocks_.size(), 1U);
    DumpParamPool::Instance().Release(ref);
}
