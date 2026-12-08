/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "runtime.hpp"
#include <array>
#include "context.hpp"
#include "device.hpp"
#include "raw_device.hpp"
#include "program.hpp"
#include "module.hpp"
#include "driver.hpp"
#include "npu_driver.hpp"
#include "context_manage.hpp"
#include "global_state_manager.hpp"
#include "dev_info_manage.h"
#include "error_message_manage.hpp"
#include "enum_desc.hpp"
#include "device_error_proc.hpp"
#include "task.hpp"
#include "memory_pool_manager.hpp"
#include "mmpa/mmpa_api.h"

namespace cce {
namespace runtime {
namespace {
constexpr uint32_t PAGE_FAULT_CNT_THRESHOLD = 5000U; // 单次aicore可能发生最多缺页数量48*48
constexpr uint64_t PAGE_FAULT_TIME_THRESHOLD = 2000U;
} // namespace

rtError_t Runtime::CreateReportRasThread()
{
    const std::lock_guard<std::mutex> lk(hbmRasMtx_);
    // 仅创建一个线程用于上报ras
    if (hbmRasThread_ != nullptr) {
        return RT_ERROR_NONE;
    }

    void* const reportRas = ValueToPtr(THREAD_REPORTRAS);
    constexpr const char_t* threadName = "REPORT_RAS";
    hbmRasThread_.reset(OsalFactory::CreateThread(threadName, &ras_, reportRas));
    COND_RETURN_AND_MSG_OUTER(
        hbmRasThread_ == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, OsalFactory::GetThreadObjectSize(),
        "new");
    hbmRasThreadRunFlag_ = true;
    const int32_t error = hbmRasThread_->Start();
    if (error != EN_OK) {
        hbmRasThreadRunFlag_ = false;
        hbmRasThread_.reset(nullptr);
        RT_LOG_INNER_MSG(RT_LOG_ERROR, "CreateReportRasThread failed, hbmRasThread start failed. error=%d.", error);
        return RT_ERROR_MEMORY_ALLOCATION;
    }
    RT_LOG(RT_LOG_EVENT, "Start report ras thread success!");
    return RT_ERROR_NONE;
}

void Runtime::DestroyReportRasThread(void)
{
    const std::lock_guard<std::mutex> lk(hbmRasMtx_);
    if (hbmRasThread_ != nullptr) {
        hbmRasThreadRunFlag_ = false;
        hbmRasThread_->Join();
        RT_LOG(RT_LOG_EVENT, "Join report ras thread OK.");
        hbmRasThread_.reset(nullptr);
    }
}

void Runtime::ReportRasRun(void)
{
    if (!IS_SUPPORT_CHIP_FEATURE(GetChipType(), RtOptionalFeatureType::RT_FEATURE_DFX_REPORT_RAS)) {
        RT_LOG(RT_LOG_WARNING, "ChipType %d does not support RAS reporting.", static_cast<int32_t>(GetChipType()));
        return;
    }
    GlobalStateManager::GetInstance().IncBackgroundThreadCount(__func__);
    while (hbmRasThreadRunFlag_ && !isExiting_ && threadGuard_->GetMonitorStatus()) {
        GlobalStateManager::GetInstance().BackgroundThreadWaitIfLocked(__func__);
        if ((hbmRasProcFlag_ != HBM_RAS_END) && (hbmRasProcFlag_ != HBM_RAS_NOT_SUPPORT)) {
            ReportHBMRasProc();
        }
        if (pageFaultSupportFlag_) {
            ReportPageFaultProc();
        }
        ReportUBMemRasProc();
        std::this_thread::sleep_for(std::chrono::milliseconds(RAS_QUERY_INTERVAL));
    }
    GlobalStateManager::GetInstance().DecBackgroundThreadCount(__func__);
    RT_LOG(RT_LOG_EVENT, "Report ras thread exits normally!");
}

void Runtime::ProcHBMRas(const uint32_t devId)
{
    RT_LOG(RT_LOG_ERROR, "ProcHBMRas start, device_id=%u.", devId);

    DevDynInfoProcFunc func{};
    if ((GET_DEV_INFO_PROC_FUNC(GetChipType(), func) == RT_ERROR_NONE) && (func.devHitBlackListErrors != nullptr) &&
        func.devHitBlackListErrors(devId)) {
        return;
    }

    // wait next cycle, check cqe error
    rtDeviceStatus deviceStatus = RT_DEVICE_STATUS_NORMAL;
    rtError_t error = GetWatchDogDevStatus(devId, &deviceStatus);
    RT_LOG(RT_LOG_ERROR, "get WatchDogDevStatus, ret=%s.", DeviceStatusToString(deviceStatus).c_str());
    if (error == RT_ERROR_NONE && deviceStatus == RT_DEVICE_STATUS_NORMAL) {
        RtHbmRasInfo rasInfo = {};
        rasInfo.eventId = HBM_ECC_EVENT_ID;
        error = NpuDriver::GetRasSyscnt(devId, &rasInfo);
        COND_RETURN_VOID((error != RT_ERROR_NONE), "get syscnt fail, ret=%u.", error);
        constexpr uint64_t offset = 200U * 1000U;
        constexpr uint64_t freqUs = static_cast<uint64_t>(RT_CHIP_CLOUD_V2_TIMESTAMP_FREQ) / 1000U;
        uint64_t timeUs = rasInfo.sysCnt / freqUs;
        timeUs = (timeUs > offset) ? timeUs - offset : timeUs;
        SetRasInfo(devId, timeUs);
        // all context enter context fail mode
        ContextManage::SetGlobalFailureErr(devId, RT_ERROR_MEM_RAS_ERROR);
        ContextManage::DeviceSetFaultType(devId, DeviceFaultType::HBM_UCE_ERROR);
        RT_LOG(RT_LOG_ERROR, "get syscnt, device_id=%u, time us=%" PRIu64 ".", devId, timeUs);
        RT_LOG_CALL_MSG(
            ERR_MODULE_DRV, "HBM MULTI BIT ECC, Uncorrectable ECC, device_id=%u, event_id=0x%x, time us=%" PRIu64 ".",
            devId, HBM_ECC_EVENT_ID, timeUs);
    }
}

static const char_t* GetEventAssertDesc(const uint8_t assertion)
{
    struct AssertDesInfo {
        uint8_t assert;
        const char_t* name;
    };

    enum RtAssertType : uint8_t {
        EVENT_RESUME = 0U,
        EVENT_OCCUR = 1U,
        ONE_TIME_EVENT = 2U,
    };
    const AssertDesInfo assertDesc[] = {
        {EVENT_RESUME, "Event resume"}, {EVENT_OCCUR, "Event occur"}, {ONE_TIME_EVENT, "One time event"}};

    for (uint32_t i = 0U; i < sizeof(assertDesc) / sizeof(AssertDesInfo); i++) {
        if (assertDesc[i].assert == assertion) {
            return assertDesc[i].name;
        }
    }
    return "unknown";
}

void Runtime::ReportHBMRasProc(void)
{
    if (hbmRasProcFlag_ == HBM_RAS_WAIT_PROC) {
        for (uint32_t i = 0U; hbmRasThreadRunFlag_ && i < (RAS_QUERY_MAX_COUNT - 1U); i++) {
            Device* dev = GetDevice(rasInfo_.devId, 0U, false);
            if (dev != nullptr && !dev->IsDeviceRelease()) {
                if (dev->GetDeviceStatus() == RT_ERROR_DEVICE_TASK_ABORT) {
                    hbmRasProcFlag_ = HBM_RAS_WORKING;
                    RT_LOG(
                        RT_LOG_INFO, "device_id=%u is in the fast recovery phase and does not need to handle hbm ras.",
                        rasInfo_.devId);
                    break;
                }
                RT_LOG(RT_LOG_DEBUG, "wake up the recycle thread to receive cqe.");
                dev->WakeUpRecycleThread();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(RAS_QUERY_INTERVAL));
        }
        ProcHBMRas(rasInfo_.devId);
        hbmRasProcFlag_ = HBM_RAS_WORKING;
        return;
    }

    rtDmsEventFilter filter;
    filter.filterFlag =
        static_cast<uint64_t>(RT_DSM_EVENT_FILTER_FLAG_PID) | static_cast<uint64_t>(RT_DSM_EVENT_FILTER_FLAG_EVENT_ID);
    filter.eventId = HBM_ECC_NOTIFY_EVENT_ID;
    rtDmsFaultEvent dmsEvent;
    // read dmsEvent, if assertion, change flag to wait proc
    const rtError_t error = NpuDriver::ReadFaultEvent(-1, READ_FAULT_EVENT_TIMEOUT, &filter, &dmsEvent);
    if (error == RT_ERROR_DRV_NO_RESOURCES) {
        hbmRasProcFlag_ = HBM_RAS_END;
        RT_LOG(RT_LOG_EVENT, "read fault event drv no resources");
    } else if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
        hbmRasProcFlag_ = HBM_RAS_NOT_SUPPORT;
        RT_LOG(RT_LOG_EVENT, "Reading fault events is not supported");
    } else if (error == RT_ERROR_NONE && dmsEvent.eventId == HBM_ECC_NOTIFY_EVENT_ID) {
        RT_LOG(
            RT_LOG_ERROR, "get fault event, device_id=%u, assert=%u[%s], event_id=0x%x.", dmsEvent.deviceId,
            dmsEvent.assertion, GetEventAssertDesc(dmsEvent.assertion), dmsEvent.eventId);
        hbmRasProcFlag_ = HBM_RAS_WAIT_PROC;
        Device* dev = GetDevice(dmsEvent.deviceId, 0U);
        if (dev != nullptr) {
            dev->SetDeviceRas(true);
        }
        SetRasInfo(dmsEvent.deviceId, 0U);
    } else {
        // no op
    }
}

static void ProcUBMemNetworkException(const uint32_t devId, const rtDmsFaultEvent* faultEventInfo, uint32_t eventCount)
{
    static std::array<uint64_t, RT_MAX_DEV_NUM> lastReportTime = {};
    for (uint32_t faultIndex = 0U; faultIndex < eventCount; faultIndex++) {
        if ((faultEventInfo[faultIndex].eventId == UB_MEM_NETWORK_EXCEPTION_EVENT_ID) &&
            (faultEventInfo[faultIndex].alarmRaisedTime > lastReportTime[devId])) {
            lastReportTime[devId] = faultEventInfo[faultIndex].alarmRaisedTime;
            if (ContextManage::DeviceSetFaultTypeIfNoError(devId, DeviceFaultType::L3_PORT_ERROR)) {
                ContextManage::SetGlobalFailureErr(devId, RT_ERROR_L3_PORT_ERROR);
                RT_LOG(
                    RT_LOG_ERROR, "set fault type for ub mem, device id=%u, event id=0x%x.", devId,
                    faultEventInfo[faultIndex].eventId);
            }
            break;
        }
    }
}

void Runtime::ReportUBMemRasProc()
{
    std::vector<rtDmsFaultEvent> faultEventInfo(RAS_GET_MAX_NUM, rtDmsFaultEvent{});
    for (uint32_t devId = 0U; devId < RT_MAX_DEV_NUM; devId++) {
        Device* dev = GetDevice(devId, 0U, false);
        if (dev == nullptr || dev->IsDeviceRelease()) {
            continue;
        }
        uint32_t eventCount = 0U;
        const rtError_t error = GetDeviceFaultEvents(devId, &faultEventInfo[0U], eventCount, false);
        if (error != RT_ERROR_NONE) {
            continue;
        }
        ProcUBMemNetworkException(devId, &faultEventInfo[0U], eventCount);
    }
}

void Runtime::ReportPageFaultProc(void)
{
    mmTimeval time = {};
    (void)mmGetTimeOfDay(&time, nullptr);
    const uint64_t currentTime =
        (static_cast<uint64_t>(time.tv_sec) * RT_MS_PER_S) + (static_cast<uint64_t>(time.tv_usec) / RT_US_TO_MS);
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        auto& refObj = devices_[i];
        for (uint32_t j = 0U; j < tsNum_; j++) {
            if (refObj[j].GetRef() == 0ULL) {
                continue;
            }
            Device* const device = refObj[j].GetVal();
            if (device == nullptr) {
                continue;
            }
            uint32_t value = 0U;
            const rtError_t error = NpuDriver::GetPageFaultCount(device->Id_(), &value);
            if (error == RT_ERROR_FEATURE_NOT_SUPPORT) {
                pageFaultSupportFlag_ = false;
                RT_LOG(RT_LOG_EVENT, "pageFaultSupportFlag_=%d.", pageFaultSupportFlag_);
                return;
            } else if ((error == RT_ERROR_NONE) && (value != 0) && (device->GetPageFaultBaseCnt() == 0)) {
                device->SetPageFaultBaseCnt(value);
                device->SetPageFaultBaseTime(currentTime);
                continue;
            } else {
                // no op
            }
            COND_RETURN_VOID((error != RT_ERROR_NONE), "Get page fault count fail, ret=%u.", error);
            // value翻转异常场景
            if (value < device->GetPageFaultBaseCnt()) {
                device->SetPageFaultBaseCnt(value);
                device->SetPageFaultBaseTime(currentTime);
                continue;
            }
            const uint32_t pageFaultCnt = value - device->GetPageFaultBaseCnt();
            if (pageFaultCnt > PAGE_FAULT_CNT_THRESHOLD) {
                if ((currentTime - device->GetPageFaultBaseTime()) >= PAGE_FAULT_TIME_THRESHOLD) {
                    RT_LOG(
                        RT_LOG_ERROR,
                        "Page fault count exceeds the limit, drv devId=%u, current page fault count=%u, threshold=%u.",
                        device->Id_(), pageFaultCnt, PAGE_FAULT_CNT_THRESHOLD);
                    ProcPageFault(device, pageFaultCnt);
                }
            }
        }
    }
}

