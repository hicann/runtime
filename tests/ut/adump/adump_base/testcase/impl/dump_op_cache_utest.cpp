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

// 下发侧回滚只删本条：同流上已下发、尚未回传的其他算子必须原样保留。
// （回滚若用 RemoveByStream，会把同流在途条目一并删掉，它们的 REQ_WITH_ID 反查随即 MISS。）
TEST_F(DumpOpCacheUtest, Test_RemoveEntry_OnlyDropsItself)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 1U, DumpOpCache::StreamKind::kNormal, "kept"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 2U, DumpOpCache::StreamKind::kNormal, "rolled"));

    EXPECT_TRUE(DumpOpCache::Instance().RemoveEntry(0U, 3U, 2U));
    EXPECT_EQ(DumpOpCache::Instance().Size(), 1U);

    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 1U, found));  // 同流在途条目仍在
    EXPECT_EQ(found.opName, "kept");
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 3U, 2U, found)); // 被回滚的条目已不在
    EXPECT_FALSE(DumpOpCache::Instance().RemoveEntry(0U, 3U, 2U));   // 重复回滚是无操作
}

// 回滚后辅键索引同步维护：被删条目的 taskId 查不到，也不误中他人。
TEST_F(DumpOpCacheUtest, Test_RemoveEntry_KeepsTaskIndexConsistent)
{
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 7U, DumpOpCache::StreamKind::kNormal, "gone"));
    EXPECT_TRUE(DumpOpCache::Instance().RemoveEntry(0U, 3U, 7U));

    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 7U, found));

    // 同 taskId 在另一条流上的条目不受影响（辅键是多命中的，只删对应下标）
    DumpOpCache::Instance().Register(MakeEntry(0U, 9U, 7U, DumpOpCache::StreamKind::kNormal, "other-stream"));
    EXPECT_TRUE(DumpOpCache::Instance().RemoveEntry(0U, 3U, 7U) == false);
    ASSERT_TRUE(DumpOpCache::Instance().LookupByTaskId(0U, 7U, found));
    EXPECT_EQ(found.opName, "other-stream");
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
    DumpParamPool::Instance().Reset();
    void* segAddr = nullptr;
    const DumpParamPool::SegRef ref = DumpParamPool::Instance().Acquire(&segAddr);
    ASSERT_TRUE(ref.isPoolIndex);
    const size_t freeAfterAcquire = DumpParamPool::Instance().freeSegs_.size();

    // 条目持池 SegRef 登记后，同键再登覆盖它——旧格子应归还（空闲数回升一格）。
    DumpOpCache::Entry first = MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "First");
    first.segRef = ref;
    DumpOpCache::Instance().Register(first);
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 42U, DumpOpCache::StreamKind::kNormal, "Second"));
    EXPECT_EQ(DumpParamPool::Instance().freeSegs_.size(), freeAfterAcquire + 1U);

    // 新条目可复用归还的格子（编号最小优先），且反查命中的是覆盖后的条目。
    void* reusedSeg = nullptr;
    const DumpParamPool::SegRef reused = DumpParamPool::Instance().Acquire(&reusedSeg);
    EXPECT_TRUE(reused.isPoolIndex);
    EXPECT_EQ(reused.poolIndex, ref.poolIndex);
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 42U, found));
    EXPECT_EQ(found.opName, "Second");
    DumpOpCache::Instance().Clear(); // 收尾：Clear 本身 Release（幂等，重复归还安全）
    DumpParamPool::Instance().Reset();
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

// Clear 全清：仅供 UT 复位（生产无调用点）；进程退出由 ~DumpOpCache 直接销毁容器，不经本函数。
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

// 代号比对机制本身：显式 BumpEpoch 后旧条目判 MISS、新登记正常命中。
// 生产路径不再递增代号（见 DumpOpCache::BumpEpoch 注释），本用例只覆盖比对逻辑。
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

    DumpOpCache::BumpEpoch(); // 显式切会话：旧条目整体失效（生产路径已不由此触发）

    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 5U, 7U, found)); // 旧会话条目：epoch 不符 MISS
    EXPECT_FALSE(DumpOpCache::Instance().LookupByTaskId(0U, 7U, found));

    DumpOpCache::Entry fresh = entry;
    fresh.opName = "New"; // 同键复用：persistent 流
    DumpOpCache::Instance().Register(fresh);
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 5U, 7U, found));
    EXPECT_EQ(found.opName, "New"); // 命中的是新会话条目
}

