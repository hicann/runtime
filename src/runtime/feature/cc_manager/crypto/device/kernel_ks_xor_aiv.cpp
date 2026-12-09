/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "kernel_operator.h"

#include "../../task_queue/aivec_task_queue.h"

#include <cstddef>
#include <cstdint>

using namespace AscendC;
using namespace cce::runtime;

namespace {
constexpr uint32_t kChunkBytes = 24U * 1024U;
constexpr uint32_t kBufBytes = kChunkBytes;

constexpr uint32_t kBufNum = 2U;
constexpr uint32_t kModeEncrypt = 0U;
constexpr uint32_t kAivPerSyncGroup = 8U;

template <typename T>
__aicore__ inline T LoadGmBypass(const __gm__ volatile T* addr)
{
    return ReadGmByPassDCache(const_cast<__gm__ T*>(addr));
}

template <typename T>
__aicore__ inline void StoreGmBypass(__gm__ volatile T* addr, T value)
{
    WriteGmByPassDCache(const_cast<__gm__ T*>(addr), value);
}

} // namespace

// 仅 0 号核更新队列状态；其他核只读，每片完成后全核同步。
class KernelKsXorAiv {
public:
    __aicore__ inline void Init(GM_ADDR queueGm, const uint64_t ctlPacked)
    {
        queue_ = reinterpret_cast<__gm__ BarTaskQueue*>(queueGm);
        ctlPacked_ = ctlPacked;
        pipe_.InitBuffer(inQueue_, kBufNum, kBufBytes);
        pipe_.InitBuffer(ksQueue_, kBufNum, kBufBytes);
        pipe_.InitBuffer(outQueue_, kBufNum, kBufBytes);
    }

    __aicore__ inline void Process()
    {
        const uint32_t totalSlices = static_cast<uint32_t>(ctlPacked_ & 0xFFFFFFFFULL);
        const uint32_t mode = static_cast<uint32_t>(ctlPacked_ >> 32U);
        const uint32_t blockIdx = GetBlockIdx();
        const uint32_t blockNum = GetBlockNum();
        if (blockNum > kAivPerSyncGroup) {
            FailAndTerminate(blockIdx, AICC_QUEUE_ERR_PARAM_INVALID);
            return;
        }
        const uint32_t depth = LoadGmBypass(&queue_->depth);
        const uint32_t stride = LoadGmBypass(&queue_->taskDescSize);
        for (uint32_t s = 0U; s < totalSlices; ++s) {
            // Only the leader samples asynchronous host state. The slot remains owned until complete.
            if (blockIdx == 0U) {
                StoreGmBypass(&queue_->deviceErrCode, PrepareSlice(s, depth, stride, mode));
            }
            SyncAll<true>();
            if (LoadGmBypass(&queue_->deviceErrCode) != AICC_QUEUE_ERR_OK) {
                break;
            }
            const auto desc = LoadDesc(queue_->taskDescList + static_cast<uint64_t>(s % depth) * stride);
            const uint32_t len = desc.plaintextLen;
            const uint32_t chunks = (len + kChunkBytes - 1U) / kChunkBytes;
            const uint32_t perChunk = chunks / blockNum;
            const uint32_t remChunk = chunks % blockNum;
            const uint32_t startChunk = (blockIdx * perChunk) + ((blockIdx < remChunk) ? blockIdx : remChunk);
            const uint32_t endChunk = startChunk + perChunk + ((blockIdx < remChunk) ? 1U : 0U);
            for (uint32_t c = startChunk; c < endChunk; ++c) {
                const uint32_t off = c * kChunkBytes;
                const uint32_t n = ((len - off) > kChunkBytes) ? kChunkBytes : (len - off);
                DoChunk(desc, off, n, mode);
            }

            AscendC::SyncAll<true>();
            if (blockIdx == 0U) {
                // An accepted slice completes even if the host cancelled while it ran.
                StoreGmBypass(&queue_->complete, s + 1U);
                StoreGmBypass(
                    reinterpret_cast<__gm__ volatile uint32_t*>(&queue_->deviceStatus),
                    static_cast<uint32_t>(TaskQueueStatus::TASK_QUEUE_STATUS_WAITING));
                StoreGmBypass(&queue_->tail, (s + 1U) % depth);
            }
        }

        // All cores have consumed the final decision before Host can recycle the queue.
        SyncAll<true>();
        if (blockIdx == 0U) {
            if (IsBarTaskQueueTerminated(queue_) && LoadGmBypass(&queue_->deviceErrCode) == AICC_QUEUE_ERR_OK) {
                StoreGmBypass(&queue_->deviceErrCode, AICC_QUEUE_ERR_TERMINATED);
            }
            TerminateBarTaskQueue(queue_);
        }
    }

private:
    __aicore__ inline void FailAndTerminate(const uint32_t blockIdx, const uint32_t errCode)
    {
        if (blockIdx != 0U) {
            return;
        }
        StoreGmBypass(&queue_->deviceErrCode, errCode);
        TerminateBarTaskQueue(queue_);
    }

    __aicore__ inline uint32_t PrepareSlice(uint32_t slice, uint32_t depth, uint32_t stride, uint32_t mode)
    {
        if (depth < BAR_TASK_QUEUE_MIN_DEPTH || stride != sizeof(AiccKeystreamXorSliceDesc) || mode > 1U) {
            return AICC_QUEUE_ERR_PARAM_INVALID;
        }
        auto* slot = PopBarTaskAt(queue_, slice);
        if (slot == nullptr) {
            return AICC_QUEUE_ERR_TERMINATED;
        }
        do {
            const auto d = LoadDesc(slot);
            const uint32_t len = d.plaintextLen;
            if (d.sliceIdx == slice && len != 0U && d.ciphertextLen == len) {
                return AICC_QUEUE_ERR_OK;
            }
        } while (!IsBarTaskQueueTerminated(queue_));
        return AICC_QUEUE_ERR_TERMINATED;
    }

