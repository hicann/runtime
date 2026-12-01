/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 算子信息缓存 UT（ 桩级断言）：
// 覆盖登记/反查主链（拷出语义）、三类流分桶回收、65535 退化查询（含跨流撞号首中）、同键覆盖、
// 容量兜底、MISS 语义（未登记/已回收）、跨流撞号取首条行为。
#include <gtest/gtest.h>
#include "dump_op_cache.h"

using namespace Adx;

namespace {
DumpOpCache::Entry MakeEntry(
    uint32_t devId, uint32_t streamId, uint32_t taskId, DumpOpCache::StreamKind kind = DumpOpCache::StreamKind::kNormal,
    const std::string& opName = "TestOp", uintptr_t modelTag = 0U)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = devId;
    entry.streamId = streamId;
    entry.taskId = taskId;
    entry.contextId = 7U;
    entry.opType = "TestType";
    entry.opName = opName;
    TensorInfo tensor{};
    tensor.type = TensorType::INPUT;
    tensor.tensorSize = 128U;
    entry.tensorInfos.emplace_back(tensor);
    entry.kind = kind;
    entry.modelTag = modelTag;
    entry.segRef = DumpParamPool::SegRef{}; // 默认裸地址格（Release 无操作，UT 不触碰真 device 内存）
    return entry;
}
} // namespace

class DumpOpCacheUtest : public testing::Test {
protected:
    // 进程级单例：每个用例先全清，互相独立
    virtual void SetUp() { DumpOpCache::Instance().Clear(); }
    virtual void TearDown() { DumpOpCache::Instance().Clear(); }
};

// 主链：登记 → (streamId, taskId) 精确反查命中，字段完整（拷出副本与登记内容一致）。
TEST_F(DumpOpCacheUtest, Test_RegisterThenLookup_Hit)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U));
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "TestOp");
    EXPECT_EQ(found.deviceId, 0U);
    EXPECT_EQ(found.contextId, 7U);
    ASSERT_EQ(found.tensorInfos.size(), 1U);
    EXPECT_EQ(found.tensorInfos[0].tensorSize, 128U);
}

// MISS：未登记的键返回 false（调用方记日志+错误码应答，不崩溃）。
// 注：前两行查的是"已登记条目的错键"（流/task 各错一个）；第三行查空表——顺序先错键后 Clear，
// 覆盖 MISS 的两种来路（键不匹配 / 表空）。
TEST_F(DumpOpCacheUtest, Test_Lookup_Miss)
{
    DumpOpCache::Entry found{};
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U));
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 4U, 42U, found)); // 流不匹配
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 3U, 43U, found)); // task 不匹配
    DumpOpCache::Instance().Clear();                                  // 清表后再查同键 = 空表 MISS
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found)); // 空（已回收）
}

// 同键覆盖：重执行场景取最新描述（第二次登记的 opName 生效）。
TEST_F(DumpOpCacheUtest, Test_Register_SameKeyOverwrite)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "First"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "Second"));
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U); // 不重复堆积
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "Second");
}

// 同键覆盖/容量淘汰路径归还参数池格子：被删条目若持池 SegRef，erase 前必须 Release，
// 否则格子从 freeSegs_ 永久消失（host 内存单调增长）。裸地址格（isPoolIndex=false）
// Release 无操作，两条路径共用同一守卫语义。
TEST_F(DumpOpCacheUtest, Test_Register_SameKeyOverwrite_ReleasesPoolSeg)
{
    // 开池领一格（真实池；UT 专用复位保证起点干净），记下空闲数。
    DumpParamPool::Instance().ResetForUt();
    void* segAddr = nullptr;
    const DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&segAddr);
    ASSERT_TRUE(ref.isPoolIndex);
    const size_t freeAfterAcquire = DumpParamPool::Instance().FreeCount();

    // 条目持池 SegRef 登记后，同键再登覆盖它——旧格子应归还（空闲数回升一格）。
    DumpOpCache::Entry first = MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "First");
    first.segRef = ref;
    DumpOpCache::Instance().Register(first);
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "Second"));
    EXPECT_EQ(DumpParamPool::Instance().FreeCount(), freeAfterAcquire + 1U);

    // 新条目可复用归还的格子（编号最小优先），且反查命中的是覆盖后的条目。
    void* reusedSeg = nullptr;
    const DumpParamPool::SegRef reused = DumpParamPool::Instance().Acquire(&reusedSeg);
    EXPECT_TRUE(reused.isPoolIndex);
    EXPECT_EQ(reused.poolIndex, ref.poolIndex);
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "Second");
    DumpOpCache::Instance().Clear(); // 收尾：Clear 本身 Release（幂等，重复归还安全）
    DumpParamPool::Instance().ResetForUt();
}

// 65535 退化：单 taskId 跨全部桶查（A2A3 场景，aicpu 无有效流 id）。
TEST_F(DumpOpCacheUtest, Test_LookupByTaskId_NormalizedStream)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 65535U, 42U)); // A2A3 登记口径
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 42U, found));
    EXPECT_EQ(found.taskId, 42U);
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 43U, found)); // task MISS
}

// 撞号：同 taskId 多条命中取首条（登记序）。
TEST_F(DumpOpCacheUtest, Test_LookupByTaskId_CrossStreamFirstHit)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 42U, DumpOpCache::StreamKind::kNormal, "First"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 2U, 42U, DumpOpCache::StreamKind::kNormal, "Second"));
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 42U, found));
    EXPECT_EQ(found.opName, "First"); // 首中（登记序）
}

