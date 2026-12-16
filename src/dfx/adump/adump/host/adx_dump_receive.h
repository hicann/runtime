/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ADX_DATA_DUMP_COMPONENT_H
#define ADX_DATA_DUMP_COMPONENT_H
#include <atomic>
#include <map>
#include <vector>
#include "adx_component.h"
#include "adx_comm_opt_manager.h"
#include "adx_msg_proto.h"
#include "adx_dump_process.h"
#include "dump/adump_pub.h"
// AdumpHandleDumpRequest 入参 ::IdeDumpChunk 的完整定义（pkg_inc/dump 共享头，
// device 库侧（aicpu）与本头同一来源——wire 形态两侧同型）。cpp 需字段访问故亦 include。
#include "dump/adump_device_pub.h"
#if (defined(_WIN32) || defined(_WIN64) || defined(_MSC_VER))
#define ADX_DUMP_RECEIVE_API __declspec(dllexport)
#else
#define ADX_DUMP_RECEIVE_API __attribute__((visibility("default")))
#endif
namespace Adx {

// SOC 直调入口：实现为 Dispatch 的**形态适配层**，一份代码两个入口
// （EP hdc 收包循环 / SOC 同进程直调）。aicpu 侧给 IdeDumpChunk（fileName/dataBuf
// 分离），而 Dispatch 吃 MsgProto+DumpChunk（EP 收包形态），故本入口先拼一条等价
// data 消息再进同一 Dispatch，分支逻辑零复制。
// 入参形态与 IdeDumpData 完全一致（wire 形态 IdeDumpChunk，aicpu 侧现役调用习惯零改动），
// flag 驱动四分支与 EP 收包完全一致；SOC 同进程无应答通路（CommHandle 空壳），分支内
// 应答 Send 失败降为日志，落盘照常。
// device 库侧解析本符号（见 device/adx_dump_soc_helper.cpp）：优先弱符号直判（加载期重定位，零开销、
// 无 MDC 陷阱），未绑定则 dlopen(RTLD_NOLOAD)+dlsym 兜底（覆盖 device 库先于 host 库加载的顺序）；
// 两者皆失败 → 不进本函数，aicpu 回退 HDC 老链路。
// extern "C" 必须：dlsym 按裸符号名取——C++ 名字修饰（_ZN3Adx22...）会让 aicpu 侧
// dlsym("AdumpHandleDumpRequest") 取不到（adump_pub.h 现役导出同款 extern "C" 先例）。
extern "C" ADX_DUMP_RECEIVE_API int32_t AdumpHandleDumpRequest(const struct ::IdeDumpChunk* dumpChunk);

class AdxDumpReceive : public AdxComponent {
public:
    ~AdxDumpReceive() override {}
    int32_t Init() override;
    const std::string GetInfo() override { return "DataDump"; }
    ComponentType GetType() override { return ComponentType::COMPONENT_DUMP; }
    int32_t Process(const CommHandle& handle, const SharedPtr<MsgProto>& proto) override;
    int32_t UnInit() override;
    int32_t Terminate() override;

    // SOC 直调（AdumpHandleDumpRequest）的分发入口：默认实例经 protected Dispatch 受理请求，
    // 按响应的 needSend 折算同步语义返回码（SOC 无应答通路）。EP 收包循环不经此口。
    static int32_t DispatchDirect(
        const CommHandle& handle, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk);

protected:
    // 【2026-11-17 改造】分发结果：业务状态 + 是否由统一应答点发送。
    // 对齐 master 的「业务处理 → 统一应答」结构（master 原貌见 Receive 的 SendResponse 单点），
    // 避免应答逻辑散落在各 handler（改造前 10 处 SendXxx / 6 处 SOC 空壳样板）：
    //   - status   ：业务结果，由主流程统一回给设备（未自行应答时）；
    //   - needSend ：false 表示该分支已自行应答（CHECKSUPPORT 走 SendMsgData 且带位图 dataBuf）。
    struct DumpResponse {
        MsgStatus status{MsgStatus::MSG_STATUS_NONE_ERROR};
        bool needSend{true};
    };

