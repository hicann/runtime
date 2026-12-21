/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <stdarg.h>
#include <queue>
#include "securec.h"
#include "driver/ascend_hal.h"
#include "driver/ascend_inpackage_hal.h"
#include "hwts.hpp"
#include "stars.hpp"
#include "base.hpp"
#include "pool.hpp"
#include "runtime.hpp"
#include "device.hpp"
#include "gtest/gtest.h"
#include "cmodel_driver.h"
#include "profiling/prof_api.h"
#include "task.hpp"
#include "rt_utest_encap.h"
#include "rt_utest_stub.h"
#include "task_info.hpp"
#include "stars_base.hpp"
#include "../../../rt_utest_config_define.hpp"
#include "task_info_base.hpp"
#include "cq_adapter.hpp"
#include "maintenance_task.h"

#if defined(__cplusplus)
extern "C" {
#endif

#define MAX_DEVICE_NUM 2
#define MAX_LOG_BUF_SIZE 2048
#define MAX_EVENT_NUM 1024
#define MAX_SQCQ_NUM 2048
#define STUB_TS_GRP_NUM 5
using namespace cce::runtime;

static bool IsReportWaitStopped(const uint32_t devId)
{
    Runtime* const rt = Runtime::runtime_;
    if (rt == nullptr) {
        return false;
    }
    if (rt->IsExiting()) {
        return true;
    }
    const Device* const dev = rt->GetDevice(devId, 0U, false);
    return (dev != nullptr) && dev->IsDeviceRelease();
}

static Bitmap g_eventIdBitmap(MAX_EVENT_NUM);
static Bitmap g_streamIdBitmap(992);
static Bitmap g_taskIdBitmap(32760);
static Bitmap g_sqcqIdBitmap(MAX_SQCQ_NUM);
static constexpr uint32_t INVALID_TASK_ID = 0xffffU;

struct SqCqStubInfo {
    bool valid;
    drvSqCqType_t type;
    int sqHead;        // stars record, recycle pos
    int sqTail;        // stars record, send pos
    uint32_t sqId;
    uint32_t streamId; // user define
    uint32_t cqId;
    uint32_t taskId;   // task: need respond the CQE, will be reclaimed immediately
};

std::mutex g_sqCqInfoMutex;
SqCqStubInfo g_sqCqInfo[MAX_DEVICE_NUM][MAX_SQCQ_NUM] = {0};

std::mutex g_logicCqReportMutex;
std::queue<rtLogicCqReport_t> g_logicCqReport[MAX_DEVICE_NUM][MAX_SQCQ_NUM]; // One cqe at a time

DVresult drvMemSmmuQuery(DVdevice device, UINT32* SSID) { return DRV_ERROR_NONE; }

drvError_t halGetAPIVersion(int* halAPIVersion)
{
    *halAPIVersion = __HAL_API_VERSION;
    return DRV_ERROR_NONE;
}

drvError_t drvMemAllocL2buffAddr(DVdevice device, void** l2buff, UINT64* pte) { return DRV_ERROR_NONE; }

drvError_t drvMemReleaseL2buffAddr(DVdevice device, void* l2buff) { return DRV_ERROR_NONE; }

drvError_t drvDeviceOpen(void** device, uint32_t deviceId) { return DRV_ERROR_NONE; }

drvError_t drvDeviceClose(uint32_t devId) { return DRV_ERROR_NONE; }

drvError_t drvDevicePowerUp(uint32_t devId) { return DRV_ERROR_NONE; }

drvError_t drvDevicePowerDown(uint32_t devId) { return DRV_ERROR_NONE; }

drvError_t drvDeviceReboot(uint32_t devId) { return DRV_ERROR_NONE; }

drvError_t drvGetDevNum(uint32_t* count)
{
    *count = MAX_DEVICE_NUM;
    return DRV_ERROR_NONE;
}

drvError_t drvGetDevIDs(uint32_t* devices, uint32_t len) { return DRV_ERROR_NONE; }

drvError_t halGetDeviceSplitMode(unsigned int dev_id, unsigned int* split_mode) { return DRV_ERROR_NONE; }

int32_t faultEventFlag = 0;
drvError_t halGetFaultEvent(
    uint32_t devId, struct halEventFilter* filter, struct halFaultEventInfo* eventInfo, uint32_t len,
    uint32_t* eventCount)
{
    if (faultEventFlag == 1) {
        return DRV_ERROR_NONE;
    }
    if (faultEventFlag == 2) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    if (faultEventFlag == 3) {
        return DRV_ERROR_RESOURCE_OCCUPIED;
    }
    *eventCount = 1;
    eventInfo[0].event_id = 0x80CD8008;
    return DRV_ERROR_NONE;
}

drvError_t halGetDeviceInfoByBuff(uint32_t devId, int32_t moduleType, int32_t infoType, void* buf, int32_t* size)
{
    if (infoType == INFO_TYPE_PCIE_ID_INFO) {
        if (buf != nullptr) {
            HAL_PCIE_INFO* pcieInfo = static_cast<HAL_PCIE_INFO*>(buf);
            pcieInfo->domain = 0x0000U;
            pcieInfo->bus = 0x3dU;
            pcieInfo->device = 0x00U;
            pcieInfo->function = 0x0U;
        }
        return DRV_ERROR_NONE;
    }
    if (infoType == 13U) {
        return DRV_ERROR_NONE;
    }
    rtMemUceInfo* memUceInfo = (rtMemUceInfo*)buf;
    const int addrCount = 2;
    memUceInfo->devid = 0;
    memUceInfo->count = 2;
    for (int i = 0; i < addrCount; i++) {
        memUceInfo->repairAddr[i].ptr = 0x10U + i;
        memUceInfo->repairAddr[i].len = 8;
    }

    return DRV_ERROR_NONE;
}

drvError_t halSetDeviceInfoByBuff(uint32_t devId, int32_t moduleType, int32_t infoType, void* buf, int32_t size)
{
    return DRV_ERROR_NONE;
}

drvError_t halRepairFault(uint32_t devid, halRepairFaultInfo* info)
{
    (void)devid;
    (void)info;
    return DRV_ERROR_NONE;
}

int64_t g_device_driver_version_stub = 1;
int64_t g_device_driver_aicore_stub = 24;
int64_t g_device_driver_vector_core_stub = 48;
int64_t g_device_driver_chassis_id_stub = 0xABCD;
// UT error injection switch: when set to a non-zero infoType, halGetDeviceInfo returns DRV_ERROR_NOT_SUPPORT
// for that infoType; 0 means no injection.
int32_t g_hal_device_info_not_support_info_type_stub = 0;

void halSetDeviceInfoEncap(int32_t moduleType, int32_t infoType, int64_t value)
{
    if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_VERSION) {
        g_device_driver_version_stub = value;
    }
}

drvError_t halGetDeviceInfo(uint32_t devId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if ((g_hal_device_info_not_support_info_type_stub != 0) &&
        (infoType == g_hal_device_info_not_support_info_type_stub)) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    if (value) {
        if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_VERSION) {
            *value = PLATFORMCONFIG_CLOUD_V2_910B1;
            printf(
                "\r\n halGetDeviceInfo:: moduleType = %d, infoType = %d, version value = %d", moduleType, infoType,
                PLATFORMCONFIG_CLOUD_V2_910B1);
        } else if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_CORE_NUM) {
            *value = g_device_driver_version_stub;
            printf(
                "\r\n halGetDeviceInfo:: moduleType = %d, infoType = %d, g_device_driver_version_stub = %d", moduleType,
                infoType, g_device_driver_version_stub);
        } else if (moduleType == MODULE_TYPE_AICORE && infoType == INFO_TYPE_CORE_NUM) {
            *value = g_device_driver_aicore_stub;
            printf(
                "\r\n halGetDeviceInfo:: moduleType = %d, infoType = %d, g_device_driver_version_stub = %d", moduleType,
                infoType, g_device_driver_aicore_stub);
        } else if (moduleType == MODULE_TYPE_VECTOR_CORE && infoType == INFO_TYPE_CORE_NUM) {
            *value = g_device_driver_vector_core_stub;
            printf(
                "\r\n halGetDeviceInfo:: moduleType = %d, infoType = %d, g_device_driver_version_stub = %d", moduleType,
                infoType, g_device_driver_vector_core_stub);
        } else if (moduleType == MODULE_TYPE_SYSTEM && infoType == INFO_TYPE_CHASSIS_ID) {
            *value = g_device_driver_chassis_id_stub;
        } else {
            *value = 0;
        }
    }
    return DRV_ERROR_NONE;
}

drvError_t halTsdrvCtl(uint32_t devId, int type, void* param, size_t paramSize, void* out, size_t* outSize)
{
    return DRV_ERROR_NONE;
}

drvError_t halGetPhyDeviceInfo(uint32_t phyId, int32_t moduleType, int32_t infoType, int64_t* value)
{
    if (value) {
        if (moduleType == MODULE_TYPE_SYSTEM && infoType == PHY_INFO_TYPE_MASTER_ID) {
            *value = 1;
        } else {
            *value = 0;
        }
    }
    return DRV_ERROR_NONE;
}

volatile int32_t mallocbuff[100 * 1024 * 1024] = {0};
volatile int32_t hugemallocbuff[1024 * 1024] = {0};
volatile int32_t sendCount[MAX_DEVICE_NUM] = {0};
volatile int32_t recvCount[MAX_DEVICE_NUM] = {0};
rtTaskReport_t g_report[MAX_DEVICE_NUM][2][MAX_REPORT_COUNT]; // pingpong
int32_t g_reportCount[MAX_DEVICE_NUM][2] = {0};
rtCommand_t g_command[MAX_DEVICE_NUM];
uint64_t g_timeStamp[MAX_DEVICE_NUM] = {0};
volatile int32_t sqSendCount[MAX_DEVICE_NUM] = {0};
volatile int32_t cqRecvCount[MAX_DEVICE_NUM] = {0};
volatile int32_t cqSendCount[MAX_DEVICE_NUM] = {0};
rtHostFuncCqReport_t g_CqReportMsg[MAX_DEVICE_NUM];
rtHostFuncSqCommand_t g_SqSendMsg[MAX_DEVICE_NUM];