// 仅限于pagefault上报
void Runtime::ProcPageFault(Device* const device, const uint32_t value)
{
    const uint32_t devId = device->Id_();
    rtDeviceStatus deviceStatus = RT_DEVICE_STATUS_NORMAL;
    const rtError_t error = GetWatchDogDevStatus(devId, &deviceStatus);
    RT_LOG(
        RT_LOG_ERROR, "ProcPageFault start, drv devId=%u, get WatchDogDevStatus, ret=%s.", devId,
        DeviceStatusToString(deviceStatus).c_str());
    if (error == RT_ERROR_NONE && deviceStatus == RT_DEVICE_STATUS_NORMAL) {
        device->SetDevicePageFault(true);
        RT_LOG(RT_LOG_ERROR, "PageFault occurred, drv devId=%u, current page fault count=%u.", devId, value);
    }
    pageFaultSupportFlag_ = false;
}

rtError_t Runtime::SaveModelAllDataToHost(void)
{
    rtError_t ret = RT_ERROR_NONE;
    Runtime* const rt = Runtime::Instance();
    Driver* devDrv = rt->driverFactory_.GetDriver(NPU_DRIVER);
    for (const auto& node : moduleBackupList_) {
        auto tempDrv = (node->drv == nullptr ? devDrv : node->drv);
        RT_LOG(
            RT_LOG_DEBUG, "device_id=%u, backup devAddr=0x%llx len=%" PRIu64, node->devId, node->devAddr,
            node->memSize);
        ret = tempDrv->MemCopySync(
            static_cast<void*>(node->hostAddr), node->memSize, node->devAddr, node->memSize, RT_MEMCPY_DEVICE_TO_HOST);
        if (ret != RT_ERROR_NONE) {
            RT_LOG(
                RT_LOG_ERROR, "MemCopySync fail! src=0x%llx, dst=0x%llx, len=%luB.", node->devAddr, node->hostAddr,
                node->memSize);
            DeleteModuleBackupPoint();
            break;
        }
    }
    return ret;
}