// 索引陈旧后的同键去重：中段删除会让其余索引下标整体前移，候选回验全部落空。
// 修复前 Register 只信索引，去重静默失效——同键旧条目残留，且 Lookup 的线性兜底按
// 登记序返回**旧**描述（重执行场景下回传过期 dump 参数）。
TEST_F(DumpOpCacheUtest, Test_RegisterDedup_StaleIndexFallsBackToLinearScan)
{
    // E1/E2/E3 同 taskId 不同流：删掉 E2（中段 erase）后，taskId 索引里 E3 的下标
    // 少 1，回验会命中 E2 原先的位置（现在是 E3 的旧位置 → 不符）。
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 9U, DumpOpCache::StreamKind::kNormal, "E1"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 2U, 9U, DumpOpCache::StreamKind::kNormal, "E2"));
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 9U, DumpOpCache::StreamKind::kNormal, "E3"));
    DumpOpCache::Instance().RemoveByStream(0U, 2U); // 删 E2：其后 E3 的索引下标陈旧
    ASSERT_EQ(DumpOpCache::Instance().Size(), 2U);

    // 同键（dev 0 / stream 3 / task 9）重登记：必须覆盖 E3 而不是再追加一条
    DumpOpCache::Instance().Register(MakeEntry(0U, 3U, 9U, DumpOpCache::StreamKind::kNormal, "E3-new"));
    EXPECT_EQ(DumpOpCache::Instance().Size(), 2U); // 旧 E3 已被覆盖，不残留

    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 3U, 9U, found));
    EXPECT_EQ(found.opName, "E3-new"); // 取最新描述，不是残留的旧条目
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 1U, 9U, found));
    EXPECT_EQ(found.opName, "E1");     // 同 taskId 的另一条流不受影响
}

// 同一缺口在容量淘汰后同样存在：淘汰删表头同样让其余下标前移。
TEST_F(DumpOpCacheUtest, Test_RegisterDedup_AfterEvictionStillOverwrites)
{
    constexpr size_t kTotal = 65536U;
    DumpOpCache::Instance().Clear();
    for (size_t i = 0U; i < kTotal; ++i) {
        DumpOpCache::Instance().Register(MakeEntry(0U, 1U, static_cast<uint32_t>(i)));
    }
    // 再登记一条触发一次表头淘汰（taskId=0 被淘汰，其余下标整体前移 1）
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, static_cast<uint32_t>(kTotal)));
    ASSERT_EQ(DumpOpCache::Instance().Size(), kTotal);

    // 对一条仍在表中的旧键重登记：必须覆盖，size 不变
    DumpOpCache::Instance().Register(MakeEntry(0U, 1U, 1000U, DumpOpCache::StreamKind::kNormal, "Rerun"));
    EXPECT_EQ(DumpOpCache::Instance().Size(), kTotal);
    DumpOpCache::Entry found{};
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 1U, 1000U, found));
    EXPECT_EQ(found.opName, "Rerun");
}

// 满容量后的淘汰路径：条目容器改成 deque 后表头删除是常数开销；同时验证
// ① 淘汰行为本身不变（size 恒为上限、最老条目被移除、新条目可查）
// ② 淘汰告警按条数节流——连续淘汰 2048 条只应打 2 条（每 1024 条一条，首条即打）。
TEST_F(DumpOpCacheUtest, Test_CapacityEvict_DequeAndThrottledLog)
{
    constexpr size_t kTotal = 65536U; // 与实现里的 MAX_ENTRIES_TOTAL 对齐
    constexpr size_t kExtra = 2048U;  // 再多登记 2048 条，触发 2048 次淘汰
    DumpOpCache::Instance().Clear();
    for (size_t i = 0U; i < kTotal; ++i) {
        DumpOpCache::Instance().Register(MakeEntry(0U, 1U, static_cast<uint32_t>(i)));
    }
    ASSERT_EQ(DumpOpCache::Instance().Size(), kTotal);
    EXPECT_EQ(DumpOpCache::Instance().EvictLogCountForTest(), 0U); // 还没开始淘汰

    for (size_t i = 0U; i < kExtra; ++i) {
        DumpOpCache::Instance().Register(MakeEntry(0U, 1U, static_cast<uint32_t>(kTotal + i)));
    }
    EXPECT_EQ(DumpOpCache::Instance().Size(), kTotal); // 容量上限不变

    // 最老的 kExtra 条被淘汰，最新的一条仍在
    DumpOpCache::Entry found{};
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 1U, 0U, found));
    EXPECT_FALSE(DumpOpCache::Instance().Lookup(0U, 1U, static_cast<uint32_t>(kExtra - 1U), found));
    ASSERT_TRUE(DumpOpCache::Instance().Lookup(0U, 1U, static_cast<uint32_t>(kTotal + kExtra - 1U), found));

    // 节流：2048 次淘汰 → 第 0、1024 次各打一条
    EXPECT_EQ(DumpOpCache::Instance().EvictLogCountForTest(), 2U);

    DumpOpCache::Instance().Clear();
}
