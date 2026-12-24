/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef __CCE_RUNTIME_STREAM_WITH_DQS_HPP__
#define __CCE_RUNTIME_STREAM_WITH_DQS_HPP__
#include "stream_david.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <list>
#include <memory>
#include "tsch_cmd.h"
#include "task_dqs.hpp"
#include "count_notify.hpp"
#include "notify_c.hpp"

namespace cce {
namespace runtime {

class StreamWithDqs : public DavidStream {
public:
    using DavidStream::DavidStream;
    ~StreamWithDqs() override;

    rtError_t SetupByFlagAndCheck(void) override;
    rtError_t Setup(void) override;
    rtError_t TearDown(const bool terminal = false, bool flag = true) override;
    rtError_t SetDqsSchedCfg(const rtDqsSchedCfg_t* const cfg);

    rtError_t SubmitRecordTask(int32_t timeout) override;
    rtError_t SubmitSyncRecordTask(int32_t timeout, SyncRecordInfo& recordId) override;
    rtError_t WaitTaskFinished(const SyncRecordInfo& recordId, int32_t timeout) override;
    void StreamLock() override;
    void StreamUnLock() override;
    bool IsCqeRecvReserved() const override;
    bool IsSyncRecordTask(const TaskInfo& task) const override;
    TaskInfo* GetSyncRecordTaskAt(uint32_t taskPos) const override;
    uint32_t GetRtsqResumeOffset(const TaskInfo* const taskInfo, const uint32_t sqHead) const override;
    void EnterModelExec() override;
    void ExitModelExec() override;
    bool NeedAbortModelOnTimeout() const override { return true; }
    void HandleTimedOutSyncRecord(const SyncRecordInfo& recordId) override;
    void EnterStreamSync() override;
    void ExitStreamSync() override;

    stars_dqs_ctrl_space_t* GetDqsCtrlSpace() const { return dqsCtrlSpace_; }

    void SetDqsNotify(Notify* notify) { dqsNotify_ = notify; }

    const Notify* GetDqsNotify() const { return dqsNotify_; }

    void SetDqsCountNotify(CountNotify* notify) { dqsCountNotify_ = notify; }

    const CountNotify* GetDqsCountNotify() const { return dqsCountNotify_; }

    stars_dqs_inter_chip_space_t* GetDqsInterChipSpace() const { return dqsInterChipSpace_; }

    void SetAccSubInfo(const stars_queue_subscribe_acc_param_t& param) { accSubInfo_ = param; }

private:
    enum class SyncRecordState : uint8_t {
        WAITING,
        TIMED_OUT // Owner is handling model execution timeout.
    };
    struct SyncRecordEntry {
        SyncRecordInfo id;
        std::condition_variable cv;
        SyncRecordState state = SyncRecordState::WAITING;
    };

    rtError_t CreateDqsCtrlSpace(void);
    rtError_t CreateDqsInterChipSpace(void);
    void DestroyDqsCtrlSpace(void);
    void DestroyDqsInterChipSpace(void);
    rtError_t DestroyAccSubInfo(void);
    rtError_t SetStreamCtrlSpaceInfo(const rtDqsSchedCfg_t* const dqsSchedCfg);
    rtError_t SetCtrlSpaceInputQueInfo(const rtDqsSchedCfg_t* const dqsSchedCfg);
    rtError_t SetCtrlSpaceOutputQueInfo(const rtDqsSchedCfg_t* const dqsSchedCfg);
    void InitCtrlSpaceMbufHandleInfo(void) const;
    rtError_t WaitForSyncTurn(const SyncRecordInfo& recordId);
    rtError_t WaitSyncRecordFinished(const SyncRecordInfo& recordId, int32_t timeout, bool deferTimeout);
    void FinishSyncRecord(const SyncRecordInfo& recordId);
    void ClearSyncRecordConcern(const SyncRecordInfo& recordId) const;
    void MarkSyncRecordTimedOut(const SyncRecordInfo& recordId);
    rtError_t CompleteSyncRecord(const SyncRecordInfo& recordId, rtError_t error, bool isCqeReceived);
    void SetDqsCtrlSpace(stars_dqs_ctrl_space_t* ctrlSpace) { dqsCtrlSpace_ = ctrlSpace; }
    void SetDqsInterChipSpace(stars_dqs_inter_chip_space_t* interChipSpace) { dqsInterChipSpace_ = interChipSpace; }
    bool TryEnterModelExec();
    bool TryEnterStreamSync();
    void NotifyCqeGateWaiters();

    struct CqeGateState {
        uint32_t modelExecCount;
        uint32_t streamSyncCount;
    };
    // Both counters are updated as one atomic state to prevent model execution and stream sync from entering together.
    std::atomic<CqeGateState> cqeGateState_{{0U, 0U}};
    std::atomic<uintptr_t> streamLockOwner_{0U}; // Owner tag for same-thread reentrant streamMutex_.
    uint32_t streamLockDepth_{0U};               // Same-thread reentry depth.
    std::mutex cqeGateWaitMutex_;
    std::condition_variable cqeGateCv_;
    mutable std::mutex syncRecordMutex_;
    // Sync records ordered by submission; front is current owner.
    std::list<std::shared_ptr<SyncRecordEntry>> syncRecords_;
    Notify* dqsNotify_ = nullptr;
    CountNotify* dqsCountNotify_ = nullptr;
    stars_dqs_ctrl_space_t* dqsCtrlSpace_ = nullptr;
    stars_dqs_inter_chip_space_t* dqsInterChipSpace_ = nullptr;
    stars_queue_subscribe_acc_param_t accSubInfo_ = {};
};

} // namespace runtime
} // namespace cce
#endif // __CCE_RUNTIME_STREAM_WITH_DQS_HPP__