rtLogicReport_t logicReport;
rtLogicCqReport_t logicCqReport;
rtShmQuery_t vCqShmInfo[1024] = {0};
std::map<uint32_t, uint32_t> logicCqStreamId;
std::mutex logicMutex;

drvError_t halSqMemGet(uint32_t devId, struct halSqMemGetInput* sqMemGetInput, struct halSqMemGetOutput* sqMemGetOutput)
{
    memset_s(&g_command[devId], sizeof(rtTaskReport_t), 0, sizeof(rtTaskReport_t));
    sqMemGetOutput->cmdPtr = (void*)&g_command[devId];
    sqMemGetOutput->cmdCount = 1;
    return DRV_ERROR_NONE;
}

drvError_t halSqMsgSend(uint32_t devId, struct halSqMsgInfo* info)
{
    if (devId >= MAX_DEVICE_NUM) {
        return DRV_ERROR_NONE;
    }
    while (__atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE) !=
           __atomic_load_n(&recvCount[devId], __ATOMIC_ACQUIRE)) {
        if (__atomic_load_n(&recvCount[devId], __ATOMIC_ACQUIRE) >
            __atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE)) {
            // recvCount never passes sendCount in this protocol; the only source is
            // StubClearHalSqSendAndRecvCnt racing this loop at a test boundary. Rebalance
            // instead of waiting on a report nobody will ever consume.
            __atomic_store_n(&recvCount[devId], __atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
            break;
        }
    }
    // std::cout<<"halSqMsgSend"<<""<<sendCount[devId]<<";"<<""<<recvCount[devId]<<std::endl;

    rtCommand_t* cmd = &g_command[devId];
    int32_t pingpong = __atomic_load_n(&sendCount[devId], __ATOMIC_RELAXED) % 2;
    rtTaskReport_t* report;
    rtHostFuncCqReport_t* cbReport;
    uint64_t ts;
    uint32_t reportCount = info->reportCount;
    switch (cmd->type) {
        case TS_TASK_TYPE_EVENT_RECORD:
            ts = g_timeStamp[devId]++;
            report = &g_report[devId][pingpong][0];
            report->streamID = cmd->streamID;
            report->taskID = cmd->taskID;
            report->packageType = RT_PACKAGE_TYPE_TASK_REPORT;
            report->payLoad = ts & 0xffffffffu;
            report->SOP = 1;
            report->MOP = 0;
            report->EOP = 0;
            report = &g_report[devId][pingpong][1];
            report->streamID = cmd->streamID;
            report->taskID = cmd->taskID;
            report->packageType = RT_PACKAGE_TYPE_TASK_REPORT;
            report->payLoad = ts >> 32;
            report->SOP = 0;
            report->MOP = 0;
            report->EOP = 1;
            reportCount = 2U;
            break;
        case TS_TASK_TYPE_HOSTFUNC_CALLBACK:
            cbReport = &g_CqReportMsg[devId];
            cbReport->phase = 1;
            cbReport->SOP = 1;
            cbReport->MOP = 0;
            cbReport->EOP = 1;
            cbReport->isBlock = cmd->u.hostFuncCBTask.isBlock;
            cbReport->streamId = cmd->streamID;
            cbReport->taskId = cmd->taskID;
            cbReport->sqId = 1;
            cbReport->sqHead = 1;
            cbReport->sequenceId = 1; /* for match */
            cbReport->hostFuncCbPtr = cmd->u.hostFuncCBTask.hostFuncCBPtr;
            cbReport->fnDataPtr = cmd->u.hostFuncCBTask.fnDataPtr;

            report = &g_report[devId][pingpong][0];
            report->streamID = cmd->streamID;
            report->taskID = cmd->taskID;
            report->payLoad = 0;
            report->SOP = 1;
            report->MOP = 0;
            report->EOP = 1;

            cqSendCount[devId]++;
            break;
        case TS_TASK_TYPE_MAINTENANCE:
            if (cmd->u.maintenanceTask.goal == MT_STREAM_DESTROY) {
                usleep(1000); // wait for send flip task, then recv cqe and delete stream.
            }
            // fall through
        default:
            report = &g_report[devId][pingpong][0];
            report->streamID = cmd->streamID;
            report->taskID = cmd->taskID;
            report->payLoad = 0;
            report->SOP = 1;
            report->MOP = 0;
            report->EOP = 1;
            // delete cmd;
            break;
    }
    if (reportCount > 2U) {
        reportCount = 2U;
    }
    __atomic_store_n(&g_reportCount[devId][pingpong], static_cast<int32_t>(reportCount), __ATOMIC_RELEASE);
    __atomic_fetch_add(&sendCount[devId], 1, __ATOMIC_RELEASE);

    if (Runtime::Instance()->GetDisableThread()) {
        __atomic_fetch_add(&recvCount[devId], 1, __ATOMIC_RELEASE);
        const rtChipType_t chip = Runtime::Instance()->GetChipType();
        const auto* const starsSqe = reinterpret_cast<const rtStarsSqe_t*>(cmd);
        const bool usesHwtsCommands = (chip == CHIP_DC) || (chip == CHIP_CLOUD);
        const uint32_t streamId = usesHwtsCommands ? cmd->streamID : starsSqe->phSqe.rt_streamID;
        const uint16_t taskId = usesHwtsCommands ? cmd->taskID : starsSqe->phSqe.task_id;
        if (streamId < sizeof(vCqShmInfo) / sizeof(vCqShmInfo[0])) {
            vCqShmInfo[streamId].taskId = taskId;
            vCqShmInfo[streamId].valid = 0x5A5A5A5A;
        } else {
            printf("halSqMsgSend: illegal stream_id=%u, chip_type=%u", streamId, static_cast<uint32_t>(chip));
        }
    }

    return DRV_ERROR_NONE;
}

drvError_t halCqReportIrqWait(uint32_t devId, struct halReportInfoInput* in, struct halReportInfoOutput* out)
{
    return DRV_ERROR_NONE;
}