    __aicore__ inline AiccKeystreamXorSliceDesc LoadDesc(__gm__ const uint8_t* const desc) const
    {
        const __gm__ AiccKeystreamXorSliceDesc* const p =
            reinterpret_cast<__gm__ const AiccKeystreamXorSliceDesc*>(desc);
        AiccKeystreamXorSliceDesc d;
        d.ciphertextAddr = LoadGmBypass(&p->ciphertextAddr);
        d.plaintextAddr = LoadGmBypass(&p->plaintextAddr);
        d.ciphertextLen = LoadGmBypass(&p->ciphertextLen);
        d.plaintextLen = LoadGmBypass(&p->plaintextLen);
        d.sliceIdx = LoadGmBypass(&p->sliceIdx);
        d.keystreamAddr = LoadGmBypass(&p->keystreamAddr);
        return d;
    }

    __aicore__ inline void CopyPadGmToUb(LocalTensor<uint8_t> local, __gm__ uint8_t* const gm, uint32_t bytes)
    {
        GlobalTensor<uint8_t> gmTensor;
        gmTensor.SetGlobalBuffer(gm, bytes);
        const DataCopyExtParams extParams{1U, bytes, 0U, 0U, 0U};
        const DataCopyPadExtParams<uint8_t> padParams{false, 0U, 0U, 0U};
        DataCopyPad(local, gmTensor, extParams, padParams);
    }

    __aicore__ inline void CopyPadUbToGm(__gm__ uint8_t* const gm, LocalTensor<uint8_t> local, uint32_t bytes)
    {
        GlobalTensor<uint8_t> gmTensor;
        gmTensor.SetGlobalBuffer(gm, bytes);
        const DataCopyExtParams extParams{1U, bytes, 0U, 0U, 0U};
        DataCopyPad(gmTensor, local, extParams);
    }

    __aicore__ inline void DoChunk(
        const AiccKeystreamXorSliceDesc& desc, const uint32_t off, const uint32_t n, const uint32_t mode)
    {
        __gm__ uint8_t* cipher = reinterpret_cast<__gm__ uint8_t*>(static_cast<uint64_t>(desc.ciphertextAddr));
        __gm__ uint8_t* plain = reinterpret_cast<__gm__ uint8_t*>(static_cast<uint64_t>(desc.plaintextAddr));
        __gm__ uint8_t* ks = reinterpret_cast<__gm__ uint8_t*>(static_cast<uint64_t>(desc.keystreamAddr));
        __gm__ uint8_t* const src = (mode == kModeEncrypt) ? (plain + off) : (cipher + off);
        __gm__ uint8_t* const dst = (mode == kModeEncrypt) ? (cipher + off) : (plain + off);
        __gm__ uint8_t* const ksPtr = ks + off;

        LocalTensor<uint8_t> srcLocal = inQueue_.AllocTensor<uint8_t>();
        LocalTensor<uint8_t> ksLocal = ksQueue_.AllocTensor<uint8_t>();
        LocalTensor<uint8_t> dstLocal = outQueue_.AllocTensor<uint8_t>();

        CopyPadGmToUb(srcLocal, src, n);
        CopyPadGmToUb(ksLocal, ksPtr, n);

        inQueue_.EnQue(srcLocal);
        ksQueue_.EnQue(ksLocal);

        LocalTensor<uint8_t> srcIn = inQueue_.DeQue<uint8_t>();
        LocalTensor<uint8_t> ksIn = ksQueue_.DeQue<uint8_t>();

        const uint32_t vecBytes = (n / 2U) * 2U;
        const uint32_t elems16 = vecBytes / 2U;
        if (elems16 > 0U) {
            auto srcW = srcIn.ReinterpretCast<int16_t>();
            auto ksW = ksIn.ReinterpretCast<int16_t>();
            auto dstW = dstLocal.ReinterpretCast<int16_t>();
            Or(dstW, srcW, ksW, elems16);
            And(srcW, srcW, ksW, elems16);
            Sub(dstW, dstW, srcW, elems16);
        }
        for (uint32_t i = vecBytes; i < n; ++i) {
            dstLocal.SetValue(i, static_cast<uint8_t>(srcIn.GetValue(i) ^ ksIn.GetValue(i)));
        }

        inQueue_.FreeTensor(srcIn);
        ksQueue_.FreeTensor(ksIn);

        outQueue_.EnQue<uint8_t>(dstLocal);
        LocalTensor<uint8_t> outLocal = outQueue_.DeQue<uint8_t>();
        CopyPadUbToGm(dst, outLocal, n);
        outQueue_.FreeTensor(outLocal);
    }

private:
    TPipe pipe_;
    TQue<QuePosition::VECIN, kBufNum> inQueue_;
    TQue<QuePosition::VECIN, kBufNum> ksQueue_;
    TQue<QuePosition::VECOUT, kBufNum> outQueue_;
    __gm__ BarTaskQueue* queue_{nullptr};
    uint64_t ctlPacked_{0U};
};

extern "C" __global__ __aicore__ void AiccKeystreamXor(GM_ADDR queueGm, const uint64_t ctlPacked)
{
    KernelKsXorAiv op;
    op.Init(queueGm, ctlPacked);
    op.Process();
}