    // 数据回传 四分支分发：单条 data 消息的处理内核。
    // EP hdc 收包循环（Receive）与 SOC 直调（AdumpHandleDumpRequest，SOC 直调）共用同一入口。
    // deviceId 由调用方给出：EP 传握手消息里的连接设备号（PrepareComponentProcess 已按 HDC session
    // 属性覆写），SOC 直调无连接可查、传消息包头值（设备侧恒填 0）。
    // 返回契约：IDE_DAEMON_OK = 已受理（resp 有效，应答由调用方按 resp.needSend 统一发）；
    //           IDE_DAEMON_ERROR = 坏包（framing/语义不可解析，不应答，靠对端超时/错误自回退）。
    // 未知 flag 仍属"已受理"（framing 完整，只是本版不认识其语义）：回 NOT_SUPPORT 后继续收包。
    // 应答统一在调用方（Receive / SOC 直调 适配层）完成——EP 走 SendResponse 校验；
    // SOC 空壳 CommHandle 无应答通路，降为日志并由返回值承载同步语义。
    int32_t Dispatch(
        const CommHandle& handle, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, uint32_t deviceId,
        DumpResponse& resp);
    // 回传分支1：CHECKSUPPORT 能力探测应答——按"请求位 ∩ 编译期支持"回 uint64 位图。
    // 特例：应答载荷是位图 dataBuf，必须走 SendMsgData（非 status 应答）→ 自行发送并置 resp.needSend=false。
    int32_t HandleCheckSupport(const CommHandle& handle, const uint8_t* dataBuf, uint32_t bufLen, DumpResponse& resp);
    // 回传分支3：REQ_WITH_ID（8B=streamId+taskId）反查 登记缓存 → 批量拷贝 → 入队 → 回收；结果写 resp.status。
    int32_t HandleDumpReqWithId(uint32_t deviceId, const uint8_t* dataBuf, uint32_t bufLen, DumpResponse& resp);
    // 老文件分片路径：分片数据入 record 队列（应答由调用方统一发出）
    int32_t HandleLegacyFileChunk(const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, DumpResponse& resp);
    // 分支4：REQ_WITH_OPINFO（DumpData proto 字节）Parse → 拷贝 → 入队；结果写 resp.status。
    // fileName 取自消息（aicpu 拼好的落盘路径）；proto 字节原样作文件头（不重建）。
    int32_t HandleDumpReqWithOpInfo(uint32_t deviceId, const DumpChunk& dumpChunk, DumpResponse& resp);
    // flag=4 分支入口：新语义解析失败回落老分片路径（新老协议撞号容错）
    int32_t HandleDumpReqWithOpInfoFallback(
        uint32_t deviceId, const SharedPtr<MsgProto>& msgPtr, const DumpChunk& dumpChunk, DumpResponse& resp);
    // ③④共用的拷贝落盘：逐 tensor 判方向（判向）→ 拷贝 → 入落盘队列。
    // protoBuf/fileName 由调用侧备好（③现拼/④对端原产），返回是否全部入队成功。
    // 内部按"本条请求实际需要的字节数"分配分片缓冲（≤128MB），不必整块预留。
    bool CopyTensorsAndEnqueue(
        const std::string& protoBuf, const std::string& fileName, const std::vector<TensorInfo>& tensorInfos,
        uint32_t devId);
    // 本条请求的分片缓冲容量：8B protoSize + proto + 各 tensor，封顶一片（DUMP_FILE_SLICE_SIZE）。
    // 整块预留会把每条请求都付一次满片清零的代价；独立暴露便于单测直接验证上限与精确值。
    static size_t CalcChunkBufferSize(const std::string& protoBuf, const std::vector<TensorInfo>& tensorInfos);

private:
    int32_t Receive(const CommHandle& handle, const SharedPtr<MsgProto>& proto);
    void StoreSession(uint32_t deviceId, AdxCommHandle handle);
    void ReleaseSession(uint32_t deviceId, AdxCommHandle handle);
    std::atomic<bool> init_{false};
    std::mutex mutex_;
    std::map<uint32_t, std::vector<AdxCommHandle>> handles_;
};
} // namespace Adx
#endif