drvError_t halCqReportGet(uint32_t devId, struct halReportGetInput* in, struct halReportGetOutput* out)
{
    if (in->type == DRV_LOGIC_TYPE) {
        std::lock_guard<std::mutex> lock(logicMutex);
        uint32_t streamId = logicCqStreamId[in->cqId];
        if (streamId == MAX_UINT32_NUM) {
            logicReport.logicCqType = LOGIC_RPT_TERMINAL;
        } else {
            logicReport.phase = 1;
            logicReport.SOP = 1;
            logicReport.MOP = 1;
            logicReport.EOP = 1;
            logicReport.logicCqId = 0;
            logicReport.streamId = streamId;
            logicReport.taskId = vCqShmInfo[streamId].taskId;
            logicReport.logicCqType = LOGIC_RPT_SUCCESS;
            logicReport.reserved0 = 0;
            logicReport.errorCode = 0;
            logicReport.payLoad = 0;
        }

        out->reportPtr = &logicReport;
        out->count = 1;
        return DRV_ERROR_NONE;
    }

    while ((
        __atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE) == __atomic_load_n(&recvCount[devId], __ATOMIC_ACQUIRE))) {
        if (IsReportWaitStopped(devId)) {
            out->reportPtr = nullptr;
            out->count = 0;
            return DRV_ERROR_NONE;
        }
    }
    // RT_LOG(RT_LOG_INFO, "zyx drvReportGet reportPtr %u,%u,%u,%u",
    // sendCount[devId],recvCount[devId],cqSendCount[devId],sqSendCount[devId]);
    // std::cout<<"halCqReportGet"<<""<<sendCount[devId]<<";"<<""<<recvCount[devId]<<std::endl;

    if (__atomic_load_n(&recvCount[devId], __ATOMIC_ACQUIRE) > __atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE)) {
        // Corrupted counters (see halSqMsgSend): drop the phantom reports so the
        // protocol rebalances instead of consuming garbage forever.
        __atomic_store_n(&recvCount[devId], __atomic_load_n(&sendCount[devId], __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
        out->reportPtr = nullptr;
        out->count = 0;
        return DRV_ERROR_NONE;
    }

    int32_t pingpong = __atomic_load_n(&recvCount[devId], __ATOMIC_RELAXED) % 2;
    out->reportPtr = &g_report[devId][pingpong];
    // RT_LOG(RT_LOG_INFO, "zyx drvReportGet reportPtr %p", &g_report[devId][pingpong]);
    out->count = __atomic_load_n(&g_reportCount[devId][pingpong], __ATOMIC_ACQUIRE);
    // RT_LOG(RT_LOG_INFO, "zyx drvReportGet count %p", g_reportCount[devId][pingpong]);
    __atomic_fetch_add(&recvCount[devId], 1, __ATOMIC_RELEASE);
    return DRV_ERROR_NONE;
}

drvError_t halSqCqAllocate(uint32_t devId, struct halSqCqInputInfo* in, struct halSqCqOutputInfo* out)
{
    if (devId >= MAX_DEVICE_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid devId:%u", devId);
        return DRV_ERROR_INVALID_VALUE;
    }
    if (in->type == DRV_SHM_TYPE) {
        const rtChipType_t chip = Runtime::Instance()->GetChipType();
        if ((chip != CHIP_DC) && (chip != CHIP_CLOUD)) {
            return DRV_ERROR_INVALID_VALUE;
        }
    }
    int32_t sqCqId = g_sqcqIdBitmap.AllocId();
    if ((in->type == DRV_SHM_TYPE) && (sqCqId < 0)) {
        return DRV_ERROR_NO_RESOURCES;
    }
    if ((in->flag & TSDRV_FLAG_SPECIFIED_SQ_ID) == TSDRV_FLAG_SPECIFIED_SQ_ID) {
        out->sqId = in->sqId;
    } else {
        out->sqId = sqCqId;
    }
    if ((in->flag & TSDRV_FLAG_SPECIFIED_CQ_ID) == TSDRV_FLAG_SPECIFIED_CQ_ID) {
        out->cqId = in->cqId;
    } else {
        out->cqId = sqCqId;
    }
    drvSqCqType_t type = in->type;
    switch (type) {
        case DRV_SHM_TYPE: {
            out->queueVAddr = reinterpret_cast<uintptr_t>(vCqShmInfo);
            break;
        }
        case DRV_NORMAL_TYPE: {
            uint32_t streamId = in->info[0];
            std::lock_guard<std::mutex> lock(g_sqCqInfoMutex);
            {
                std::lock_guard<std::mutex> cqLock(g_logicCqReportMutex);
                std::queue<rtLogicCqReport_t> tmp;
                tmp.swap(g_logicCqReport[devId][out->cqId]);
            }
            g_sqCqInfo[devId][out->sqId].streamId = streamId;
            g_sqCqInfo[devId][out->sqId].cqId = out->cqId;
            g_sqCqInfo[devId][out->sqId].sqId = out->sqId;
            g_sqCqInfo[devId][out->sqId].type = type;
            g_sqCqInfo[devId][out->sqId].taskId = 0xffff;
            g_sqCqInfo[devId][out->sqId].valid = true;
            break;
        }
        case DRV_LOGIC_TYPE: {
            {
                std::lock_guard<std::mutex> lock(logicMutex);
                uint32_t streamId = in->info[0];
                logicCqStreamId[out->cqId] = in->info[0];
            }
            std::lock_guard<std::mutex> lock1(g_logicCqReportMutex);
            std::queue<rtLogicCqReport_t> tmp;
            tmp.swap(g_logicCqReport[devId][out->cqId]);
            break;
        }
        default:
            RT_LOG(RT_LOG_ERROR, "Unsupported type:%d, Please add", static_cast<int32_t>(type));
            break;
    }
    return DRV_ERROR_NONE;
}

drvError_t halSqCqFree(uint32_t devId, struct halSqCqFreeInfo* in)
{
    uint32_t sqId = in->sqId;
    uint32_t cqId = in->cqId;
    if (devId >= MAX_DEVICE_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid devId:%u", devId);
        return DRV_ERROR_INVALID_VALUE;
    }
    if ((in->type == DRV_NORMAL_TYPE) && (sqId >= MAX_SQCQ_NUM)) {
        RT_LOG(RT_LOG_ERROR, "Invalid sqId:%u", sqId);
        return DRV_ERROR_INVALID_VALUE;
    }
    if ((in->type == DRV_LOGIC_TYPE) && (cqId >= MAX_SQCQ_NUM)) {
        RT_LOG(RT_LOG_ERROR, "Invalid cqId:%u", cqId);
        return DRV_ERROR_INVALID_VALUE;
    }
    drvSqCqType_t type = in->type;
    switch (type) {
        case DRV_SHM_TYPE: {
            g_sqcqIdBitmap.FreeId(in->sqId);
            break;
        }
        case DRV_NORMAL_TYPE: {
            std::lock_guard<std::mutex> lock(g_sqCqInfoMutex);
            g_sqcqIdBitmap.FreeId(in->sqId);
            g_sqCqInfo[devId][sqId].valid = false;
            g_sqCqInfo[devId][sqId].streamId = 0;
            g_sqCqInfo[devId][sqId].sqHead = 0;
            g_sqCqInfo[devId][sqId].sqTail = 0;
            g_sqCqInfo[devId][sqId].taskId = 0xffff;
            g_sqCqInfo[devId][sqId].cqId = 0xffffffff;
            g_sqCqInfo[devId][sqId].sqId = 0xffffffff;
            break;
        }
        case DRV_LOGIC_TYPE: {
            {
                std::lock_guard<std::mutex> lock(logicMutex);
                logicCqStreamId.erase(cqId);
            }
            g_sqcqIdBitmap.FreeId(cqId);
            std::lock_guard<std::mutex> lock1(g_logicCqReportMutex);
            std::queue<rtLogicCqReport_t> tmp;
            tmp.swap(g_logicCqReport[devId][cqId]);
            break;
        }
        default:
            RT_LOG(RT_LOG_ERROR, "Unsupported type:%d, Please add", static_cast<int32_t>(type));
            break;
    }
    return DRV_ERROR_NONE;
}

drvError_t halReportRelease(uint32_t devId, struct halReportReleaseInfo* info) { return DRV_ERROR_NONE; }

drvError_t drvMemAlloc(void** dptr, uint64_t size, drvMemType_t type, int32_t nodeId)
{
    *dptr = (void*)&mallocbuff[0];
    return DRV_ERROR_NONE;
}

drvError_t drvMemFree(void* dptr, int32_t deviceId) { return DRV_ERROR_NONE; }

drvError_t halMemAlloc(void** pp, UINT64 size, UINT64 flag)
{
    *pp = (void*)malloc(size);
    return DRV_ERROR_NONE;
}

drvError_t halSetMemSharing(struct drvMemSharingPara* para) { return DRV_ERROR_NONE; }

drvError_t halMemAdvise(DVdeviceptr ptr, size_t count, unsigned int advise, DVdevice device) { return DRV_ERROR_NONE; }

drvError_t halMemManagedAdvise(DVdeviceptr ptr, size_t size, uint32_t advise, struct drv_uvm_location location)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemManagedRangeGetAttributes(
    void** data, size_t* data_sizes, uint32_t* attributes, size_t attribute_num, DVdeviceptr ptr, size_t size)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemFree(void* pp)
{
    free(pp);
    return DRV_ERROR_NONE;
}

int halMbufSetDataLen(Mbuf* mbuf, uint64_t len) { return DRV_ERROR_NONE; }

int halMbufGetDataLen(Mbuf* mbuf, uint64_t* len) { return DRV_ERROR_NONE; }

drvError_t halMemGetInfo(DVdevice device, unsigned int type, struct MemInfo* info) { return DRV_ERROR_NONE; }

DVresult halMemGetInfoEx(DVdevice device, unsigned int type, struct MemInfo* info) { return DRV_ERROR_NONE; }

DVresult drvMemAllocForDvppManaged(DVdeviceptr* pp, size_t bytesize, DVdevice device, DVmem_advise advise)
{
    *pp = (DVdeviceptr)(void*)&mallocbuff[0];
    return DRV_ERROR_NONE;
}

drvError_t StubHalSqTaskSendNormalType(uint32_t devId, struct halTaskSendInfo* info)
{
    uint32_t sqId = info->sqId;
    if ((devId >= MAX_DEVICE_NUM)) {
        RT_LOG(RT_LOG_ERROR, "Invalid devId:%u", devId);
        return DRV_ERROR_INVALID_VALUE;
    }
    if (sqId >= MAX_SQCQ_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid sqId:%u", sqId);
        return DRV_ERROR_INVALID_VALUE;
    }
    uint32_t sqe_num = info->sqe_num;
    std::lock_guard<std::mutex> lock(g_sqCqInfoMutex);
    // 1: submit a new task. update tail
    uint32_t tail = g_sqCqInfo[devId][sqId].sqTail + sqe_num;
    g_sqCqInfo[devId][sqId].sqTail = (tail % MAX_SQCQ_NUM);
    // 2: Simulate stars,  finish the task now. update head
    uint32_t head = g_sqCqInfo[devId][sqId].sqHead + sqe_num;
    g_sqCqInfo[devId][sqId].sqHead = (head % MAX_SQCQ_NUM);
    rtStarsSqe_t* sqe = (rtStarsSqe_t*)(info->sqe_addr);
    const uint32_t cqId = g_sqCqInfo[devId][sqId].cqId;
    std::lock_guard<std::mutex> lock1(g_logicCqReportMutex);
    // A multi-SQE task can request its completion report on a trailing SQE.
    for (uint32_t i = 0U; i < sqe_num; ++i) {
        const auto& sqeHead = sqe[i].commonSqe.sqeHeader;
        if (sqeHead.wr_cqe == 0U) {
            continue;
        }
        const uint32_t streamId = sqeHead.rt_stream_id & 0x7FFFU;
        const uint32_t taskId = sqeHead.task_id;
        g_sqCqInfo[devId][sqId].streamId = streamId;
        g_sqCqInfo[devId][sqId].taskId = taskId;
        rtLogicCqReport_t reportInfo = {};
        reportInfo.streamId = streamId;
        reportInfo.taskId = taskId;
        reportInfo.sqId = sqId;
        reportInfo.sqHead = (head - sqe_num + i + 1U) % MAX_SQCQ_NUM;
        reportInfo.sqeType = sqeHead.type;
        g_logicCqReport[devId][cqId].push(reportInfo);
    }

    return DRV_ERROR_NONE;
}

drvError_t StubNotifyRdmaStars(const halTaskSendInfo* info) __attribute__((weak));

drvError_t halSqTaskSend(uint32_t devId, struct halTaskSendInfo* info)
{
    if (StubNotifyRdmaStars != nullptr) {
        const drvError_t result = StubNotifyRdmaStars(info);
        if (result != DRV_ERROR_NONE) {
            return result;
        }
    }
    drvSqCqType_t type = info->type;
    switch (type) {
        case DRV_NORMAL_TYPE: {
            return StubHalSqTaskSendNormalType(devId, info);
        }
        default:
            RT_LOG(RT_LOG_ERROR, "Unsupported type:%d, Please add", static_cast<int32_t>(type));
            return DRV_ERROR_NONE;
    }
}

DVresult drvMemFreeDvppManaged(DVdeviceptr p) { return DRV_ERROR_NONE; }

drvError_t drvMemAllocHost(void** pp, size_t bytesize)
{
    *pp = (void*)&mallocbuff[0];
    return DRV_ERROR_NONE;
}

drvError_t drvMemFreeHost(void* p) { return DRV_ERROR_NONE; }

drvError_t drvModelMemcpy(
    void* dst, uint64_t destMax, const void* src, uint64_t size, drvMemcpyKind_t kind, int32_t deviceId)
{
    return DRV_ERROR_NONE;
}

drvError_t drvDriverStubInit(void) { return DRV_ERROR_NONE; }

extern "C" void StartTaskScheduler() {}

drvError_t drvMemAllocManaged(DVdeviceptr* pp, size_t bytesize)
{
    *pp = (uint64_t)&mallocbuff[0];
    return DRV_ERROR_NONE;
}

drvError_t drvMemFreeManaged(DVdeviceptr p) { return DRV_ERROR_NONE; }

drvError_t drvMemAddressTranslate(DVdeviceptr vptr, UINT64* pptr) { return DRV_ERROR_NONE; }

drvError_t drvMemcpy(DVdeviceptr dst, size_t DestMax, DVdeviceptr src, size_t ByteCount) { return DRV_ERROR_NONE; }

drvError_t drvGetRserverdMem(void** dst) { return DRV_ERROR_NONE; }

drvError_t halMemCpyAsync(DVdeviceptr dst, size_t DestMax, DVdeviceptr src, size_t ByteCount, uint64_t* CopyStatus)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemCpyAsyncWaitFinish(uint64_t CopyStatus) { return DRV_ERROR_NONE; }

drvError_t drvMemConvertAddrEx(DVdeviceptr pSrc, DVdeviceptr pDst, UINT32 len, UINT32 tsOrDrv, struct DMA_ADDR* dmaAddr)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemCpyAsyncEx(struct DMA_ADDR* dmaAddr) { return DRV_ERROR_NONE; }

drvError_t halMemCpyAsyncExWaitFinish(struct DMA_ADDR* dmaAddr) { return DRV_ERROR_NONE; }

drvError_t drvGetPlatformInfo(uint32_t* info)
{
    if (info) {
        *info = 1;
    }
    return DRV_ERROR_NONE;
}

drvError_t drvReportRelease(uint32_t devId, struct drvReportReleaseInfo* info) { return DRV_ERROR_NONE; }

drvError_t drvReportPollWait(uint32_t devId, struct drvReportInfo* info) { return DRV_ERROR_NONE; }

drvError_t drvReportIrqWait(uint32_t devId, struct drvReportInfo* info) { return DRV_ERROR_NONE; }

void drvDfxShowReport(uint32_t devId) { return; }

drvError_t drvAllocOperatorMem(void** dst, int32_t size) { return DRV_ERROR_NONE; }
drvError_t drvFreeOperatorMem(void** dst, int32_t size) { return DRV_ERROR_NONE; }

DVresult drvMemConvertAddr(DVdeviceptr pSrc, DVdeviceptr pDst, UINT32 len, struct DMA_ADDR* dmaAddr)
{
    return DRV_ERROR_NONE;
}

DVresult drvMemDestroyAddr(struct DMA_ADDR* ptr) { return DRV_ERROR_NONE; }

DVresult drvMemAllocHugePageManaged(DVdeviceptr* pp, size_t bytesize)
{
    *pp = (uint64_t)&hugemallocbuff[0];
    return DRV_ERROR_NONE;
}
DVresult drvMemFreeHugePageManaged(DVdeviceptr p) { return DRV_ERROR_NONE; }
drvError_t drvMemAdvise(DVdeviceptr devPtr, size_t count, DVmem_advise advise, DVdevice device)
{
    return DRV_ERROR_NONE;
}

DVresult drvMemLock(DVdeviceptr devPtr, unsigned int lockType, DVdevice device) { return DRV_ERROR_NONE; }
DVresult drvMemUnLock(DVdeviceptr devPtr) { return DRV_ERROR_NONE; }

void drvFlushCache(uint64_t base, uint32_t len) {}

DVresult drvMemPrefetchToDevice(DVdeviceptr devPtr, size_t len, DVdevice device) { return DRV_ERROR_NONE; }

DVresult drvMemsetD8(DVdeviceptr dst, size_t destMax, UINT8 value, size_t N) { return DRV_ERROR_NONE; }

drvError_t drvModelGetMemInfo(uint32_t device, size_t* free, size_t* total) { return DRV_ERROR_NONE; }

DVresult drvMemGetAttribute(DVdeviceptr vptr, struct DVattribute* addtr)
{
    addtr->devId = 0;
    addtr->memType = 0x0010; // DV_MEM_LOCK_DEV;
    return DRV_ERROR_NONE;
}

DVresult halMemGetAddrAttr(struct drvGetAddrAttrIn* in, struct drvGetAddrAttrOut* out)
{
    // The stub reuses the old API's data so existing drvMemGetAttribute mocks keep working;
    // it is called through a function pointer so inlining cannot defeat the mock
    static DVresult (*volatile drvMemGetAttributeFunc)(DVdeviceptr, struct DVattribute*) = &drvMemGetAttribute;
    struct DVattribute attr = {};
    const DVresult ret = drvMemGetAttributeFunc(in->vptr, &attr);
    out->devId = attr.devId;
    out->memType = attr.memType;
    out->pageSize = attr.pageSize;
    out->hostPtr = 0;
    out->devicePtr = 0;
    return ret;
}

DVresult halShmemCreateHandle(DVdeviceptr vptr, uint64_t byteCount, char* name, uint32_t len) { return DRV_ERROR_NONE; }

DVresult halShmemDestroyHandle(const char* name) { return DRV_ERROR_NONE; }

DVresult halShmemOpenHandle(const char* name, DVdeviceptr* vptr) { return DRV_ERROR_NONE; }

DVresult halShmemCloseHandle(DVdeviceptr vptr) { return DRV_ERROR_NONE; }

drvError_t halShmemSetPidHandle(const char* name, pid_t pid[], int num) { return DRV_ERROR_NONE; }

drvError_t drvSetIpcNotifyPid(const char* name, pid_t pid[], int num) { return DRV_ERROR_NONE; }

drvError_t halShrIdSetPid(const char* name, pid_t pid[], uint32_t pid_num) { return DRV_ERROR_NONE; }

void* create_collect_client(const char* address, const char* engine_name)
{
    void* client_handle = nullptr;
    return client_handle;
}

int collect_write(void* handle, const char* job_ctx, struct data_chunk* data) { return 0; }

void release_collect_client(void* handle) { return; }

int drvMemDeviceOpen(unsigned int devid, int devfd) { return DRV_ERROR_NONE; }

int drvMemDeviceClose(unsigned int devid) { return DRV_ERROR_NONE; }

drvError_t halShrIdOpen(const char* name, struct drvShrIdInfo* info)
{
    info->id_type = SHR_ID_NOTIFY_TYPE;
    return DRV_ERROR_NONE;
}
drvError_t halShrIdClose(const char* name) { return DRV_ERROR_NONE; }

drvError_t drvCreateIpcNotify(struct drvIpcNotifyInfo* info, char* name, uint32_t len) { return DRV_ERROR_NONE; }

drvError_t halShmemSetAttribute(const char* name, uint32_t type, uint64_t flag) { return DRV_ERROR_NONE; }

drvError_t halShrIdCreate(struct drvShrIdInfo* info, char* name, uint32_t len) { return DRV_ERROR_NONE; }

drvError_t drvDestroyIpcNotify(const char* name, struct drvIpcNotifyInfo* info) { return DRV_ERROR_NONE; }
drvError_t halShrIdDestroy(const char* name) { return DRV_ERROR_NONE; }

drvError_t drvOpenIpcNotify(const char* name, struct drvIpcNotifyInfo* info) { return DRV_ERROR_NONE; }
drvError_t drvCloseIpcNotify(const char* name, struct drvIpcNotifyInfo* info) { return DRV_ERROR_NONE; }

drvError_t drvNotifyIdAddrOffset(uint32_t deviceid_, struct drvNotifyInfo* drvInfo) { return DRV_ERROR_NONE; }

drvError_t halResourceDetailQuery(uint32_t devId, struct halResourceIdInputInfo* in, struct halResourceDetailInfo* info)
{
    return DRV_ERROR_NONE;
}

drvError_t drvDeviceGetTransWay(void* src, void* dst, uint8_t* trans_type)
{
    *trans_type = 0;
    return DRV_ERROR_NONE;
}

DVresult drvLoadProgram(DVdevice deviceId, void* program, unsigned int offset, size_t ByteCount, void** vPtr)
{
    return DRV_ERROR_NONE;
}

drvError_t drvCustomCall(uint32_t devid, uint32_t cmd, void* para)
{
    (void)devid;

    if (cmd == CMD_TYPE_CM_ALLOC) {
        devdrv_alloc_cm_para_t* cmPara = (devdrv_alloc_cm_para_t*)para;
        *(cmPara->ptr) = (void*)&hugemallocbuff[0];
    }

    return DRV_ERROR_NONE;
}

// Test-only providers for optional APIs not yet available in the installed driver.
drvError_t halHostRegisterByPcieATU(void* ptr, UINT64 size, UINT32 flag, UINT32 devid, void** devPtr)
{
    return DRV_ERROR_NOT_SUPPORT;
}

drvError_t halHostUnregisterByPcieATU(void* ptr, UINT32 devid) { return DRV_ERROR_NOT_SUPPORT; }

drvError_t halHostRegister(void* hostPtr, UINT64 size, UINT32 flag, UINT32 devid, void** devPtr)
{
    *devPtr = hostPtr;
    return DRV_ERROR_NONE;
}

drvError_t halMemHostGetDevPointer(void* srcPtr, UINT32 devid, void** dstPtr) { return DRV_ERROR_NONE; }

drvError_t halHostUnregister(void* hostPtr, UINT32 devid) { return DRV_ERROR_NONE; }

drvError_t halHostUnregisterEx(void* srcPtr, UINT32 devid, UINT32 flag) { return DRV_ERROR_NONE; }
drvError_t halHostRegisterCapabilities(UINT32 devid, UINT32 acc_module_type, UINT32* mem_map_cap)
{
    return DRV_ERROR_NONE;
}

drvError_t drvDeviceGetPhyIdByIndex(uint32_t devIndex, uint32_t* phyId) { return DRV_ERROR_NONE; }
drvError_t drvDeviceGetIndexByPhyId(uint32_t phyId, uint32_t* devIndex) { return DRV_ERROR_NONE; }

drvError_t halDeviceEnableP2P(uint32_t devIdDes, uint32_t phyIdSrc, uint32_t flag) { return DRV_ERROR_NONE; }

drvError_t halDeviceDisableP2P(uint32_t devIdDes, uint32_t phyIdSrc, uint32_t flag) { return DRV_ERROR_NONE; }
drvError_t halDeviceCanAccessPeer(int32_t* canAccessPeer, uint32_t device, uint32_t peerDevice)
{
    return DRV_ERROR_NONE;
}
drvError_t drvGetP2PStatus(uint32_t devIdDes, uint32_t phyIdSrc, uint32_t* status) { return DRV_ERROR_NONE; }

DVresult halMemAllocDevice(DVdeviceptr* pp, size_t bytesize, DVmem_advise advise, DVdevice device)
{
    return DRV_ERROR_NONE;
}

DVresult drvMbindHbm(DVdeviceptr devPtr, size_t len, unsigned int type, uint32_t dev_id) { return DRV_ERROR_NONE; }

DVresult drvMemAllocPhy32PageManaged(DVdevice device, DVdeviceptr* pp, size_t bytesize) { return DRV_ERROR_NONE; }

DVresult drvMemFreePhy32PageManaged(DVdeviceptr addr) { return DRV_ERROR_NONE; }

DVresult halMemFreeDevice(DVdeviceptr p) { return DRV_ERROR_NONE; }

pid_t drvDeviceGetBareTgid(void) { return 0; }

drvError_t halGetChipCapability(uint32_t deviceId, struct halCapabilityInfo* info)
{
    info->sdma_reduce_support = 1;
    info->ts_group_number = STUB_TS_GRP_NUM;
    return DRV_ERROR_NONE;
}

drvError_t halGetCapabilityGroupInfo(
    int deviceId, int ownerId, int groupId, struct capability_group_info* groupInfo, int groupCount)
{
    UNUSED(deviceId);
    UNUSED(ownerId);
    if ((groupId == -1 && groupCount != STUB_TS_GRP_NUM) || (groupId > -1 && groupCount != 1) || (groupId < -1)) {
        return DRV_ERROR_INVALID_VALUE;
    }
    if (groupId == -1) {
        for (int32_t i = 0; i < groupCount; i++) {
            groupInfo[i].group_id = i;
            groupInfo[i].state = i % 2;
            groupInfo[i].extend_attribute = 0;
            groupInfo[i].aicore_number = i;
            groupInfo[i].aivector_number = i;
            groupInfo[i].sdma_number = i;
            groupInfo[i].aicpu_number = i;
            groupInfo[i].active_sq_number = i;
        }
        groupInfo[1].extend_attribute = 1;
    } else {
        groupInfo->group_id = groupId;
        groupInfo->state = 1;
        groupInfo->extend_attribute = 1;
        groupInfo->aicore_number = 1;
        groupInfo->aivector_number = 1;
        groupInfo->sdma_number = 1;
        groupInfo->aicpu_number = 1;
        groupInfo->active_sq_number = 1;
    }
    return DRV_ERROR_NONE;
}

drvError_t halGetPairDevicesInfo(uint32_t devId, uint32_t otherDevId, int32_t infoType, int64_t* value)
{
    return DRV_ERROR_NONE;
}

drvError_t halGetPairPhyDevicesInfo(uint32_t devId, uint32_t otherDevId, int32_t infoType, int64_t* value)
{
    return DRV_ERROR_NONE;
}

int32_t halResourceIdFlag = 0;
drvError_t halResourceIdAlloc(uint32_t devId, struct halResourceIdInputInfo* in, struct halResourceIdOutputInfo* out)
{
    if (halResourceIdFlag == 1 && in->res[1U] == TSDRV_RES_SPECIFIED_ID) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    if (in->res[1U] == TSDRV_RES_SPECIFIED_ID) {
        out->resourceId = in->resourceId;
        return DRV_ERROR_NONE;
    }
    switch (in->type) {
        case DRV_STREAM_ID:
            out->resourceId = g_streamIdBitmap.AllocId();
            break;
        case DRV_EVENT_ID:
            out->resourceId = g_eventIdBitmap.AllocId();
            break;
        case DRV_MODEL_ID:
            in->resourceId = 1;
            out->resourceId = rand();
            break;
        case DRV_NOTIFY_ID:
            in->resourceId = 1;
            break;
        case DRV_CNT_NOTIFY_ID:
            in->resourceId = 1;
            break;
        default:
            return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halResourceIdFree(uint32_t devId, struct halResourceIdInputInfo* in)
{
    switch (in->type) {
        case DRV_STREAM_ID:
            g_streamIdBitmap.FreeId(in->resourceId);
            break;
        case DRV_EVENT_ID:
            g_eventIdBitmap.FreeId(in->resourceId);
            break;
        case DRV_MODEL_ID:
            break;
        case DRV_NOTIFY_ID:
            break;
        case DRV_CNT_NOTIFY_ID:
            break;
        default:
            return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}
thread_local int32_t cmodelDrvMemcpy_flag = 0;

DVresult cmodelDrvMemcpy(DVdeviceptr dst, size_t destMax, DVdeviceptr src, size_t size, drvMemcpyKind_t kind)
{
    if (cmodelDrvMemcpy_flag == 1) {
        (void)memcpy_s(reinterpret_cast<void*>(dst), destMax, reinterpret_cast<const void*>(src), size);
    }
    return DRV_ERROR_NONE;
}
drvError_t cmodelDrvFreeHost(void* pp)
{
    free(pp);
    return DRV_ERROR_NONE;
}
drvError_t halCdqCreate(unsigned int devId, unsigned int tsId, struct halCdqPara* cdqPara, unsigned int* queId)
{
    return DRV_ERROR_NONE;
}
drvError_t halCdqDestroy(unsigned int devId, unsigned int tsId, unsigned int queId) { return DRV_ERROR_NONE; }
drvError_t halCdqAllocBatch(
    unsigned int devId, unsigned int tsId, unsigned int queId, unsigned int timeout, unsigned int* batchId)
{
    return DRV_ERROR_NONE;
}
drvError_t halSqCqConfig(uint32_t devId, struct halSqCqConfigInfo* info) { return DRV_ERROR_NONE; }
drvError_t halQueueCreate(unsigned int devId, const QueueAttr* queAttr, unsigned int* qid) { return DRV_ERROR_NONE; }

drvError_t halQueueExport(unsigned int devId, unsigned int qid, struct shareQueInfo* queInfo) { return DRV_ERROR_NONE; }

drvError_t halQueueUnexport(unsigned int devId, unsigned int qid, struct shareQueInfo* queInfo)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueImport(unsigned int devId, struct shareQueInfo* queInfo, unsigned int* qid)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueUnimport(unsigned int devId, unsigned int qid, struct shareQueInfo* queInfo)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueDestroy(unsigned int devId, unsigned int qid) { return DRV_ERROR_NONE; }
drvError_t halQueueInit(unsigned int devId) { return DRV_ERROR_NONE; }
drvError_t halQueueEnQueue(unsigned int devId, unsigned int qid, void* mbuf) { return DRV_ERROR_NONE; }
drvError_t halQueueDeQueue(unsigned int devId, unsigned int qid, void** mbuf) { return DRV_ERROR_NONE; }
drvError_t halQueuePeek(unsigned int devId, unsigned int qid, uint64_t* buf_len, int timeout) { return DRV_ERROR_NONE; }
drvError_t halQueueEnQueueBuff(unsigned int devId, unsigned int qid, struct buff_iovec* vector, int timeout)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueDeQueueBuff(unsigned int devId, unsigned int qid, struct buff_iovec* vector, int timeout)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueQueryInfo(unsigned int devId, unsigned int qid, QueueInfo* queInfo) { return DRV_ERROR_NONE; }
drvError_t halQueueQuery(
    unsigned int devId, QueueQueryCmdType cmd, QueueQueryInputPara* inPut, QueueQueryOutputPara* outPut)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueueGrant(unsigned int devId, int qid, int pid, QueueShareAttr attr) { return DRV_ERROR_NONE; }
drvError_t halQueueAttach(unsigned int devId, unsigned int qid, int timeOut) { return DRV_ERROR_NONE; }
drvError_t halEschedSubmitEventSync(
    unsigned int devId, struct event_summary* event, int timeout, struct event_reply* ack)
{
    return DRV_ERROR_NONE;
}
drvError_t halQueryDevpid(struct halQueryDevpidInfo info, pid_t* dev_pid) { return DRV_ERROR_NONE; }
drvError_t drvQueryDevpid(struct drvBindHostpidInfo info, pid_t* dev_pid) { return DRV_ERROR_NONE; }
drvError_t halBuffGet(Mbuf* mbuf, void* buff, unsigned long size) { return DRV_ERROR_NONE; }
int halBuffInit(BuffCfg* cfg) { return 0; }
int halMbufAlloc(uint64_t size, Mbuf** mbuf) { return 0; }
int halMbufAllocEx(uint64_t size, unsigned int align, unsigned long flag, int grp_id, Mbuf** mbuf) { return 0; }
int halMbufFree(Mbuf* mbuf) { return 0; }
int halMbufBuild(void* buff, uint64_t len, Mbuf** mbuf) { return 0; }
int halBuffAlloc(uint64_t size, void** buff) { return 0; }
int halBuffFree(void* buff) { return 0; }
void halBuffPut(Mbuf* mbuf, void* buff)
{
    (void)(mbuf);
    (void)(buff);
}
int halMbufUnBuild(Mbuf* mbuf, void** buff, uint64_t* len) { return 0; }
int halMbufGetBuffAddr(Mbuf* mbuf, void** buf) { return 0; }
int halMbufGetBuffSize(Mbuf* mbuf, uint64_t* totalSize) { return 0; }
int halMbufGetPrivInfo(Mbuf* mbuf, void** priv, unsigned int* size) { return 0; }
int halMbufCopyRef(Mbuf* mbuf, Mbuf** newMbuf) { return 0; }
int halMbufChainAppend(Mbuf* mbufChainHead, Mbuf* mbuf) { return 0; }
int halMbufChainGetMbufNum(Mbuf* mbufChainHead, unsigned int* num) { return 0; }
int halMbufChainGetMbuf(Mbuf* mbufChainHead, unsigned int index, Mbuf** mbuf) { return 0; }
int halGrpCreate(const char* name, GroupCfg* cfg) { return 0; }
drvError_t halQueueSet(unsigned int devId, QueueSetCmdType cmd, QueueSetInputPara* input) { return DRV_ERROR_NONE; }
int halBuffGetInfo(enum BuffGetCmdType cmd, void* inBuff, unsigned int inLen, void* outBuff, unsigned int* outLen)
{
    return DRV_ERROR_NONE;
}
drvError_t halGrpCacheAlloc(const char* name, unsigned int devId, GrpCacheAllocPara* para) { return DRV_ERROR_NONE; }
int halGrpAddProc(const char* name, int pid, GroupShareAttr attr) { return 0; }
int halGrpAttach(const char* name, int timeout) { return 0; }
int halGrpQuery(GroupQueryCmdType cmd, void* inBuff, unsigned int inLen, void* outBuff, unsigned int* outLen)
{
    return 0;
}

drvError_t halQueueGetQidbyName(unsigned int devId, const char* name, unsigned int* qid) { return DRV_ERROR_NONE; }

drvError_t halEschedAttachDevice(unsigned int devId) { return DRV_ERROR_NONE; }

drvError_t halEschedDettachDevice(unsigned int devId) { return DRV_ERROR_NONE; }

drvError_t halEschedWaitEvent(
    unsigned int devId, unsigned int grpId, unsigned int threadId, int timeout, struct event_info* event)
{
    event->comm.event_id = EVENT_RANDOM_KERNEL;
    return DRV_ERROR_NONE;
}

drvError_t halEschedCreateGrp(unsigned int devId, unsigned int grpId, GROUP_TYPE type) { return DRV_ERROR_NONE; }

drvError_t halEschedSubmitEvent(unsigned int devId, struct event_summary* event) { return DRV_ERROR_NONE; }

drvError_t halEschedSubscribeEvent(
    unsigned int devId, unsigned int grpId, unsigned int threadId, unsigned long long eventBitmap)
{
    return DRV_ERROR_NONE;
}

drvError_t halEschedAckEvent(
    unsigned int devId, EVENT_ID eventId, unsigned int subeventId, char* msg, unsigned int msgLen)
{
    return DRV_ERROR_NONE;
}

drvError_t halEschedThreadSwapout(unsigned int devId, unsigned int grpId, unsigned int threadId)
{
    return DRV_ERROR_NONE;
}

drvError_t halEschedCreateGrpEx(uint32_t devId, struct esched_grp_para* grpPara, unsigned int* grpId)
{
    return DRV_ERROR_NONE;
}

drvError_t halResourceInfoQuery(uint32_t devId, uint32_t tsId, drvResourceType_t type, struct halResourceInfo* info)
{
    return DRV_ERROR_NONE;
}

drvError_t halResAddrMap(unsigned int devId, struct res_addr_info* res_info, unsigned long* va, unsigned int* len)
{
    return DRV_ERROR_NONE;
}

drvError_t halResMap(unsigned int devId, struct res_map_info* res_info, unsigned long* va, unsigned int* len)
{
    if (va != nullptr) {
        *va = 0x1000;
    }
    if (len != nullptr) {
        *len = 0x100;
    }
    return DRV_ERROR_NONE;
}

unsigned int halGetMaxResMapType(void) { return 0x10; }

int32_t checkProcessStatusFlag = 0;
drvError_t halCheckProcessStatus(DVdevice device, processType_t processType, processStatus_t status, bool* isMatched)
{
    if (checkProcessStatusFlag == 1) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    if (checkProcessStatusFlag == 2) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halCheckProcessStatusEx(
    DVdevice device, processType_t processType, processStatus_t status, struct drv_process_status_output* out)
{
    out->result = 1;
    return DRV_ERROR_NONE;
}

drvError_t halGetChipCount(int* chip_count)
{
    *chip_count = 1;
    return DRV_ERROR_NONE;
}
drvError_t halGetChipList(int chip_list[], int count)
{
    chip_list[0] = 0;
    return DRV_ERROR_NONE;
}
drvError_t halGetDeviceCountFromChip(int chip_id, int* device_count)
{
    *device_count = 1;
    return DRV_ERROR_NONE;
}
drvError_t halGetDeviceFromChip(int chip_id, int device_list[], int count)
{
    for (int i = 0; i < count; i++) {
        device_list[i] = i;
    }
    return DRV_ERROR_NONE;
}
drvError_t halGetChipFromDevice(int device_id, int* chip_id)
{
    *chip_id = 0;
    return DRV_ERROR_NONE;
}
drvError_t halMemcpy2D(struct MEMCPY2D* pCopy) { return DRV_ERROR_NONE; }
drvError_t halMemCtl(int type, void* param_value, size_t param_value_size, void* out_value, size_t* out_size_ret)
{
    return DRV_ERROR_NONE;
}

drvError_t halBufEventReport(const char* name) { return DRV_ERROR_NONE; }

drvError_t halQueueSubF2NFEvent(unsigned int devid, unsigned int qid, unsigned int groupid) { return DRV_ERROR_NONE; }
drvError_t halQueueSubscribe(unsigned int devId, unsigned int qid, unsigned int groupId, int type)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemcpySumbit(struct DMA_ADDR* dmaAddr, int32_t flag) { return DRV_ERROR_NONE; }

drvError_t halMemcpyWait(struct DMA_ADDR* dmaAddr) { return DRV_ERROR_NONE; }

static void FillLogicCqReport(const rtLogicCqReport_t& src, rtLogicCqReport_t& dst)
{
    dst = {};
    dst.streamId = src.streamId;
    dst.taskId = src.taskId;
    dst.errorCode = src.errorCode;
    dst.errorType = src.errorType;
    dst.sqeType = src.sqeType;
    dst.sqId = src.sqId;
    dst.sqHead = src.sqHead;
    dst.u1.timeStamp = src.u1.timeStamp;
}

static void FillPhysicalCqReport(const rtLogicCqReport_t& src, rtStarsCqe_t& dst)
{
    dst = {};
    dst.warn = (src.errorType >> 6U) & 0x1U;
    dst.evt = (src.sqeType == RT_STARS_SQE_TYPE_EVENT_RECORD) ? 1U : 0U;
    dst.placeHolder = (src.sqeType == RT_STARS_SQE_TYPE_PLACE_HOLDER) ? 1U : 0U;
    dst.sqId = src.sqId;
    dst.errorBit = (src.errorCode != 0U) ? 1U : 0U;
    dst.sqHead = src.sqHead;
    dst.streamId = static_cast<uint16_t>(src.streamId);
    dst.taskId = static_cast<uint16_t>(src.taskId);
    if (((dst.evt != 0U) || (dst.placeHolder != 0U)) && (dst.errorBit == 0U)) {
        dst.cqeStatus.sysCnt.syscntLow = static_cast<uint32_t>(src.u1.timeStamp);
        dst.cqeStatus.sysCnt.syscntHigh = static_cast<uint32_t>(src.u1.timeStamp >> 32U);
    } else {
        dst.cqeStatus.errorInfo.errorCode = src.errorType & 0x3FU;
        dst.cqeStatus.errorInfo.sqeType = src.sqeType;
        dst.cqeStatus.sysCnt.syscntHigh = src.errorCode;
    }
}

drvError_t halCqReportRecv(uint32_t devId, struct halReportRecvInfo* info)
{
    if (devId >= MAX_DEVICE_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid devId:%u", devId);
        return DRV_ERROR_INVALID_VALUE;
    }

    uint32_t streamId = info->stream_id;
    uint32_t taskId = info->task_id;
    const rtChipType_t chip = Runtime::Instance()->GetChipType();
    if ((info->type == DRV_LOGIC_TYPE) && ((chip == CHIP_DC) || (chip == CHIP_CLOUD))) {
        info->report_cqe_num = 0U;
        if ((info->cqe_num == 0U) || (streamId >= sizeof(vCqShmInfo) / sizeof(vCqShmInfo[0])) ||
            (vCqShmInfo[streamId].valid != SQ_SHARE_MEMORY_VALID)) {
            return DRV_ERROR_NONE;
        }
        auto* const report = reinterpret_cast<rtLogicReport_t*>(info->cqe_addr);
        *report = {};
        report->SOP = 1U;
        report->MOP = 1U;
        report->EOP = 1U;
        report->streamId = streamId;
        report->taskId = vCqShmInfo[streamId].taskId;
        report->logicCqType = LOGIC_RPT_SUCCESS;
        info->report_cqe_num = 1U;
        return DRV_ERROR_NONE;
    }
    if (streamId == MAX_UINT32_NUM) {
        // dvppgrp todo
        RT_LOG(RT_LOG_ERROR, "Unsupported, please add");
        return DRV_ERROR_NONE;
    }

    uint32_t sqId = MAX_SQCQ_NUM;
    std::lock_guard<std::mutex> lock1(g_sqCqInfoMutex);
    for (auto& a : g_sqCqInfo[devId]) {
        if (!a.valid) {
            continue;
        }
        uint16_t softRecord = (uint16_t)a.streamId;
        if (softRecord == streamId) {
            sqId = a.sqId;
            break;
        }
    }
    if (sqId == MAX_SQCQ_NUM) {
        info->report_cqe_num = 0U;
        return DRV_ERROR_NONE;
    }
    std::lock_guard<std::mutex> lock(g_logicCqReportMutex);
    auto& reports = g_logicCqReport[devId][sqId];
    if (reports.empty()) {
        info->report_cqe_num = 0;
        return DRV_ERROR_NONE;
    }
    const uint32_t minCnt = std::min(info->cqe_num, static_cast<uint32_t>(reports.size()));
    for (uint32_t i = 0; i < minCnt; ++i) {
        if (info->type == DRV_LOGIC_TYPE) {
            FillLogicCqReport(reports.front(), reinterpret_cast<rtLogicCqReport_t*>(info->cqe_addr)[i]);
        } else {
            FillPhysicalCqReport(reports.front(), reinterpret_cast<rtStarsCqe_t*>(info->cqe_addr)[i]);
        }
        reports.pop();
    }

    info->report_cqe_num = minCnt;
    return DRV_ERROR_NONE;
}

drvError_t halSqCqQuery(uint32_t devId, struct halSqCqQueryInfo* info)
{
    if (devId >= MAX_DEVICE_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid devId:%u", devId);
        return DRV_ERROR_INVALID_VALUE;
    }
    uint32_t sqId = info->sqId;
    if (sqId >= MAX_SQCQ_NUM) {
        RT_LOG(RT_LOG_ERROR, "Invalid sqId:%u", sqId);
        return DRV_ERROR_INVALID_VALUE;
    }
    drvSqCqType_t type = info->type;
    drvSqCqPropType_t prop = info->prop;
    switch (type) {
        case DRV_NORMAL_TYPE: {
            std::lock_guard<std::mutex> lock(g_sqCqInfoMutex);
            if (!g_sqCqInfo[devId][sqId].valid) {
                RT_LOG(RT_LOG_ERROR, "sqId:%u has been released", sqId);
                return DRV_ERROR_INVALID_VALUE;
            }
            if (prop == DRV_SQCQ_PROP_SQ_HEAD) {
                info->value[0] = g_sqCqInfo[devId][sqId].sqHead;
                RT_LOG(RT_LOG_INFO, "devId=%d, sqId=%d, head=%d.", devId, sqId, g_sqCqInfo[devId][sqId].sqHead);
            } else if (prop == DRV_SQCQ_PROP_SQ_TAIL) {
                info->value[0] = g_sqCqInfo[devId][sqId].sqTail;
                RT_LOG(RT_LOG_INFO, "devId=%d, sqId=%d, tail=%d.", devId, sqId, g_sqCqInfo[devId][sqId].sqTail);
            } else if (prop == DRV_SQCQ_PROP_SQ_REG_BASE) {
                info->value[0] = 1;
            } else if (prop == DRV_SQCQ_PROP_SQ_CQE_STATUS) {
                const uint32_t cqId = g_sqCqInfo[devId][sqId].cqId;
                std::lock_guard<std::mutex> cqLock(g_logicCqReportMutex);
                info->value[0] = g_logicCqReport[devId][cqId].empty() ? 0U : 1U;
            }
            break;
        }
        default: {
            RT_LOG(RT_LOG_ERROR, "type:%d, use default value", static_cast<int32_t>(type));
            if (prop != DRV_SQCQ_PROP_SQ_CQE_STATUS) {
                info->value[0] = 1;
            } else {
                info->value[0] = 0;
            }
            break;
        }
    }
    return DRV_ERROR_NONE;
}

drvError_t halResourceConfig(uint32_t devId, struct halResourceIdInputInfo* in, struct halResourceConfigInfo* para)
{
    return DRV_ERROR_NONE;
}

drvError_t halQueueReset(unsigned int devId, unsigned int qid) { return DRV_ERROR_NONE; };

drvError_t drvDeviceStatus(uint32_t devId, drvStatus_t* status)
{
    if (status != nullptr) {
        *status = DRV_STATUS_INITING;
    }
    return DRV_ERROR_NONE;
}

drvError_t drvHdcServerCreate(int devid, int serviceType, HDC_SERVER* pServer) { return DRV_ERROR_NONE; }

drvError_t drvHdcServerDestroy(HDC_SERVER server) { return DRV_ERROR_NONE; }

drvError_t drvHdcSessionConnect(int peer_node, int peer_devid, HDC_CLIENT client, HDC_SESSION* session)
{
    return DRV_ERROR_NONE;
}

drvError_t drvHdcSessionClose(HDC_SESSION session) { return DRV_ERROR_NONE; }

drvError_t halEschedQueryInfo(
    unsigned int devId, ESCHED_QUERY_TYPE type, struct esched_input_info* inPut, struct esched_output_info* outPut)
{
    return DRV_ERROR_NONE;
}

#define DEVICE_SOMA_BASE_VADDR 0x290040000000UL
drvError_t halMemAddressReserve(void** pp, size_t size, size_t alignment, void* addr, uint64_t flag)
{
    *pp = reinterpret_cast<void*>(DEVICE_SOMA_BASE_VADDR);
    return DRV_ERROR_NONE;
}

drvError_t halMemAddressFree(void* pp) { return DRV_ERROR_NONE; }

drvError_t halMemCreate(drv_mem_handle_t** handle, size_t size, const struct drv_mem_prop* prop, uint64_t flag)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemRelease(drv_mem_handle_t* handle) { return DRV_ERROR_NONE; }

drvError_t halMemMap(void* ptr, size_t size, size_t offset, drv_mem_handle_t* handle, uint64_t flag)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemMapNoAccess(void* ptr, size_t size, size_t offset, drv_mem_handle_t* handle, uint64_t flag)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemUnmap(void* ptr) { return DRV_ERROR_NONE; }

drvError_t halMemSetAccess(void* ptr, size_t size, struct drv_mem_access_desc* desc, size_t count)
{
    if (count == 0) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halMemGetAccess(void* ptr, struct drv_mem_location* location, uint64_t* flags)
{
    if (location == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halMemExportToShareableHandleV2(
    drv_mem_handle_t* handle, drv_mem_handle_type handle_type, uint64_t flags, struct MemShareHandle* share_handle)
{
    if (share_handle == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halMemTransShareableHandle(
    drv_mem_handle_type handle_type, struct MemShareHandle* share_handle, uint32_t* server_id,
    uint64_t* shareable_handle)
{
    if (share_handle == nullptr || server_id == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halGetHostID(uint32_t* host_id)
{
    if (host_id == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    *host_id = 0U;
    return DRV_ERROR_NONE;
}

drvError_t halMemImportFromShareableHandleV2(
    drv_mem_handle_type handle_type, struct MemShareHandle* share_handle, uint32_t devid, drv_mem_handle_t** handle)
{
    if (share_handle == nullptr) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halMemExportToShareableHandle(
    drv_mem_handle_t* handle, drv_mem_handle_type handleType, uint64_t flags, uint64_t* shareableHandle)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemImportFromShareableHandle(uint64_t shareableHandle, uint32_t devid, drv_mem_handle_t** handle)
{
    return DRV_ERROR_NONE;
}
drvError_t halShrIdSetPodPid(const char* name, uint32_t sdid, pid_t pid) { return DRV_ERROR_NONE; }

DVresult halShmemSetPodPid(const char* name, uint32_t sdid, int pid[], int num) { return DRV_ERROR_NONE; }

DVresult halUpdateAddress(uint64_t device_addr, uint64_t len)
{
    if (len == 0) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halParseSDID(uint32_t sdid, struct halSDIDParseInfo* sdid_parse) { return DRV_ERROR_NONE; }

drvError_t halMemSetPidToShareableHandle(uint64_t shareableHandle, int pid[], uint32_t pid_num)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemGetAllocationGranularity(
    const struct drv_mem_prop* prop, drv_mem_granularity_options option, size_t* granularity)
{
    *granularity = 10;
    return DRV_ERROR_NONE;
}

rtError_t StarsVersionTaskInit(TaskInfo* const taskInfo)
{
    taskInfo->typeName = const_cast<char_t*>("STARS_VERSION");
    return RT_ERROR_NONE;
}

drvError_t drvBindHostPid(struct drvBindHostpidInfo info) { return DRV_ERROR_NONE; }

drvError_t drvUnbindHostPid(struct drvBindHostpidInfo info) { return DRV_ERROR_NONE; }

drvError_t drvQueryProcessHostPid(
    int pid, unsigned int* chip_id, unsigned int* vfid, unsigned int* host_pid, unsigned int* cp_type)
{
    return DRV_ERROR_NONE;
}

drvError_t halGetSocVersion(uint32_t devId, char* soc_version, uint32_t len) { return DRV_ERROR_NOT_SUPPORT; }

bool halSupportFeature(uint32_t devId, drvFeature_t type) { return true; }

drvError_t halGetDevNumEx(uint32_t hw_type, uint32_t* devNum)
{
    if (hw_type == 0) {
        *devNum = 0U;
    }
    if (hw_type == 1) {
        *devNum = 2U;
    }
    return DRV_ERROR_NONE;
}

int32_t reportRasProcFlag = 0;
drvError_t halReadFaultEvent(
    int32_t devId, int timeout, struct halEventFilter* filter, struct halFaultEventInfo* eventInfo)
{
    if (reportRasProcFlag == 1) {
        eventInfo->event_id = 0x80E18400U;
        eventInfo->deviceid = 0;
    }
    if (reportRasProcFlag == 2) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    if (reportRasProcFlag == 3) {
        return DRV_ERROR_RESOURCE_OCCUPIED;
    }
    if (reportRasProcFlag == 4) {
        return DRV_ERROR_INVALID_VALUE;
    }
    if (devId == 0) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    eventInfo->assertion = 1;
    return DRV_ERROR_NONE;
}

drvError_t halGetChipInfo(unsigned int devId, halChipInfo* chipInfo)
{
    if (devId == 329) {
        return DRV_ERROR_INVALID_VALUE;
    }
    if (devId == 5525) {
        (void)strcpy(reinterpret_cast<char*>(chipInfo->name), "310Pvir02");
        return DRV_ERROR_NONE;
    }
    if (devId == 10) {
        (void)strcpy(reinterpret_cast<char*>(chipInfo->name), "310P5");
    } else if (devId == 12) {
        (void)strcpy(reinterpret_cast<char*>(chipInfo->name), "310P7");
    } else {
        (void)strcpy(reinterpret_cast<char*>(chipInfo->name), "310P3");
    }
    return DRV_ERROR_NONE;
}

drvError_t halSqTaskArgsAsyncCopy(uint32_t devId, struct halSqTaskArgsInfo* info)
{
    if (devId == 10086) {
        return DRV_ERROR_INVALID_VALUE;
    }
    return DRV_ERROR_NONE;
}

drvError_t halAsyncDmaCreate(uint32_t devId, struct halAsyncDmaInputPara* in, struct halAsyncDmaOutputPara* out)
{
    return DRV_ERROR_NONE;
}

drvError_t halAsyncDmaDestory(uint32_t devId, halAsyncDmaDestoryPara* para) { return DRV_ERROR_NONE; }

drvError_t halAsyncDmaCreate2D(uint32_t devId, struct halAsyncDmaInput2DPara* in, struct halAsyncDmaOutputPara* out)
{
    return DRV_ERROR_NONE;
}

drvError_t halAsyncDmaDestroy2D(uint32_t devId, struct halAsyncDmaDestroy2DPara* para) { return DRV_ERROR_NONE; }

drvError_t halAsyncDmaCreateBatch(
    uint32_t devId, struct halAsyncDmaInputBatchPara* in, struct halAsyncDmaOutputPara* out)
{
    return DRV_ERROR_NONE;
}

drvError_t halAsyncDmaDestroyBatch(uint32_t devId, struct halAsyncDmaDestroyBatchPara* para) { return DRV_ERROR_NONE; }

drvError_t halResAddrUnmap(unsigned int devId, struct res_addr_info* res_info) { return DRV_ERROR_NONE; }

drvError_t halMemcpyBatch(uint64_t dst[], uint64_t src[], size_t size[], size_t count)
{
    for (size_t i = 0; i < count; i++) {
        (void)memcpy(reinterpret_cast<void*>(dst[i]), reinterpret_cast<void*>(src[i]), size[i]);
    }
    return DRV_ERROR_NONE;
}

drvError_t halQueueGetDqsQueInfo(unsigned int devId, unsigned int qid, DqsQueueInfo* info) { return DRV_ERROR_NONE; }

drvError_t halShrIdSetAttribute(const char* name, enum shrIdAttrType type, struct shrIdAttr attr)
{
    return DRV_ERROR_NONE;
}

drvError_t halBuffGetDQSPoolInfoById(unsigned int poolId, DqsPoolInfo* poolInfo) { return DRV_ERROR_NONE; }

drvError_t halShrIdInfoGet(const char* name, struct shrIdGetInfo* info) { return DRV_ERROR_NONE; }

drvError_t halMemShareHandleSetAttribute(
    uint64_t shareableHandle, enum ShareHandleAttrType type, struct ShareHandleAttr attr)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemShareHandleInfoGet(uint64_t shareableHandle, struct ShareHandleGetInfo* info)
{
    return DRV_ERROR_NONE;
}

drvError_t halShmemInfoGet(const char* name, struct ShmemGetInfo* info) { return DRV_ERROR_NONE; }

int32_t deviceCloseFlag = 0;
drvError_t halDeviceClose(uint32_t devid, halDevCloseIn* in)
{
    if (deviceCloseFlag == 1) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    return DRV_ERROR_NONE;
}

drvError_t halDeviceOpen(uint32_t devid, halDevOpenIn* in, halDevOpenOut* out) { return DRV_ERROR_NONE; }

int32_t processResBackupFlag = 0;
drvError_t halProcessResBackup(halProcResBackupInfo* info)
{
    if (processResBackupFlag == 1) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    return DRV_ERROR_NONE;
}

int32_t processResRestoreFlag = 0;
drvError_t halProcessResRestore(halProcResRestoreInfo* info)
{
    if (processResRestoreFlag == 1) {
        return DRV_ERROR_NOT_SUPPORT;
    }
    return DRV_ERROR_NONE;
}

drvError_t halStreamBackup(uint32_t dev_id, struct stream_backup_info* in) { return DRV_ERROR_NONE; }
drvError_t halStreamRestore(uint32_t dev_id, struct stream_backup_info* in) { return DRV_ERROR_NONE; }

drvError_t halStreamTaskFill(uint32_t dev_id, uint32_t stream_id, void* stream_mem, void* task_info, uint32_t task_cnt)
{
    return DRV_ERROR_NONE;
}

drvError_t halSqSwitchStreamBatch(uint32_t dev_id, struct sq_switch_stream_info* info, uint32_t num)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemRetainAllocationHandle(drv_mem_handle_t** handle, void* ptr) { return DRV_ERROR_NONE; }

drvError_t halMemGetAllocationPropertiesFromHandle(struct drv_mem_prop* prop, drv_mem_handle_t* handle)
{
    return DRV_ERROR_NONE;
}

drvError_t halGetMemUsageInfo(uint32_t dev_id, struct mem_module_usage* mem_usage, size_t in_num, size_t* out_num)
{
    *out_num = in_num;
    return DRV_ERROR_NONE;
}

TraStatus AtraceEventReportSync(TraEventHandle eventHandle) { return TRACE_SUCCESS; }

drvError_t halMemGetAddressRange(DVdeviceptr ptr, DVdeviceptr* pbase, size_t* pszie) { return DRV_ERROR_NONE; }

drvError_t halMemRegUbSegment(uint32_t devid, uint64_t va, uint64_t size) { return DRV_ERROR_NOT_SUPPORT; }
drvError_t halMemGetHandleForAddressRange(
    void* ptr, size_t size, enum svmMemRangeHandleType handleType, uint64_t flag, void* handle)
{
    return DRV_ERROR_NONE;
}

drvError_t halHostGetDevicePointerAddrCount(uint32_t dev_id, uint32_t* count) { return DRV_ERROR_NONE; }

drvError_t halHostGetDevicePointerAddrRange(uint32_t dev_id, struct drv_addr_range* addr_range, uint32_t* count)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemHandleSetAttribute(drv_mem_handle_t* handle, HandleAttrType type, HandleAttr attr)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemHandleGetAttribute(drv_mem_handle_t* handle, HandleAttrType type, HandleAttr* attr)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemPoolCreate(soma_mem_pool_t pool, soma_mem_pool_prop* prop)
{
    if (prop != nullptr) {
        prop->va = 0xFFFF00000000ULL;
    }
    return DRV_ERROR_NONE;
}

drvError_t halMemPoolDestroy(soma_mem_pool_t pool) { return DRV_ERROR_NONE; }

drvError_t halMemPoolMalloc(soma_mem_pool_t pool, uint64_t va, uint64_t size, int32_t policy) { return DRV_ERROR_NONE; }

drvError_t halMemPoolFree(soma_mem_pool_t pool, uint64_t va, uint64_t size, int32_t policy) { return DRV_ERROR_NONE; }

drvError_t halMemPoolSetWatermark(uint32_t deviceId, uint64_t poolId, uint64_t size) { return DRV_ERROR_NONE; }

drvError_t halMemPoolTrim(soma_mem_pool_t pool, uint64_t* size, uint64_t poolUsedSize, uint64_t poolFreeSize)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemPoolTrimV2(soma_mem_pool_t pool, mem_pool_trim_arg_t* trimArg) { return DRV_ERROR_NONE; }

drvError_t halMemPoolAsyncConfig(soma_mem_pool_t pool, uint64_t va, uint64_t size, halMemPoolConfig_t config)
{
    return DRV_ERROR_NONE;
}

drvError_t halMemPoolFreeSync(void* pp) { return DRV_ERROR_NONE; }

DVresult halMemManagedPrefetch(DVdeviceptr devPtr, size_t size, struct drv_uvm_location location, unsigned int flags)
{
    return DRV_ERROR_NONE;
}

DVresult halMemManagedPrefetchBatch(
    DVdeviceptr* devPtrs, size_t* sizes, size_t count, struct drv_uvm_location* prefetchLocs, size_t* prefetchLocIdxs,
    size_t numPrefetchLocs, unsigned long long flags)
{
    return DRV_ERROR_NONE;
}

int halGetCurrentThreadNumaNode(void) { return 1; }

#if defined(__cplusplus)
}
#endif

void StubClearHalSqSendAndRecvCnt(uint32_t devId)
{
    __atomic_store_n(&sendCount[devId], 0, __ATOMIC_RELEASE);
    __atomic_store_n(&recvCount[devId], 0, __ATOMIC_RELEASE);
}
