/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 算子信息登记缓存实现。头文件注释为设计契约，此处为实现细节。
#include <atomic>
#include <mutex>
#include <string>
#include "dump_op_cache.h"
#include "dump_param_pool.h"
#include "log/hdc_log.h"

namespace Adx {
namespace {
// A2A3 归一流 id 语义见头文件反查注释（aicpu 无有效流 id 时统一填 65535，
// host 照实登记、查询侧按 taskId 退化——本文件不引用字面值，常量不落在此处）。
// 每设备条目上限：防登记泄漏（回调丢失时的兜底边界，超限丢最老并告警——回收回调正常时到不了这里）
constexpr size_t MAX_ENTRIES_PER_DEVICE = 65536U;

// taskIndex_ 索引只作"候选定位"：entries_ 中段 erase 后索引记录的下标会失效
// （取条目会命中错误条目或越界）。命中后回验 taskId（+devId），不符则换下一个
// 候选或退化为全表线性扫——正确性不依赖索引新鲜度，撞号/陈旧场景退化一次线性扫。
bool LookupEntryByIndexDev(
    const std::vector<DumpOpCache::Entry>& entries, size_t candidateIdx, uint32_t deviceId, uint32_t taskId,
    const DumpOpCache::Entry*& outEntry)
{
    if (candidateIdx < entries.size() && entries[candidateIdx].taskId == taskId &&
        entries[candidateIdx].deviceId == deviceId) {
        outEntry = &entries[candidateIdx];
        return true;
    }
    return false;
}

// 只删除 taskIndex_ 中"taskId → 指定下标"的单个节点：multimap::erase(key) 会清掉该
// key 的全部节点，跨流/跨设备撞号场景下另一条 Entry 仍在 entries_ 中却失去索引。
// 找不到对应节点（索引陈旧）时静默返回——回验机制保证查询侧恒正确。
void EraseTaskIndexOne(std::multimap<uint32_t, size_t>& taskIndex, uint32_t taskId, size_t entryIdx)
{
    const auto range = taskIndex.equal_range(taskId);
    for (auto it = range.first; it != range.second; ++it) {
        if (it->second == entryIdx) {
            taskIndex.erase(it);
            return;
        }
    }
}
} // namespace

DumpOpCache& DumpOpCache::Instance()
{
    static DumpOpCache instance;
    return instance;
}

// dump 会话代号：0 起步，仅显式调用 BumpEpoch 才递增（生产路径无调用点——跨会话
// 残留由 UnSetDumpConfig 的 Clear() 清表兜底）。代号恒 0 时所有条目同代号命中。
std::atomic<uint64_t> g_dumpEpoch{0};

void DumpOpCache::BumpEpoch() { g_dumpEpoch.fetch_add(1U, std::memory_order_release); }

// 配置的 dump 落盘目录（进程级）。实现细节见头文件注释。
namespace {
std::mutex g_configuredDumpPathMtx;
std::string g_configuredDumpPath;
std::mutex g_configuredDumpModeMtx;
uint32_t g_configuredDumpMode = 0U;
} // namespace

void DumpOpCache::SetConfiguredDumpPath(const std::string& path)
{
    const std::lock_guard<std::mutex> lock(g_configuredDumpPathMtx);
    g_configuredDumpPath = path;
}

std::string DumpOpCache::GetConfiguredDumpPath()
{
    const std::lock_guard<std::mutex> lock(g_configuredDumpPathMtx);
    return g_configuredDumpPath;
}

void DumpOpCache::SetConfiguredDumpMode(uint32_t mode)
{
    const std::lock_guard<std::mutex> lock(g_configuredDumpModeMtx);
    g_configuredDumpMode = mode;
}

uint32_t DumpOpCache::GetConfiguredDumpMode()
{
    const std::lock_guard<std::mutex> lock(g_configuredDumpModeMtx);
    return g_configuredDumpMode;
}

void DumpOpCache::Register(const Entry& entry)
{
    const std::lock_guard<std::mutex> lock(mtx_);
    // 同键覆盖：重执行场景（同 stream/task 再次下发）取最新描述。删除后后续条目
    // 下标前移、索引失效，LookupByTaskId 侧靠回验兜底（见上）。
    for (size_t i = 0U; i < entries_.size(); ++i) {
        const Entry& cur = entries_[i];
        if ((cur.deviceId == entry.deviceId) && (cur.streamId == entry.streamId) && (cur.taskId == entry.taskId)) {
            DumpParamPool::Instance().Release(cur.segRef); // 被覆盖条目先归还池格子，再删条目
            EraseTaskIndexOne(taskIndex_, cur.taskId, i);
            entries_.erase(entries_.begin() + static_cast<int64_t>(i));
            break;
        }
    }
    // 容量兜底：超限丢最老（登记序在前）；taskIndex_ 仅删该条目对应的单个索引节点，
    // 其余条目下标虽随之失效但由回验机制兜底（索引候选命中后回验 taskId）
    if (entries_.size() >= MAX_ENTRIES_PER_DEVICE) {
        IDE_LOGW(
            "Dump op cache reaches upper limit(%zu), drop the oldest entry (taskId: %u).", MAX_ENTRIES_PER_DEVICE,
            entries_.front().taskId);
        DumpParamPool::Instance().Release(entries_.front().segRef); // 淘汰条目同样先还格再删
        EraseTaskIndexOne(taskIndex_, entries_.front().taskId, 0U);
        entries_.erase(entries_.begin());
    }
    entries_.emplace_back(entry);
    entries_.back().regEpoch = g_dumpEpoch.load(std::memory_order_acquire); // 会话代号随登记落格
    (void)taskIndex_.emplace(entry.taskId, entries_.size() - 1U);
}

bool DumpOpCache::Lookup(uint32_t deviceId, uint32_t streamId, uint32_t taskId, Entry& out)
{
    const std::lock_guard<std::mutex> lock(mtx_);
    for (const Entry& cur : entries_) {
        // devId 参与匹配：多卡下不同设备可登记相同 (streamId, taskId)，缺 devId 会串卡
        if ((cur.deviceId == deviceId) && (cur.streamId == streamId) && (cur.taskId == taskId)) {
            // 会话代号不等 = 旧会话在途回传（persistent 流跨会话复用）——判 MISS 走错误码回退
            if (cur.regEpoch != g_dumpEpoch.load(std::memory_order_acquire)) {
                continue;
            }
            out = cur; // 锁内拷出：回传拷贝/落盘持副本进行，不与本表锁交叠
            return true;
        }
    }
    return false;
}

bool DumpOpCache::LookupByTaskId(uint32_t deviceId, uint32_t taskId, Entry& out)
{
    const std::lock_guard<std::mutex> lock(mtx_);
    const auto range = taskIndex_.equal_range(taskId);
    if (range.first == range.second) {
        return false;
    }
    // 多命中（跨流撞号）：取首条（登记序），日志提示
    size_t hitCount = 0U;
    for (auto it = range.first; it != range.second; ++it) {
        ++hitCount;
    }
    if (hitCount > 1U) {
        IDE_LOGW("Task id %u hits %zu entries (cross-stream), use the first registered.", taskId, hitCount);
    }
    // 索引只作候选定位：命中后回验 taskId + devId，不符（中段删除致陈旧/跨卡条目）继续找下一条
    // 候选——索引节点与 entries_ 多对多（撞号），不能只看首个候选
    for (auto it = range.first; it != range.second; ++it) {
        const Entry* found = nullptr;
        if (LookupEntryByIndexDev(entries_, it->second, deviceId, taskId, found) &&
            (found->regEpoch == g_dumpEpoch.load(std::memory_order_acquire))) {
            out = *found;
            return true;
        }
    }
    // 全部候选失效（索引陈旧）：退化为线性扫，语义与"取登记序首条"一致
    for (const Entry& cur : entries_) {
        if ((cur.taskId == taskId) && (cur.deviceId == deviceId) &&
            (cur.regEpoch == g_dumpEpoch.load(std::memory_order_acquire))) {
            out = cur;
            return true;
        }
    }
    return false;
}

void DumpOpCache::RemoveByStream(uint32_t deviceId, uint32_t streamId)
{
    const std::lock_guard<std::mutex> lock(mtx_);
    for (size_t i = 0U; i < entries_.size();) {
        Entry& cur = entries_[i];
        if ((cur.deviceId == deviceId) && (cur.streamId == streamId) && (cur.kind != StreamKind::kCapture)) {
            DumpParamPool::Instance().Release(cur.segRef); // 归还参数池格子
            // 只删当前条目对应的单个索引节点：erase(taskId) 会清掉同 taskId 的全部
            // 索引，撞号条目仍在 entries_ 中却查不到（误报 MISS）
            EraseTaskIndexOne(taskIndex_, cur.taskId, i);
            entries_.erase(entries_.begin() + static_cast<int64_t>(i));
            continue; // erase 后 i 不前进，继续看挪过来的条目
        }
        ++i;
    }
}

void DumpOpCache::RemoveByModel(uint32_t deviceId, uintptr_t modelTag)
{
    // capture 条目按登记时记录的 model 句柄值定点回收：只删该图的条目，多图共存不误删。
    // modelTag=0 的条目（登记时取不到句柄）不匹配任何回调，由容量兜底最终淘汰。
    const std::lock_guard<std::mutex> lock(mtx_);
    for (size_t i = 0U; i < entries_.size();) {
        Entry& cur = entries_[i];
        if ((cur.kind == StreamKind::kCapture) && (cur.deviceId == deviceId) && (cur.modelTag == modelTag)) {
            DumpParamPool::Instance().Release(cur.segRef); // 归还参数池格子
            EraseTaskIndexOne(taskIndex_, cur.taskId, i);
            entries_.erase(entries_.begin() + static_cast<int64_t>(i));
            continue;
        }
        ++i;
    }
}

void DumpOpCache::Clear()
{
    // 清理时机：本处是 UnSetDumpConfig 的兜底而非析构——dump 生命周期以 Set/UnSet
    // 配置为界（非进程界），且静态析构期与常驻回调线程存在竞争。流/persistent 条目的
    // 常态清理由流销毁回调承担、capture 条目由图销毁回调承担——本处仅回收回调链
    // 覆盖不到的残留（流未销毁/图未销毁即关 dump）。格子归还后池块常驻，最终释放
    // 见 ~DumpParamPool。
    const std::lock_guard<std::mutex> lock(mtx_);
    for (const Entry& cur : entries_) {
        DumpParamPool::Instance().Release(cur.segRef); // 归还参数池格子
    }
    entries_.clear();
    taskIndex_.clear();
}

// 先构造参数池单例：保证静态析构时池晚于本类销毁，析构里的 Clear()（内部会
// DumpParamPool::Instance().Release）才安全。构造顺序 -> 销毁逆序，此处先摸一下池即可。
DumpOpCache::DumpOpCache() { (void)DumpParamPool::Instance(); }

// 析构直接复用 Clear()：归还参数池格子 + 清表。
DumpOpCache::~DumpOpCache() { Clear(); }

size_t DumpOpCache::Size() const
{
    const std::lock_guard<std::mutex> lock(mtx_);
    return entries_.size();
}

} // namespace Adx