// 分桶回收：普通流按流删（dump 完成回调路径），persistent 同删，capture 不受流删影响。
TEST_F(DumpOpCacheUtest, Test_RemoveByStream_BucketSemantics)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 10U, DumpOpCache::StreamKind::kNormal));
    DumpOpCache::Instance().Register(MakeEntry(0U, 2U, 11U, DumpOpCache::StreamKind::kPersistent));
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 12U, DumpOpCache::StreamKind::kCapture));

    DumpOpCache::Instance().RemoveByStream(0U, 1U); // 普通流删
    EXPECT_EQ(DumpOpCache::Instance().Size(), 2U);
    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 1U, 10U, found));

    DumpOpCache::Instance().RemoveByStream(0U, 2U); // persistent 流销毁删
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U);
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 2U, 11U, found));

    // capture 桶不受流删触及：条目仍在，反查应命中（断言反向——之前误写成 MISS）
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 12U, found)); // capture 仍在（流删不触及）
}

// capture 桶：RemoveByModel 按 model 句柄值定点删（图销毁回调路径）——
// 多 capture 图共存时销毁其一，另一图的条目不受影响；modelTag=0 的条目不匹配任何回调。
TEST_F(DumpOpCacheUtest, Test_RemoveByModel_TargetedByModelTag)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 10U, DumpOpCache::StreamKind::kNormal));
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 12U, DumpOpCache::StreamKind::kCapture, "GraphA", 0xAAAAU));
    DumpOpCache::Instance().Register(MakeEntry(0U, 4U, 13U, DumpOpCache::StreamKind::kCapture, "GraphB", 0xBBBBU));
    DumpOpCache::Instance().Register(MakeEntry(0U, 5U, 14U, DumpOpCache::StreamKind::kCapture)); // 无句柄条目

    DumpOpCache::Instance().RemoveByModel(0U, 0xAAAAU);                                          // 只销毁图 A
    EXPECT_EQ(DumpOpCache::Instance().Size(), 3U);                    // 图 B、无句柄条目、普通流条目保留
    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 3U, 12U, found)); // 图 A 已删
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 4U, 13U, found));  // 图 B 不受影响
    EXPECT_EQ(found.opName, "GraphB");
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 1U, 10U, found));  // 普通流条目不受影响
}

// 兜底：Clear 全清（UnSetDumpConfig 路径）。
TEST_F(DumpOpCacheUtest, Test_Clear_All)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 10U));
    DumpOpCache::Instance().Register(MakeEntry(1U, 65535U, 11U));
    DumpOpCache::Instance().Clear();
    EXPECT_EQ(DumpOpCache::Instance().Size(), 0U);
    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 10U, found));
}

// 回收后反查 MISS：删除同步维护辅键索引（taskIndex_ 不悬垂——查已删 taskId 不命中、不误中他人）。
TEST_F(DumpOpCacheUtest, Test_Remove_IndexConsistency)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 10U));
    DumpOpCache::Instance().Register(MakeEntry(0U, 2U, 11U));
    DumpOpCache::Instance().RemoveByStream(0U, 1U);
    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 10U, found)); // 已删不命中
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 11U, found));  // 未删不受影响
    EXPECT_EQ(found.taskId, 11U);
}

// 设备隔离：反查键含 devId——多卡同 (stream, task) 各查各的，
// 串卡不再发生；devId 不匹配返回 MISS；65535 退化查询同样按设备过滤。
TEST_F(DumpOpCacheUtest, Test_DeviceIsolation)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "Dev0"));
    DumpOpCache::Instance().Register(MakeEntry(1U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "Dev1"));
    EXPECT_EQ(DumpOpCache::Instance().Size(), 2U);
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "Dev0"); // 各设备命中自己的条目
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(1U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "Dev1");
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(2U, 3U, 42U, found)); // 无此设备 MISS
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(1U, 42U, found));
    EXPECT_EQ(found.opName, "Dev1");
}

// 撞号删除：同 taskId 跨流双条目，按流删其一后另一条仍可查到——
// 修复前 taskIndex_.erase(taskId) 清掉整个 key，另一条误报 MISS。
TEST_F(DumpOpCacheUtest, Test_RemoveByStream_TaskIdCollisionKeepsSibling)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 42U, DumpOpCache::StreamKind::kNormal, "First"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 2U, 42U, DumpOpCache::StreamKind::kNormal, "Second"));

    DumpOpCache::Instance().RemoveByStream(0U, 1U); // 只删流 1 的条目
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U);
    DumpOpCache::Entry found{};
    // 65535 退化查询必须仍命中流 2 的条目（修复前此处误报 MISS）
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 42U, found));
    EXPECT_EQ(found.opName, "Second");
    EXPECT_EQ(found.streamId, 2U);
    // 精确反查：已删流 MISS、存留流命中
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 1U, 42U, found));
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 2U, 42U, found));
}

// 跨会话串扰防线：BumpEpoch 后旧条目判 MISS、新登记正常命中。
// 场景：persistent 流跨 dump 会话复用——旧会话在途回传不得命中新会话同键条目。
TEST_F(DumpOpCacheUtest, Test_EpochRejectsStaleEntries)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = 0U;
    entry.streamId = 5U;
    entry.taskId = 7U;
    entry.opName = "Old";
    DumpOpCache::Instance().Register(entry);
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 5U, 7U, found)); // 同会话命中
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 7U, found));

    DumpOpCache::BumpEpoch(); // 模拟重新开 dump（SetDumpConfig 内部同款动作）

    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 5U, 7U, found)); // 旧会话条目：epoch 不符 MISS
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 7U, found));

    DumpOpCache::Entry fresh = entry;
    fresh.opName = "New"; // 同键复用：persistent 流
    DumpOpCache::Instance().Register(fresh);
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 5U, 7U, found));
    EXPECT_EQ(found.opName, "New"); // 命中的是新会话条目
}