rtError_t Runtime::SaveModuleAicpuInfo(const Module* const module, const uint32_t devId, Driver* curDrv)
{
    void* soNameBase = nullptr;
    void* kernelNameBase = nullptr;
    uint32_t soNameSize = 0U;
    uint32_t kenelNameSize = 0U;
    rtError_t ret = RT_ERROR_NONE;

    module->GetAicpuLoadInfo(&soNameBase, &soNameSize, &kernelNameBase, &kenelNameSize);

    // back aicpu so name
    std::unique_ptr<ModuleMemInfo> soNameMemInfo(
        std::make_unique<ModuleMemInfo>(devId, soNameSize, soNameBase, curDrv, false));
    COND_PROC(soNameMemInfo == nullptr, ret = RT_ERROR_MEMORY_ALLOCATION);
    COND_RETURN_AND_MSG_OUTER(
        soNameMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
    COND_PROC(soNameBase != nullptr, moduleBackupList_.push_back(std::move(soNameMemInfo)));

    // backup aicpu kernel info
    std::unique_ptr<ModuleMemInfo> kernelNameMemInfo(
        std::make_unique<ModuleMemInfo>(devId, kenelNameSize, kernelNameBase, curDrv, false));
    COND_PROC(kernelNameMemInfo == nullptr, ret = RT_ERROR_MEMORY_ALLOCATION);
    COND_RETURN_AND_MSG_OUTER(
        kernelNameMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
    COND_PROC(kernelNameBase != nullptr, moduleBackupList_.push_back(std::move(kernelNameMemInfo)));

    return ret;
}

rtError_t Runtime::SaveModuleDataInfoToList(Program* prog)
{
    bool readonly = prog->IsReadOnly();
    for (uint32_t i = 0U; i < RT_MAX_DEV_NUM; i++) {
        if (prog->GetBinAlignBaseAddr(i) != nullptr) {
            // save program load addr
            std::unique_ptr<ModuleMemInfo> progMemInfo(
                std::make_unique<ModuleMemInfo>(i, prog->LoadSize(), prog->GetBinAlignBaseAddr(i), nullptr, readonly));
            COND_RETURN_AND_MSG_OUTER(
                progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
            moduleBackupList_.push_back(std::move(progMemInfo));
        }

        const std::map<std::string, void*>& soNameDevAddrMap = prog->GetSoNameDevAddrMap(i);
        for (const auto& iter : soNameDevAddrMap) {
            const std::string& soName = iter.first;
            void* soNameDevAddr = iter.second;
            if (soNameDevAddr != nullptr) {
                std::unique_ptr<ModuleMemInfo> progMemInfo(
                    std::make_unique<ModuleMemInfo>(i, soName.size() + 1U, soNameDevAddr, nullptr, false));
                COND_RETURN_AND_MSG_OUTER(
                    progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo),
                    "new");
                moduleBackupList_.push_back(std::move(progMemInfo));
                RT_LOG(
                    RT_LOG_INFO, "prog id=%u, soName=%s, soNameDevAddr=%p", prog->Id_(), soName.c_str(), soNameDevAddr);
            }
        }

        const std::map<std::string, void*>& funcNameDevAddrMap = prog->GetFuncNameDevAddrMap(i);
        for (const auto& iter : funcNameDevAddrMap) {
            const std::string& funcName = iter.first;
            void* funcNameDevAddr = iter.second;
            if (funcNameDevAddr != nullptr) {
                std::unique_ptr<ModuleMemInfo> progMemInfo(
                    std::make_unique<ModuleMemInfo>(i, funcName.size() + 1, funcNameDevAddr, nullptr, false));
                COND_RETURN_AND_MSG_OUTER(
                    progMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo),
                    "new");
                moduleBackupList_.push_back(std::move(progMemInfo));
                RT_LOG(
                    RT_LOG_INFO, "prog id=%u, funcName=%s, funcNameDevAddr=%p", prog->Id_(), funcName.c_str(),
                    funcNameDevAddr);
            }
        }
    }

    for (const auto iter : prog->GetCtxMap()) {
        COND_PROC(iter.first == nullptr, break);

        Context* const dereferenceCtx = iter.second;
        Module* const module = dereferenceCtx->GetModuleWithoutCreate(prog);
        COND_PROC(module == nullptr, break);

        Driver* curDrv = dereferenceCtx->Device_()->Driver_();
        const uint32_t devId = dereferenceCtx->Device_()->Id_();
        const void* devAddr = module->GetBaseAddr();
        uint32_t memSize = module->GetBaseAddrSize();
        // The address in the module may be the same as that in the prog.
        std::unique_ptr<ModuleMemInfo> kernelMemInfo(
            std::make_unique<ModuleMemInfo>(devId, memSize, devAddr, curDrv, readonly));
        COND_RETURN_AND_MSG_OUTER(
            kernelMemInfo == nullptr, RT_ERROR_MEMORY_ALLOCATION, ErrorCode::EE1013, sizeof(ModuleMemInfo), "new");
        COND_PROC(
            (prog->GetBinAlignBaseAddr(devId) != devAddr && prog->LoadSize() != memSize),
            moduleBackupList_.push_back(std::move(kernelMemInfo)));

        rtError_t ret = SaveModuleAicpuInfo(module, devId, curDrv);
        COND_PROC(ret != RT_ERROR_NONE, return ret);
    }

    return RT_ERROR_NONE;
}

rtError_t Runtime::SaveModule(void)
{
    rtError_t ret = RT_ERROR_NONE;
    Runtime* const rt = Runtime::Instance();
    ObjAllocator<RefObject<Program*>>* programAllocator = rt->GetProgramAllocator();
    NULL_PTR_RETURN_MSG(programAllocator, RT_ERROR_PROGRAM_BASE);

    COND_PROC(!moduleBackupList_.empty(), DeleteModuleBackupPoint());

    RefObject<Program*>** progPool = programAllocator->GetObjAllocatorPool();
    NULL_PTR_RETURN_MSG(progPool, RT_ERROR_PROGRAM_BASE);

    std::mutex* progMtx = programAllocator->GetObjAllocatorMutex();
    NULL_PTR_RETURN_MSG(progMtx, RT_ERROR_PROGRAM_BASE);

    const uint32_t poolNum = Runtime::maxProgramNum_ / DEFAULT_PROGRAM_NUMBER;

    for (uint32_t i = 0; i < poolNum; i++) {
        COND_PROC(progPool[i] == nullptr, continue);

        std::function<void()> const errRecycle = [ret, this]() {
            if (ret != RT_ERROR_NONE) {
                this->moduleBackupList_.clear();
            }
        };
        ScopeGuard tskErrRecycle(errRecycle);
        const std::lock_guard<std::mutex> lk(progMtx[i]);

        const uint32_t baseId = programAllocator->AccumulatePoolCount(i);
        for (uint32_t index = baseId; index < baseId + DEFAULT_PROGRAM_NUMBER; index++) {
            RefObject<Program*>* const refObj = programAllocator->GetDataToItemApplied(index);
            COND_PROC(refObj == nullptr, continue);

            const uint64_t refObjValue = refObj->GetRef();
            COND_PROC(refObjValue == 0, continue);

            Program* prog = refObj->GetVal(false);
            COND_PROC(prog == nullptr, continue);

            RT_LOG(RT_LOG_DEBUG, "prog ctx cnt=%u, prog id=%u", prog->GetCtxMap().size(), prog->Id_());
            ret = SaveModuleDataInfoToList(prog);
            COND_PROC(ret != RT_ERROR_NONE, return ret);
        }
    }

    ret = SaveModelAllDataToHost();
    return ret;
}

rtError_t Runtime::RestoreModule(void) const
{
    rtError_t ret = RT_ERROR_NONE;
    RT_LOG(RT_LOG_DEBUG, "backup begin");
    for (const auto& node : moduleBackupList_) {
        void* devAddr = const_cast<void*>(node->devAddr);
        const uint32_t memSize = static_cast<uint32_t>(node->memSize);
        void* hostAddr = static_cast<void*>(node->hostAddr);
        Device* device = const_cast<Runtime*>(this)->GetDevice(node->devId, 0U);
        COND_PROC((device == nullptr), return RT_ERROR_DEVICE_NULL);
        rtError_t error;
        // 使用 GetPoolMemInfo 原子化查询，避免 TOCTOU 竞争
        PoolMemInfo poolInfo = device->GetKernelMemoryPool()->GetPoolMemInfo(devAddr);
        if (poolInfo.found) {
            error = Program::BinaryPoolMemCopySync(
                devAddr, static_cast<uint32_t>(memSize), hostAddr, device, node->readonly);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "BinaryPoolMemCopySync failed, device_id=%u, src=%p, dest=%p, len=%uB.",
                node->devId, hostAddr, devAddr, memSize);
        } else {
            const uint32_t adviseSize = static_cast<uint32_t>(node->memSize + INSTR_ALIGN_SIZE);
            error = Program::BinaryMemCopySync(
                devAddr, adviseSize, static_cast<uint32_t>(memSize), hostAddr, device, node->readonly);
            COND_RETURN_ERROR_MSG_INNER(
                error != RT_ERROR_NONE, error, "BinaryMemCopySync failed, device_id=%u, src=%p, dest=%p, len=%uB.",
                node->devId, hostAddr, devAddr, memSize);
        }

        RT_LOG(RT_LOG_DEBUG, "baseAddr=0x%llx, hostMem=0x%llx.", devAddr, hostAddr);
    }
    RT_LOG(RT_LOG_DEBUG, "backup work finish");
    return ret;
}

void Runtime::DeleteModuleBackupPoint(void)
{
    RT_LOG(RT_LOG_DEBUG, "Delete begin");
    moduleBackupList_.clear();
    RT_LOG(RT_LOG_DEBUG, "Delete finish");
}

} // namespace runtime
} // namespace cce
