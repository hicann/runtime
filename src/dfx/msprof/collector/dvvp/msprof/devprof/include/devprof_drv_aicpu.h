/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef DEVPROF_DRV_AICPU_H
#define DEVPROF_DRV_AICPU_H

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include "singleton/singleton.h"
#include "queue/block_buffer.h"
#include "utils/utils.h"
#include "prof_dev_api.h"
#include "devprof_common.h"
#include "thread/thread.h"

namespace Devprof {
struct AicpuUserProfileBufferInfo;
}

class DevprofDrvAicpu : public analysis::dvvp::common::singleton::Singleton<DevprofDrvAicpu>,
                        public analysis::dvvp::common::thread::Thread {
    static constexpr size_t HOST_MOVE_BUFFER_MAX_CYCLES = 2048;

public:
    DevprofDrvAicpu();
    ~DevprofDrvAicpu() override;
    int32_t Init(const struct AicpuStartPara* para);
    int32_t Start() override;
    int32_t Stop() override;
    bool IsRegister(void) const;
    void SetProfConfig(uint64_t profConfig);
    uint64_t GetProfConfig() const;
    int32_t CheckFeatureIsOn(uint64_t feature) const;
    bool CheckProfilingIsOn(uint64_t profConfig);
    int32_t ReportAdditionalInfo(uint32_t agingFlag, ConstVoidPtr data, uint32_t length);
    size_t GetBatchReportMaxSize(uint32_t type) const;
    int32_t AdprofInit(const AicpuStartPara* para);
    int32_t ModuleRegisterCallback(uint32_t moduleId, ProfCommandHandle commandHandle);
    void DoCallbackHandle(uint32_t moduleId, ProfCommandHandle commandHandle);
    void CommandHandleLaunch();
    void DeviceReportStart();
    void DeviceReportStop();
    int32_t SendAddtionalInfo();
    bool AddStr2IdIntoBuffer(std::string& str, bool flushWrite = false);
    int32_t ReportStr2IdInfoToHost(std::string& dataStr);
    bool IsSupportHostMove() const { return isSupportHostMove_.load(std::memory_order_acquire); }
    void SetSupportHostMove(bool support) { isSupportHostMove_.store(support, std::memory_order_release); }
    bool InitAdditionalBuffer();
    int32_t RecordHostMoveBufferAddresses(const Devprof::AicpuUserProfileBufferInfo* info);
    // 供自由函数 ProfStartHostMove 在 host move buffer 初始化完成后调用，回灌缓存数据
    int32_t FlushAdditionalBufferToHostMove();
    void Release();
#ifdef __PROF_LLT
public:
    void Reset(void);
#endif

protected:
    void Run(const error_message::ErrorManagerContext& errorContext) override;

private:
    int32_t RegisterDrvChannel(uint32_t devId, uint32_t channelId);
    int32_t WriteDirectlyToHostMoveBuffer(
        const MsprofAdditionalInfo* data, uint32_t recordCount, bool flushWrite = false);
    bool TryUpdateHostMoveReadIndex(uint32_t maxIdx);
    bool TryPublishHostMoveRange(uint32_t maxIdx);
    bool EnsureHostMoveCommitState(uint32_t maxIdx);
    void RunNormalMode();
    bool FillStr2IdIntoBuffer(std::string& dataStr, bool flushWrite = false);
    int32_t ReportStr2IdInfoToHostMove(bool flushWrite = false);

#ifdef __PROF_LLT
public:
#else
private:
#endif
    void UninitHostMoveBuffer();
    volatile bool stopped_;
    // Whether the "host move ring buffer full" event has been logged in the current profiling
    // session. The relaxed atomic flag prevents data races and unbounded repeated events.
    std::atomic<bool> ringFullLogged_{false};
    uint32_t devId_;
    uint32_t channelId_;
    volatile uint64_t profConfig_;
    bool isRegister_;
    // 该开关由 driver start/stop 回调线程写入，由 AICPU 上报线程读取（ReportAdditionalInfo 的
    // 直写判断与入队后复查），跨线程访问，必须使用 atomic 消除数据竞争
    std::atomic<bool> isSupportHostMove_;
    uint8_t* hostMoveBuffer_;
    size_t hostMoveBufferSize_;
    volatile uint32_t* hostMoveWptr_;
    volatile uint32_t* hostMoveRptr_;
    std::atomic<uint64_t> hostMoveReadIndex_{0};
    std::atomic<uint64_t> hostMoveWriteIndex_{0};
    std::atomic<uint64_t> hostMoveIdleWriteIndex_{0};
    std::atomic<bool> hostMoveAcceptingWrites_{false};
    std::atomic<uint32_t> hostMoveActiveWriters_{0};
    std::atomic<uint32_t>* hostMoveCommitCounts_ = nullptr;
    size_t hostMoveCommitCountSize_ = 0;
    std::atomic<uint32_t> hostMoveOverflowDiscardSize_{0};
    size_t hostMoveMaxCycles_{HOST_MOVE_BUFFER_MAX_CYCLES};
    analysis::dvvp::common::queue::BlockBuffer<MsprofAdditionalInfo> aicpuAdditionalBuffer_{};
    // 启动回灌与上报方补灌可能并发进入 FlushAdditionalBufferToHostMove，
    // 该锁仅保护回灌循环，不覆盖上报路径的 BatchPush
    std::mutex flushAdditionalBufferMutex_;
    MsprofCommandHandle command_;
    std::map<uint32_t, std::set<ProfCommandHandle>> moduleCallbacks_;
    std::mutex aicpuRegisterMutex_;
};

#endif
