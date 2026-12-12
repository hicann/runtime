/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADUMP_IMPL_DUMP_OP_CACHE_H
#define ADUMP_IMPL_DUMP_OP_CACHE_H

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "dump/adump_pub.h"
#include "dump_param_pool.h"

namespace Adx {

// 算子信息登记缓存：新链路（DumpDataInfoWithId）下发侧的登记簿。
// 新算子参数只带 36B 定长三元组（taskId/streamId/dumpSwitchAddr），tensor 描述不随 proto 下发——
//   host 须在"下发时刻"把算子信息存入本表，aicpu 回传 REQ_WITH_ID 时按 (deviceId, streamId, taskId)
//   反查取出（A2A3 形态信息随请求自带，对应回传分支4，互为对偶）。
// 三类流分桶（回收时机不同）：
//   kNormal    —— 普通流：算子下发即登记，dump 完成回调（流状态回调）删条目
//   kPersistent —— 下沉流（RT_STREAM_PERSISTENT）：任务在 host 返回后才执行，条目跟流销毁回调回收
//   kCapture   —— 图捕获流：条目跟图销毁（model 销毁回调）回收
// 兜底：容量护栏淘汰；进程退出随 ~DumpOpCache 一并销毁。
// 65535 归一：A2A3 上 aicpu 统一填 streamId=65535（无效流 id），查询退化为
//   "单 taskId 在指定设备的条目里找"——按 taskId 建辅键索引，不感知形态。
class DumpOpCache {
public:
    // 流类型分桶（登记时由调用方判定：persistent 掩码 / capture 状态 / 其余普通）
    enum class StreamKind : int32_t { kNormal = 0, kPersistent, kCapture };

    // 登记条目：算子四元组键 + 落盘所需的 tensor 描述（登记缓存只存，消费在 数据回传分支3/4）
    struct Entry {
        uint32_t deviceId;
        uint32_t streamId; // A5 真实流 id；A2A3 侧归一 65535（不入键）
        uint32_t taskId;
        uint32_t contextId;
        std::string opType;
        std::string opName;
        std::vector<TensorInfo> tensorInfos; // 输入/输出/工作区按 type 字段区分
        StreamKind kind;
        // capture 条目所属图的 model 句柄值（登记时从 rtStreamGetCaptureInfo 取出；
        // 图销毁回调按此定点回收）。非 capture 条目恒 0；取不到句柄的 capture 条目
        // 也为 0（不匹配任何回调，由容量兜底淘汰——宁可慢回收不可误删他图条目）。
        uintptr_t modelTag{0U};
        // 落盘目录的 model 层（GE 下发的 model_name）：空不加层。
        std::string modelName;
        // 落盘目录的 modelId 层（proto oneof set-ness 直传）：未下发不加层。
        uint32_t modelId{0U};
        bool hasModelId{false};
        // stepId 目录层的三个 device 地址：值在 device 内存随循环变化，登记只存地址，
        // 落盘请求到达时由拷贝 worker 读值算 dumpNumber。stepIdAddr=0 表示未下发不加层。
        uint64_t stepIdAddr{0U};
        uint64_t iterPerLoopAddr{0U};
        uint64_t loopCondAddr{0U};
        // 落盘步数过滤（GE 经 DUMP_ATTR_DUMP_STEP 下发，语法 "0|5-10"）：空串表示不按步过滤。
        // 老链路由 aicpu NeedDump 消费该值，新链路不随 proto 下发，只能登记时留存、回传时自行过滤。
        std::string dumpStep;
        DumpParamPool::SegRef segRef; // 参数池格子引用（下发侧领格时记入；数据回传完成后按此归还，裸地址无操作）
        // 登记时的 dump 会话代号：epoch 递增后旧条目判 MISS（aicpu 拿错误码干净回退）。
        // 生产路径当前不递增（见 BumpEpoch 注释），本比对恒等；保留字段与比对逻辑，
        // 供确需显式切会话的调用方复用。
        uint64_t regEpoch{0U};
        // 登记地址是否为 args 槽：仅 GE WithCfg 线如此（tensorAddr 指向槽而非数据），回传侧落盘前须解引用；
        // 单算子线登记裸地址，恒 false。
        bool needResolveAddr{false};
    };

    static DumpOpCache& Instance();

    // 进程级保存用户配置的 dump 落盘目录（acl.json / SetDumpConfig 下发值）。
    // 背景：数据回传新链路拼落盘文件名时需要配置的 dump_path，而 host/adx_dump_receive.cpp 所在目标
    // 不含 manage/dump_manager 的 include 路径（引 dump_manager.h 编译不过），故借道本 impl 层缓存。
    static void SetConfiguredDumpPath(const std::string& path);
    static std::string GetConfiguredDumpPath();
    // 进程级保存用户配置的 dump_mode（与落盘目录同款借道，SetDumpConfig 发布）：
    // 新链路 branch③ 落盘前过滤 tensor 用。
    static void SetConfiguredDumpMode(uint32_t mode);
    static uint32_t GetConfiguredDumpMode();

