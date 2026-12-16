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
// 每设备条目上限：防登记泄漏（回调丢失时的兜底边界，超限丢最老并告警——回收回调正常时到不了这里）
constexpr size_t MAX_ENTRIES_PER_DEVICE = 65536U;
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
    // 同键覆盖：重执行场景（同 stream/task 再次下发）取最新描述。
    for (size_t i = 0U; i < entries_.size(); ++i) {
        const Entry& cur = entries_[i];
        if ((cur.deviceId == entry.deviceId) && (cur.streamId == entry.streamId) && (cur.taskId == entry.taskId)) {
            DumpParamPool::Instance().Release(cur.segRef); // 被覆盖条目先归还池格子，再删条目
            entries_.erase(entries_.begin() + static_cast<int64_t>(i));
            break;
        }
    }
    // 容量兜底：超限丢最老（登记序在前）
    if (entries_.size() >= MAX_ENTRIES_PER_DEVICE) {
        IDE_LOGW(
            "Dump op cache reaches upper limit(%zu), drop the oldest entry (taskId: %u).", MAX_ENTRIES_PER_DEVICE,
            entries_.front().taskId);
        DumpParamPool::Instance().Release(entries_.front().segRef); // 淘汰条目同样先还格再删
        entries_.erase(entries_.begin());
    }
    entries_.emplace_back(entry);
    entries_.back().regEpoch = g_dumpEpoch.load(std::memory_order_acquire); // 会话代号随登记落格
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

void DumpOpCache::RemoveByStream(uint32_t deviceId, uint32_t streamId)
{
    const std::lock_guard<std::mutex> lock(mtx_);
    for (size_t i = 0U; i < entries_.size();) {
        Entry& cur = entries_[i];
        if ((cur.deviceId == deviceId) && (cur.streamId == streamId) && (cur.kind != StreamKind::kCapture)) {
            DumpParamPool::Instance().Release(cur.segRef); // 归还参数池格子
            entries_.erase(entries_.begin() + static_cast<int64_t>(i));
            continue;                                      // erase 后 i 不前进，继续看挪过来的条目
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