    // dump 会话代号递增：此后登记的条目携带新代号，旧代号条目一律判 MISS。
    // 生产路径已无调用点（SetDumpConfig 不再递增——重复 aclmdlSetDump 是支持的场景，
    // 递增会把本会话在途条目判 MISS）。保留本函数供确实需要显式切会话的调用方，
    // 以及直接覆盖比对逻辑的用例。
    static void BumpEpoch();

    // 下发侧登记（下发 新算子前调用）。同键重复登记按"后者覆盖"（重执行场景下取最新描述）。
    void Register(const Entry& entry);

    // 反查（回传分支3）：按 (deviceId, streamId, taskId) 精确查——A5 主链路。
    // devId 参与匹配：多卡下不同设备可登记相同 (streamId, taskId)，缺设备过滤会
    // 串卡命中错误条目。
    // 命中在锁内拷出条目副本（out），返回 true；MISS 返回 false（未登记/已回收），
    // 调用方记日志 + 错误码应答，不崩溃。
    // 拷出语义：不返回内部指针——
    // Register 扩容会使vector 内部指针悬垂，回传拷贝/落盘期间登记线程可能并发写入。
    bool Lookup(uint32_t deviceId, uint32_t streamId, uint32_t taskId, Entry& out);

    // 反查（回传分支3，65535 退化）：单 taskId 在指定设备的条目里找——A2A3 场景（aicpu 无有效流 id）。
    // 多条命中（跨流撞号）取首条（按登记序），日志提示多命中。
    bool LookupByTaskId(uint32_t deviceId, uint32_t taskId, Entry& out);

    // 回收（回收回调）：按流删——普通流 dump 完成、persistent 流销毁。
    void RemoveByStream(uint32_t deviceId, uint32_t streamId);
    // 回收（下发侧回滚）：只删本条登记——领格 / launch 失败时撤销刚登记的条目。
    // 不能用 RemoveByStream：它按流清空，会连带删掉同流上已下发、尚未回传的其他算子
    // （那些算子的 REQ_WITH_ID 反查随即 MISS，dump 数据丢失）。
    // 条目不存在（已被回收回调删掉）时无操作，返回 false。
    bool RemoveEntry(uint32_t deviceId, uint32_t streamId, uint32_t taskId);
    // 回收（回收回调）：按图定点删——capture 条目按登记时记录的 model 句柄值匹配，
    // 只删该图的条目（多 capture 图共存不误删）。
    void RemoveByModel(uint32_t deviceId, uintptr_t modelTag);
    // 全清：仅供 UT 复位（生产无调用点）；关 dump 不清表。
    void Clear();

    // 供 UT/统计：当前条目数。
    size_t Size() const;
    // 供 UT：满容量淘汰告警累计打印条数（验证节流粒度，不暴露内部计数器）。
    size_t EvictLogCountForTest() const;

private:
    DumpOpCache() = default;
    ~DumpOpCache() = default;
    DumpOpCache(const DumpOpCache&) = delete;
    DumpOpCache& operator=(const DumpOpCache&) = delete;

    // 条目最终存储；辅键索引只存下标，条目本体持有所有权。
    // 键：(deviceId, streamId, taskId)——A5 三元组唯一；A2A3 的 streamId 恒 65535 亦入键
    // （65535 是保留无效值，不与真实流 id 冲突）。
    // 用 deque 而不是 vector：容量兜底是"删表头 + 表尾追加"，vector 的 erase(begin()) 要把
    // 其余 65535 条（每条含 string/vector 成员）逐个前移，满容量后每个算子都付一次全表搬移；
    // deque 两端插入删除是常数开销。下标访问语义不变（辅键存下标 + 命中后回验的约定照旧）。
    std::deque<Entry> entries_;
    // taskId 辅键：taskId -> entries_ 下标。两种用途：
    //   ① 65535 退化反查（A2A3，aicpu 无有效流 id）；
    //   ② 精确三元组反查与同键去重的"候选定位"——满容量后条目数恒为上限，逐条全表扫会让
    //      每个算子的下发与回传各付一次 O(n)。候选命中后回验完整键，不符即退化线性扫，
    //      正确性不依赖索引新鲜度。
    std::multimap<uint32_t, size_t> taskIndex_;
    // 淘汰告警节流：满容量后每个算子都会淘汰一条，逐条告警会刷屏（常驻流上必然到达）。
    // 按淘汰条数打点，每 EVICT_LOG_INTERVAL 条打一条（淘汰行为不变，只降日志量）。
    size_t evictCount_{0U};
    mutable std::mutex mtx_;
};

} // namespace Adx
#endif // ADUMP_IMPL_DUMP_OP_CACHE_H
