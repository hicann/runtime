/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <climits>
#include <cstring>
#include <cstdlib>
#include <map>
#include <vector>
#include "mockcpp/mockcpp.hpp"
#define protected public
#define private public

#include "adx_log.h"
#include "component/adx_server_manager.h"
#include "epoll/adx_hdc_epoll.h"
#include "epoll/adx_hdc_epoll.h"
#include "commopts/hdc_comm_opt.h"
#include "adx_dump_receive.h"
#include "mmpa_api.h"
#include "file_utils.h"
#include "ide_daemon_stub.h"
#include "adx_msg_proto.h"
#include "adx_msg.h"
#include "memory_utils.h"
#include "adx_dump_record.h"
#include "adx_datadump_callback.h"
#include "dump_datatype.h"

using namespace Adx;

class ADX_DUMP_RECEIVE_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        AdxCommOptManager::Instance().commOptMap_.clear();
        std::unique_ptr<AdxCommOpt> opt(new HdcCommOpt());
        ASSERT_EQ(true, AdxCommOptManager::Instance().CommOptsRegister(opt));
    }
    virtual void TearDown() { GlobalMockObject::verify(); }

    static SharedPtr<MsgProto> CreateMsgProto(
        MsgType msgType, MsgStatus status, uint32_t reqType = 1, uint32_t devId = 0)
    {
        MsgProto* proto = (MsgProto*)IdeXmalloc(sizeof(MsgProto));
        (void)memset_s(proto, sizeof(MsgProto), 0, sizeof(MsgProto));
        proto->msgType = msgType;
        proto->status = status;
        proto->reqType = reqType;
        proto->devId = devId;
        return SharedPtr<MsgProto>(proto, IdeXfree);
    }

    static CommHandle CreateHdcHandle()
    {
        CommHandle handle;
        handle.type = OptType::COMM_HDC;
        return handle;
    }
};

TEST_F(ADX_DUMP_RECEIVE_TEST, Init)
{
    Adx::AdxDumpReceive adxDumpReceive;
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Init());
}

TEST_F(ADX_DUMP_RECEIVE_TEST, UnInit)
{
    Adx::AdxDumpReceive adxDumpReceive;
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.UnInit());
}

static int HdcReadCtrlDataInStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    MsgProto* msg = (MsgProto*)IdeXmalloc(sizeof(MsgProto));
    (void)memset_s(msg, sizeof(MsgProto), 0, sizeof(MsgProto));
    msg->msgType = MsgType::MSG_CTRL;
    msg->status = MsgStatus::MSG_STATUS_DATA_IN;
    *recvBuf = msg;
    *recvLen = sizeof(MsgProto);
    return IDE_DAEMON_OK;
}

static int HdcReadCtrlEndStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    MsgProto* msg = (MsgProto*)IdeXmalloc(sizeof(MsgProto));
    (void)memset_s(msg, sizeof(MsgProto), 0, sizeof(MsgProto));
    msg->msgType = MsgType::MSG_CTRL;
    msg->status = MsgStatus::MSG_STATUS_DATA_END;
    *recvBuf = msg;
    *recvLen = sizeof(MsgProto);
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Process_InvalidMsgType)
{
    AdxDumpReceive adxDumpReceive;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_DATA, MsgStatus::MSG_STATUS_HAND_SHAKE);

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Init());
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.UnInit());
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Process_InvalidStatus)
{
    AdxDumpReceive adxDumpReceive;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_NONE_ERROR);

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Init());
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.UnInit());
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Process_SendResponseFailed)
{
    AdxDumpReceive adxDumpReceive;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_UNKNOW_ERROR));

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Init());
    EXPECT_EQ(IDE_DAEMON_UNKNOW_ERROR, adxDumpReceive.Process(handle, protoPtrs));
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.UnInit());
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Process_HandshakeSuccessAndReceive)
{
    AdxDumpReceive adxDumpReceive;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadCtrlEndStub));

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Init());
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.UnInit());
}

static int HdcReadErrorStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen) { return IDE_DAEMON_ERROR; }

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_ReadError)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadErrorStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadMsgNullStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    *recvBuf = nullptr;
    *recvLen = 0;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_MsgNull)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadMsgNullStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadLenTooSmallStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    MsgProto* msg = (MsgProto*)IdeXmalloc(sizeof(MsgProto));
    (void)memset_s(msg, sizeof(MsgProto), 0, sizeof(MsgProto));
    *recvBuf = msg;
    *recvLen = sizeof(MsgProto) - 1;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_LenTooSmallForProtoHeader)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadLenTooSmallStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadSliceLenMismatchStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t dataLen = 100;
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = dataLen + 10;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen;
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_SliceLenMismatch)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadSliceLenMismatchStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadDataLenTooSmallStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen - 1;
    MsgProto* msg = (MsgProto*)IdeXmalloc(protoHeaderLen + chunkHeaderLen);
    (void)memset_s(msg, protoHeaderLen + chunkHeaderLen, 0, protoHeaderLen + chunkHeaderLen);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = chunkHeaderLen - 1;
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_ProtoDataLenTooSmallForChunkHeader)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadDataLenTooSmallStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadBufLenExceedsStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t dataLen = 50;
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = chunkHeaderLen + dataLen;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen + 100;
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_BufLenExceedsChunkDataLen)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadBufLenExceedsStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

static int HdcReadValidDataStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t dataLen = 100;
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = chunkHeaderLen + dataLen;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen;
    chunk->isLastChunk = 1;
    chunk->offset = 0;
    chunk->flag = 0;
    strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "test_dump.bin");
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_ValidData)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead)
        .stubs()
        .will(invoke(HdcReadCtrlDataInStub))
        .then(invoke(HdcReadCtrlDataInStub))
        .then(invoke(HdcReadValidDataStub))
        .then(invoke(HdcReadCtrlEndStub));

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_ValidDataSendResponseFail)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse)
        .stubs()
        .will(returnValue(IDE_DAEMON_NONE_ERROR))
        .then(returnValue(IDE_DAEMON_UNKNOW_ERROR));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadValidDataStub));

    EXPECT_EQ(IDE_DAEMON_ERROR, adxDumpReceive.Process(handle, protoPtrs));
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_QueueFullAllResponse)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(false));
    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(HdcRead)
        .stubs()
        .will(invoke(HdcReadValidDataStub))
        .then(invoke(HdcReadValidDataStub))
        .then(invoke(HdcReadCtrlEndStub));

    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
}

// 有状态收包桩：首包未知 flag，次包结束消息。
// 不能用 .then(invoke()) 链——mockcpp 的 invoke 桩 isCompleted() 恒真，首个桩会被跳过。
static int g_unknownFlagReadCount = 0;
static int HdcReadUnknownFlagThenEndStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    ++g_unknownFlagReadCount;
    if (g_unknownFlagReadCount > 1) {
        return HdcReadCtrlEndStub(session, recvBuf, recvLen);
    }
    const uint32_t dataLen = 16U;
    const uint32_t totalSize = sizeof(MsgProto) + sizeof(DumpChunk) + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = sizeof(DumpChunk) + dataLen;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen;
    chunk->isLastChunk = 1U;
    chunk->offset = -1;
    chunk->flag = 99; // 本版未定义
    (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "");
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

static std::vector<MsgStatus> g_respStatuses;
static IdeErrorT RecordSendResponseStub(const CommHandle& handle, uint16_t type, uint16_t devId, MsgStatus status)
{
    (void)handle;
    (void)type;
    (void)devId;
    g_respStatuses.push_back(status);
    return IDE_DAEMON_NONE_ERROR;
}

// 分发层：未知 flag 按"已受理"返回 OK（而非 ERR），并把应答状态置为 NOT_SUPPORT。
// needSend 保持 true——应答由主流程统一发出；若返回 ERR，Receive 会提前 return，应答永远发不出去。
TEST_F(ADX_DUMP_RECEIVE_TEST, Dispatch_UnknownFlag_AcceptedWithNotSupport)
{
    AdxDumpReceive receiver;
    CommHandle handle = CreateHdcHandle();
    const uint32_t totalSize = sizeof(MsgProto) + sizeof(DumpChunk) + 16U;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = sizeof(DumpChunk) + 16U;
    SharedPtr<MsgProto> msgPtr(msg, IdeXfree);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msgPtr->data);
    chunk->bufLen = 16U;
    chunk->flag = 99;
    (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "");
    AdxDumpReceive::DumpResponse resp;

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msgPtr, *chunk, 0U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NOT_SUPPORT, resp.status);
    EXPECT_TRUE(resp.needSend);
}

// 收包层：未知 flag（对端比本包新，framing 完整、只是本版不认识其语义）——
// 必须回 NOT_SUPPORT 且继续收包，不得拆掉还完好的会话。
TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_UnknownFlag_RespondsNotSupportAndContinues)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);
    g_respStatuses.clear();
    g_unknownFlagReadCount = 0;

    MOCKER(AdxMsgProto::SendResponse).stubs().will(invoke(RecordSendResponseStub));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadUnknownFlagThenEndStub));

    // 返回 OK 即证明 continue 生效（返回 ERR 会结束本轮并关会话）
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
    ASSERT_EQ(2, g_unknownFlagReadCount); // 未知 flag 包 + 结束消息
    ASSERT_EQ(2U, g_respStatuses.size()); // 握手应答 + 未知 flag 应答
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, g_respStatuses[0]);
    EXPECT_EQ(MsgStatus::MSG_STATUS_NOT_SUPPORT, g_respStatuses[1]);
}

// CHECKSUPPORT 应答载荷抓取。
static uint64_t g_sentBitmap = 0;
static uint32_t g_sentLen = 0;
static MsgStatus g_sentStatus = MsgStatus::MSG_STATUS_NONE_ERROR;
static IdeErrorT RecordSendMsgDataStub(
    const CommHandle& handle, CmdClassT type, MsgStatus status, IdeSendBuffT data, uint32_t length)
{
    (void)handle;
    (void)type;
    g_sentStatus = status;
    g_sentLen = length;
    g_sentBitmap = 0;
    if (data != nullptr && length >= sizeof(uint64_t)) {
        (void)memcpy_s(&g_sentBitmap, sizeof(g_sentBitmap), data, sizeof(uint64_t));
    }
    return IDE_DAEMON_NONE_ERROR;
}

// 本版编译期支持位图（对应 adx_dump_receive.cpp 的 DUMP_SUPPORT_BIT_REQ_WITH_ID |
// DUMP_SUPPORT_BIT_REQ_WITH_OPINFO）。生产常量在 .cpp 匿名空间，UT 无法直接引用，
// 故在此单点镜像——新增能力位时只改这一处，断言随之演进。
constexpr uint64_t kCompileSupportedAbility = 0x3ULL;

// 能力位取首 8B：16B 载荷首尾内容不同，按末 8B 解析会回 0。
TEST_F(ADX_DUMP_RECEIVE_TEST, HandleCheckSupport_ReadsAbilityFromFront8Bytes)
{
    uint8_t payload[16] = {};
    const uint64_t requestAbility = kCompileSupportedAbility;
    (void)memcpy_s(payload, sizeof(payload), &requestAbility, sizeof(requestAbility)); // 尾部全 0
    CommHandle handle = CreateHdcHandle();
    AdxDumpReceive::DumpResponse resp;
    g_sentBitmap = 0xFFFFU;
    g_sentLen = 0;

    MOCKER(AdxMsgProto::SendMsgData).stubs().will(invoke(RecordSendMsgDataStub));

    EXPECT_EQ(IDE_DAEMON_OK, AdxDumpReceive().HandleCheckSupport(handle, payload, sizeof(payload), resp));
    EXPECT_EQ(requestAbility & kCompileSupportedAbility, g_sentBitmap); // 请求位 ∩ 编译期支持
    EXPECT_EQ(sizeof(uint64_t), g_sentLen);                             // 应答载荷是裸 8B 位图
    EXPECT_EQ(MsgStatus::MSG_STATUS_DUMP_SUPPORT, g_sentStatus);        // 走 data 应答而非 status 应答
    EXPECT_FALSE(resp.needSend);                                        // 本分支已自行应答
}

// 只有尾部有能力位时回 0，反向锚定首 8B 实现。
TEST_F(ADX_DUMP_RECEIVE_TEST, HandleCheckSupport_IgnoresTailBytes)
{
    uint8_t payload[16] = {};
    const uint64_t tailAbility = kCompileSupportedAbility;
    (void)memcpy_s(payload + sizeof(uint64_t), sizeof(tailAbility), &tailAbility, sizeof(tailAbility));
    CommHandle handle = CreateHdcHandle();
    AdxDumpReceive::DumpResponse resp;
    g_sentBitmap = 0xFFFFU;

    MOCKER(AdxMsgProto::SendMsgData).stubs().will(invoke(RecordSendMsgDataStub));

    EXPECT_EQ(IDE_DAEMON_OK, AdxDumpReceive().HandleCheckSupport(handle, payload, sizeof(payload), resp));
    EXPECT_EQ(0ULL, g_sentBitmap);
}

// 未知能力位不回：请求 0xFF 只回编译期支持集。
TEST_F(ADX_DUMP_RECEIVE_TEST, HandleCheckSupport_MasksUnknownBits)
{
    uint8_t payload[8] = {};
    const uint64_t requestAbility = 0xFFULL;
    (void)memcpy_s(payload, sizeof(payload), &requestAbility, sizeof(requestAbility));
    CommHandle handle = CreateHdcHandle();
    AdxDumpReceive::DumpResponse resp;

    MOCKER(AdxMsgProto::SendMsgData).stubs().will(invoke(RecordSendMsgDataStub));

    EXPECT_EQ(IDE_DAEMON_OK, AdxDumpReceive().HandleCheckSupport(handle, payload, sizeof(payload), resp));
    EXPECT_EQ(requestAbility & kCompileSupportedAbility, g_sentBitmap);
    EXPECT_NE(0ULL, g_sentBitmap); // 支持的位仍在（防止实现返回全 0 时用例"假通过"）
}

// 坏包：不应答且返回错误。
TEST_F(ADX_DUMP_RECEIVE_TEST, HandleCheckSupport_PayloadTooSmall)
{
    uint8_t payload[4] = {1, 2, 3, 4};
    CommHandle handle = CreateHdcHandle();
    AdxDumpReceive::DumpResponse resp;

    MOCKER(AdxMsgProto::SendMsgData).expects(never());

    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDumpReceive().HandleCheckSupport(handle, payload, sizeof(payload), resp));
    EXPECT_FALSE(resp.needSend);
}

// 应答发送失败：返回错误。
TEST_F(ADX_DUMP_RECEIVE_TEST, HandleCheckSupport_SendBitmapFailed)
{
    uint8_t payload[8] = {};
    const uint64_t requestAbility = kCompileSupportedAbility;
    (void)memcpy_s(payload, sizeof(payload), &requestAbility, sizeof(requestAbility));
    CommHandle handle = CreateHdcHandle();
    AdxDumpReceive::DumpResponse resp;

    MOCKER(AdxMsgProto::SendMsgData).stubs().will(returnValue(IDE_DAEMON_CHANNEL_ERROR));

    EXPECT_EQ(IDE_DAEMON_ERROR, AdxDumpReceive().HandleCheckSupport(handle, payload, sizeof(payload), resp));
    EXPECT_FALSE(resp.needSend);
}

static int HdcReadFileNameTooLongStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t dataLen = 1;
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = chunkHeaderLen + dataLen;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen;
    memset(chunk->fileName, 'a', MAX_FILE_PATH_LENGTH);
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

static int HdcReadFileNameMaxLengthStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    uint32_t protoHeaderLen = sizeof(MsgProto);
    uint32_t chunkHeaderLen = sizeof(DumpChunk);
    uint32_t dataLen = 1;
    uint32_t totalSize = protoHeaderLen + chunkHeaderLen + dataLen;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = chunkHeaderLen + dataLen;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    chunk->bufLen = dataLen;
    memset(chunk->fileName, 'a', MAX_FILE_PATH_LENGTH - 1);
    chunk->fileName[MAX_FILE_PATH_LENGTH - 1] = '\0';
    *recvBuf = msg;
    *recvLen = totalSize;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_FileNameRobustness)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(false));
    // mockcpp 的 invoke() stub 恒报告 isCompleted，.then() 链的首个 will() 在第一次调用时会被跳过，
    // 因此首个 stub 需重复注册一次（与 Receive_ValidData 的用法一致）
    MOCKER(HdcRead)
        .stubs()
        .will(invoke(HdcReadFileNameTooLongStub))
        .then(invoke(HdcReadFileNameTooLongStub))
        .then(invoke(HdcReadFileNameMaxLengthStub))
        .then(invoke(HdcReadCtrlEndStub));

    // fileName 无 '\0' 结尾（4096 全 'a'），拒绝该 chunk
    EXPECT_EQ(IDE_DAEMON_INVALID_PATH_ERROR, adxDumpReceive.Process(handle, protoPtrs));
    // fileName 恰好 MAX_FILE_PATH_LENGTH-1 长度且带 '\0' 结尾，正常走完收包流程
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
}

// SOC 直调老文件分片：文件名长度达到 MAX_FILE_PATH_LENGTH（无\0 结尾），
// ValidateDumpRequest 放行（非空）后由 strcpy_s 在 WriteFileChunkSync 内拒绝，覆盖文件名过长日志。
TEST_F(ADX_DUMP_RECEIVE_TEST, DispatchDirect_LegacyChunk_FileNameTooLong)
{
    const size_t longNameLen = MAX_FILE_PATH_LENGTH; // 4096：strcpy_s(4096) 必然截断失败
    std::string longName(longNameLen, 'a');
    IdeDumpChunk chunk = {};
    chunk.fileName = const_cast<char*>(longName.c_str());
    static uint8_t payload[4] = {1, 2, 3, 4};
    chunk.dataBuf = payload;
    chunk.bufLen = sizeof(payload);
    chunk.flag = IDE_DUMP_FILE_CHUNK;
    chunk.isLastChunk = 1U;
    chunk.offset = -1;
    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    // DispatchDirect 内 RecordDumpDataToDisk 不会执行到（strcpy_s 先失败）
    // BuildDumpChunkMsg 对无\0 结尾的长文件名直接返回 INVALID_PATH_ERROR(4)，
    // 不会进入 DispatchDirect/WriteFileChunkSync——该入口的过长文件名分支由 Build 侧统一拦截。
    const int32_t ret = AdumpHandleDumpRequest(&chunk);
    EXPECT_EQ(IDE_DAEMON_INVALID_PATH_ERROR, ret);
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Receive_NotInited)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = false;
    CommHandle handle = CreateHdcHandle();
    SharedPtr<MsgProto> protoPtrs = CreateMsgProto(MsgType::MSG_CTRL, MsgStatus::MSG_STATUS_HAND_SHAKE);

    MOCKER(AdxMsgProto::SendResponse).stubs().will(returnValue(IDE_DAEMON_NONE_ERROR));
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Process(handle, protoPtrs));
}

TEST_F(ADX_DUMP_RECEIVE_TEST, Terminate)
{
    AdxDumpReceive adxDumpReceive;
    adxDumpReceive.init_ = true;
    CommHandle handle = CreateHdcHandle();
    adxDumpReceive.StoreSession(0, &handle);
    adxDumpReceive.Terminate();
    EXPECT_EQ(IDE_DAEMON_OK, adxDumpReceive.Terminate());
}
// ── BuildDumpFileName 直测（目录层拼装/消毒/守卫）──
// 落盘名助手从匿名空间提为具名（adx_dump_file_name_internal.h），供本组用例直测：
// 分层（modelName/modelId/stepId 有则加、未下发不加）、消毒字符集对齐 aicpu
// ReplaceStringElem、NAME_MAX 255 整层放弃；stepId 层的 dumpNumber 公式与 D2H 失败不加层分支
// （TryAppendStepDir：device 三地址经 DumpMemory::CopyTensorData 读取，UT 以桩替代 D2H）。
#include "adx_dump_file_name_internal.h"
#include "dump_memory.h"

// stepId 层读取桩的回填队列（桩函数见下方 CopyStepIdValuesStub），fixture 负责清空。
static std::vector<uint64_t> g_stepIdStubValues;

// 本组用例读写进程级的落盘目录：fixture 在用例前后设值/还原（进入前的值），TearDown 并统一
// verify + reset 桩状态——后续用例的兜底分支仍可达，也不会带着上一个用例的桩跑。
class ADX_DUMP_FILE_NAME_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        savedPath_ = DumpOpCache::GetConfiguredDumpPath();
        DumpOpCache::SetConfiguredDumpPath("/tmp/adx_ut_dump");
        g_stepIdStubValues.clear();
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        DumpOpCache::SetConfiguredDumpPath(savedPath_);
        g_stepIdStubValues.clear();
    }

private:
    std::string savedPath_;
};

static DumpOpCache::Entry MakeEntryForName()
{
    DumpOpCache::Entry entry{};
    entry.taskId = 7U;
    entry.streamId = 3U;
    entry.deviceId = 1U;
    entry.opType = "Add";
    entry.opName = "add_op";
    return entry;
}

// 基线：无任何 model 层下发——目录只有 deviceId 一层，数字段严格 3 段。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_NoModelLayers)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    const std::string name = BuildDumpFileName(entry);
    // 布局：/tmp/adx_ut_dump/1/Add.add_op.7.3.<us 时间戳>——数字段恰 3 段（taskId/streamId/时间戳）
    EXPECT_NE(std::string::npos, name.find("Add.add_op.7.3."));
    EXPECT_NE(std::string::npos, name.find("/1/Add.add_op."));
}

// modelName 下发：加 modelName 层，'.'与空格按 aicpu 字符集消毒（"net.v2 model" → net_v2_model）。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_ModelNameSanitized)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = "net.v2 model";
    const std::string name = BuildDumpFileName(entry);
    EXPECT_NE(std::string::npos, name.find("/1/net_v2_model/Add.add_op."));
}

// modelId 下发：modelId 层在 modelName 层之内；4294967295（旧值哨兵）真值也加层。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_ModelIdLayer)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = "net";
    entry.hasModelId = true;
    entry.modelId = 4294967295U; // 0xFFFFFFFF：按布尔判层，真值照常加层
    const std::string name = BuildDumpFileName(entry);
    EXPECT_NE(std::string::npos, name.find("/1/net/4294967295/Add.add_op."));
}

// 目录穿越防御由字符替换承担：'.'、'/'、'\\' 一律替换，modelName 无法引入 ".." 或路径分隔符。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_PathCharsReplaced)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = "..a\\..b";
    const std::string name = BuildDumpFileName(entry);
    // 目录层只剩一个：消毒后的 modelName 紧邻 deviceId 层与文件名
    EXPECT_NE(std::string::npos, name.find("/1/__a___b/Add.add_op."));
    EXPECT_EQ(std::string::npos, name.find(".."));
}

// modelName 超 255：整层放弃（不截断），其余层不受影响。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_OverlongNameDropped)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = std::string(256U, 'x');
    const std::string name = BuildDumpFileName(entry);
    EXPECT_EQ(std::string::npos, name.find("xxx"));
    EXPECT_NE(std::string::npos, name.find("/1/Add.add_op."));
}

// stepId 层读取桩：模拟 D2H，按调用顺序回填预置值（stepId / iterPerLoop / loopCond 各取一值）。
// 返回 malloc 缓冲——与 HOST_RT_MEMORY_GUARD → DumpMemory::FreeHost → rtFreeHost(free) 的释放路径配对。
static void* CopyStepIdValuesStub(const void* addr, uint64_t size, uint32_t devId, bool byWorker)
{
    (void)addr;
    (void)devId;
    (void)byWorker;
    if (size != sizeof(uint64_t) || g_stepIdStubValues.empty()) {
        return nullptr;
    }
    const uint64_t value = g_stepIdStubValues.front();
    g_stepIdStubValues.erase(g_stepIdStubValues.begin());
    void* buf = std::malloc(sizeof(uint64_t));
    if (buf != nullptr) {
        (void)memcpy_s(buf, sizeof(uint64_t), &value, sizeof(uint64_t));
    }
    return buf;
}

// stepId 层：三个地址下发 → dumpNumber = stepId * (iterPerLoop + 1) + loopCond，落在 modelId 层之内。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_StepIdLayerFormula)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = "net";
    entry.hasModelId = true;
    entry.modelId = 1U;
    // 地址值仅作标识（桩按调用顺序回填）；公式 3 * (2 + 1) + 1 = 10
    entry.stepIdAddr = 4096U;
    entry.iterPerLoopAddr = 8192U;
    entry.loopCondAddr = 12288U;
    g_stepIdStubValues = {3U, 2U, 1U};
    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).expects(exactly(3)).will(invoke(CopyStepIdValuesStub));
    const std::string name = BuildDumpFileName(entry);
    EXPECT_NE(std::string::npos, name.find("/1/net/1/10/Add.add_op."));
}

// stepId 层：iterPerLoop / loopCond 地址未下发时按 0 参与公式（aicpu 同款）。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_StepIdLayerMissingAuxAddrs)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.stepIdAddr = 4096U;
    // 7 * (0 + 1) + 0 = 7：只有 stepId 一次读取
    g_stepIdStubValues = {7U};
    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).expects(exactly(1)).will(invoke(CopyStepIdValuesStub));
    const std::string name = BuildDumpFileName(entry);
    EXPECT_NE(std::string::npos, name.find("/1/7/Add.add_op."));
}

// stepId 层 D2H 失败：不加 step 层 + WARN，modelName/modelId 层与文件名不受影响。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_StepIdLayerDroppedOnD2HFailure)
{
    DumpOpCache::Entry entry = MakeEntryForName();
    entry.modelName = "net";
    entry.hasModelId = true;
    entry.modelId = 1U;
    entry.stepIdAddr = 4096U;
    entry.iterPerLoopAddr = 8192U;
    entry.loopCondAddr = 12288U;
    // atLeast(1)：step 层确实尝试过读取（否则"从未拼 step 层"的回归也会让本用例通过）
    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).expects(atLeast(1)).will(returnValue(static_cast<void*>(nullptr)));
    const std::string name = BuildDumpFileName(entry);
    // step 层未追加，且紧随其后即文件名：modelName/modelId 层与文件名不受影响
    EXPECT_NE(std::string::npos, name.find("/1/net/1/Add.add_op."));
}

// 进出作用域时把 AdxDumpRecord 的记录目录还原为构造时的值。
class RecordPathRestore {
public:
    RecordPathRestore() : savedPath_(AdxDumpRecord::Instance().GetDumpPath()) {}
    ~RecordPathRestore() { AdxDumpRecord::Instance().SetDumpPath(savedPath_); }

private:
    std::string savedPath_;
};

// 兜底分支：未配置落盘目录时退回 AdxDumpRecord 的记录临时目录，文件名以其为前缀。
TEST_F(ADX_DUMP_FILE_NAME_TEST, BuildDumpFileName_FallbackToRecordPath)
{
    // 记录目录同为进程级状态：守卫对象在析构时还原（断言失败也不留给后续用例）；配置目录由 TearDown 还原
    RecordPathRestore recordPathRestore;
    AdxDumpRecord::Instance().SetDumpPath("/tmp/adx_ut_record/");
    DumpOpCache::SetConfiguredDumpPath("");
    DumpOpCache::Entry entry = MakeEntryForName();
    const std::string name = BuildDumpFileName(entry);
    EXPECT_EQ(0U, name.find("/tmp/adx_ut_record/1/Add.add_op."));
}

// ---------------------------------------------------------------------------
// 分发入口的设备号由调用方传入
// 设备侧组装 dump 数据消息时把包头里的设备号固定填 0，不可用；EP 路径由 Receive 传握手消息里的
// 连接设备号（PrepareComponentProcess 按 HDC session 属性覆写过），SOC 直调无连接可查、传包头值。
// 以下用例直接给 Dispatch 传设备号，看（设备号, 流号, 任务号）反查是否命中。
// ---------------------------------------------------------------------------
// 拷贝桩（CopyTensorData 的入参全按值，mockcpp 的 invoke 可用）：记下调用方要求的尺寸与设备号。
// 返回值按 HOST_RT_MEMORY_GUARD -> DumpMemory::FreeHost -> rtFreeHost(free) 的释放路径配对，用 malloc 缓冲。
static size_t g_lastCopySize = 0U;
static uint32_t g_lastCopyDevId = 0xFFFFFFFFU;

static void* CopyCaptureStub(const void* src, uint64_t size, uint32_t devId, bool byWorker)
{
    (void)src;
    (void)byWorker;
    g_lastCopySize = static_cast<size_t>(size);
    g_lastCopyDevId = devId;
    return std::malloc(static_cast<size_t>(size));
}

class ADX_DUMP_SESSION_DEVID_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        savedPath_ = DumpOpCache::GetConfiguredDumpPath();
        DumpOpCache::SetConfiguredDumpPath("/tmp/adx_ut_dump");
        DumpOpCache::SetConfiguredDumpMode(0U); // 不按 dump_mode 过滤 tensor
        DumpOpCache::Instance().Clear();
        DumpOpCache::BumpEpoch();
        g_lastCopySize = 0U;
        g_lastCopyDevId = 0xFFFFFFFFU;
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        DumpOpCache::SetConfiguredDumpPath(savedPath_);
        DumpOpCache::SetConfiguredDumpMode(0U);
        DumpOpCache::Instance().Clear();
    }

    // 登记一条 (deviceId, streamId=61, taskId=85) 的算子。tensorSize=0 表示不含 tensor：
    // 命中后只把文件头入队；非 0 时附加一个 INPUT tensor，命中后会走一次拷贝。
    static void RegisterOp(uint32_t deviceId, const std::string& opName, size_t tensorSize = 0U)
    {
        DumpOpCache::Entry entry{};
        entry.deviceId = deviceId;
        entry.streamId = 61U;
        entry.taskId = 85U;
        entry.opType = "Add";
        entry.opName = opName;
        if (tensorSize != 0U) {
            TensorInfo tensor{};
            tensor.type = TensorType::INPUT;
            tensor.tensorSize = tensorSize;
            // 地址只作标识：拷贝走桩，不解引用
            tensor.tensorAddr = reinterpret_cast<int64_t*>(static_cast<uintptr_t>(0x1000U));
            entry.tensorInfos.emplace_back(tensor);
        }
        DumpOpCache::Instance().Register(entry);
    }

    static CommHandle MakeHdcHandle(OptHandle session)
    {
        CommHandle handle;
        handle.type = OptType::COMM_HDC;
        handle.session = session;
        return handle;
    }

    // 带 ID 请求的 data 消息：8 字节载荷 = streamId + taskId，包头设备号由调用方指定
    static SharedPtr<MsgProto> MakeWithIdMsg(uint32_t msgDevId, uint32_t streamId = 61U, uint32_t taskId = 85U)
    {
        const uint32_t total = sizeof(MsgProto) + sizeof(DumpChunk) + 8U;
        MsgProto* msg = (MsgProto*)IdeXmalloc(total);
        (void)memset_s(msg, total, 0, total);
        msg->msgType = MsgType::MSG_DATA;
        msg->devId = static_cast<uint16_t>(msgDevId);
        msg->sliceLen = sizeof(DumpChunk) + 8U;
        DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
        (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "dump_data_with_id");
        chunk->bufLen = 8U;
        chunk->isLastChunk = 1U;
        chunk->flag = IDE_DUMP_REQ_WITH_ID;
        (void)memcpy_s(chunk->dataBuf, chunk->bufLen, &streamId, sizeof(streamId));
        (void)memcpy_s(chunk->dataBuf + sizeof(streamId), sizeof(taskId), &taskId, sizeof(taskId));
        return SharedPtr<MsgProto>(msg, IdeXfree);
    }

private:
    std::string savedPath_;
};

// 多卡：算子登记在设备 1，传入的连接设备号也是 1，而消息包头是设备侧填的 0——按传入值反查，命中
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_UsesGivenConnectionDevId)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x51);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    // 命中后走 CopyTensorsAndEnqueue：无 tensor，只把文件头入队一次
    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 包头设备号不参与反查：哪怕写成一个登记表里不存在的值，仍按传入的设备号命中
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_PacketDevIdIgnored)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x52);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(5U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 传入设备号与包头一致（设备侧将来回填真实值）时结果不变
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_PacketDevIdEqualsGiven_SameResult)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x53);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(1U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 不串卡：设备 0 与设备 1 各登记一条流号、任务号相同的算子（tensor 尺寸不同）。
// 传入设备号是 1——被拷贝的必须是设备 1 那条（尺寸 32），且拷贝也按设备 1 走。
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_SameKeysOnTwoDevices_TakesGivenDevId)
{
    RegisterOp(0U, "add_op_dev0", 16U);
    RegisterOp(1U, "add_op_dev1", 32U);
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x54);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).stubs().will(invoke(CopyCaptureStub));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(32U, g_lastCopySize); // 设备 1 的登记条目
    EXPECT_EQ(1U, g_lastCopyDevId); // 拷贝也按设备 1 走
}

// 分片缓冲容量按本条请求实际需要计算，并封顶一片：整块预留会让每条请求都付一次
// 128MB 清零（实测 30.9ms/条），而本用例每条只有 99B。
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, CalcChunkBufferSize_ExactAndCapped)
{
    const std::string protoBuf("protoBuf-16Bytes"); // 恰 16 字节，与下方注释一致
    TensorInfo input{};
    input.type = TensorType::INPUT;
    input.tensorSize = 16U;
    TensorInfo skipped{};
    skipped.type = TensorType::WORKSPACE; // 非 INPUT/OUTPUT 不计入
    skipped.tensorSize = 4096U;
    std::vector<TensorInfo> tensors{input, skipped};

    // 精确值：8B protoSize + proto.size() + 16B tensor（WORKSPACE 条目不计入）
    EXPECT_EQ(
        static_cast<size_t>(sizeof(uint64_t) + protoBuf.size() + 16U),
        AdxDumpReceive::CalcChunkBufferSize(protoBuf, tensors));

    // 无 tensor：只有文件头
    EXPECT_EQ(
        static_cast<size_t>(sizeof(uint64_t) + protoBuf.size()), AdxDumpReceive::CalcChunkBufferSize(protoBuf, {}));

    // 封顶：单个超大 tensor 不超过一片
    TensorInfo huge{};
    huge.type = TensorType::OUTPUT;
    huge.tensorSize = static_cast<size_t>(128U) * 1024U * 1024U;
    EXPECT_EQ(static_cast<size_t>(128U) * 1024U * 1024U, AdxDumpReceive::CalcChunkBufferSize(protoBuf, {huge}));

    // 不溢出：多个镜界尺寸只加到上限即停
    huge.tensorSize = static_cast<size_t>(-1);
    EXPECT_EQ(static_cast<size_t>(128U) * 1024U * 1024U, AdxDumpReceive::CalcChunkBufferSize(protoBuf, {huge, huge}));
}

// 传入设备号为 0（SOC 直调形态只能拿到包头值）而条目只登记在设备 1：按未命中应答
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_GivenDevIdZero_Misses)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x55);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 0U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status);
}

// 分发层：flag=REQ_WITH_OPINFO 必须进分支4（proto 解析失败则回落老分片）。
// 载荷用全 0 字节——protobuf 首字节 tag=0 非法，解析必然失败，正好锚定"回落"这一条：
// resp 状态被回落段复位为 NONE_ERROR，且老分片路径完成入队。
TEST_F(ADX_DUMP_RECEIVE_TEST, Dispatch_ReqWithOpInfo_RoutesToFallback)
{
    AdxDumpReceive receiver;
    CommHandle handle = CreateHdcHandle();
    const uint32_t totalSize = sizeof(MsgProto) + sizeof(DumpChunk) + 8U;
    MsgProto* msg = (MsgProto*)IdeXmalloc(totalSize);
    (void)memset_s(msg, totalSize, 0, totalSize);
    msg->msgType = MsgType::MSG_DATA;
    msg->sliceLen = sizeof(DumpChunk) + 8U;
    SharedPtr<MsgProto> msgPtr(msg, IdeXfree);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msgPtr->data);
    chunk->bufLen = 8U;
    chunk->isLastChunk = 1U;
    chunk->flag = IDE_DUMP_REQ_WITH_OPINFO;
    (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "dump_opinfo_legacy");
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msgPtr, *chunk, 0U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_TRUE(resp.needSend);
}

// SOC 直调老文件分片成功路径：校验 → 组包 → DispatchDirect 分发 → 入队，
// 同步语义按应答状态折算为 OK（SOC 无应答通路，不发应答只记日志）。
TEST_F(ADX_DUMP_RECEIVE_TEST, DispatchDirect_LegacyChunk_QueueOk)
{
    static uint8_t payload[4] = {1, 2, 3, 4};
    IdeDumpChunk chunk = {};
    chunk.fileName = const_cast<char*>("soc_direct_file_chunk");
    chunk.dataBuf = payload;
    chunk.bufLen = sizeof(payload);
    chunk.flag = IDE_DUMP_FILE_CHUNK;
    chunk.isLastChunk = 1U;
    chunk.offset = -1;
    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_NONE_ERROR, AdumpHandleDumpRequest(&chunk));
}

// 非法条目（addr 空 + size>0）：走 AppendZeroPlaceholder 补零占位。
static void RegisterOpNullAddr(uint32_t deviceId, size_t tensorSize)
{
    DumpOpCache::Entry entry{};
    entry.deviceId = deviceId;
    entry.streamId = 61U;
    entry.taskId = 85U;
    entry.opType = "Add";
    entry.opName = "add_op_null_addr";
    TensorInfo tensor{};
    tensor.type = TensorType::INPUT;
    tensor.tensorSize = tensorSize;
    tensor.tensorAddr = nullptr;
    entry.tensorInfos.emplace_back(tensor);
    DumpOpCache::Instance().Register(entry);
}

// 占位写入恰填满分片 → 尾片冲刷失败（队列满）→ 整条请求按队列满应答。
// tensorSize 取 16：分片缓冲 = 8B protoSize + proto + 16，占位正好顶到片尾触发带 isLast 的冲刷。
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_ZeroPlaceholderFlushFail_ReportsQueueFull)
{
    RegisterOpNullAddr(1U, 16U);
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x57);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(false));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_CACHE_FULL_ERROR, resp.status);
}

// 拷贝写入恰填满分片 → 尾片冲刷失败（队列满）→ 同上按队列满应答（失败点已记 ERROR，
// 条目定位日志在此补一条）。
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_TensorFlushFail_ReportsQueueFull)
{
    RegisterOp(1U, "add_op_dev1", 16U);
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x58);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).stubs().will(invoke(CopyCaptureStub));
    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(false));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, 1U, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_CACHE_FULL_ERROR, resp.status);
}

// 收包层锚定设备号来源：Receive 传给 Dispatch 的必须是握手消息（proto）的设备号，
// 而不是数据包自身包头里的值（设备侧恒填 0）。这里握手设备号=1、包头=0、条目登记在
// 设备 1——若 Receive 取包头，反查 MISS 会回 MEMORY_ERROR。
static int g_devIdWiringReadCount = 0;
static int HdcReadWithIdThenEndStub(HDC_SESSION session, IdeRecvBuffT recvBuf, IdeI32Pt recvLen)
{
    if (++g_devIdWiringReadCount > 1) {
        return HdcReadCtrlEndStub(session, recvBuf, recvLen);
    }
    const uint32_t total = sizeof(MsgProto) + sizeof(DumpChunk) + 8U;
    MsgProto* msg = (MsgProto*)IdeXmalloc(total);
    (void)memset_s(msg, total, 0, total);
    msg->msgType = MsgType::MSG_DATA;
    msg->devId = 0U; // 包头：设备侧填的固定值
    msg->sliceLen = sizeof(DumpChunk) + 8U;
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "dump_data_with_id");
    chunk->bufLen = 8U;
    chunk->isLastChunk = 1U;
    chunk->flag = IDE_DUMP_REQ_WITH_ID;
    const uint32_t streamId = 61U;
    const uint32_t taskId = 85U;
    (void)memcpy_s(chunk->dataBuf, chunk->bufLen, &streamId, sizeof(streamId));
    (void)memcpy_s(chunk->dataBuf + sizeof(streamId), sizeof(taskId), &taskId, sizeof(taskId));
    *recvBuf = msg;
    *recvLen = total;
    return IDE_DAEMON_OK;
}

TEST_F(ADX_DUMP_SESSION_DEVID_TEST, Receive_PassesHandshakeDevIdToDispatch)
{
    RegisterOp(1U, "add_op_dev1"); // 只登记在设备 1
    AdxDumpReceive receiver;
    receiver.init_ = true;
    CommHandle handle = MakeHdcHandle(0x56);
    // 握手消息：设备号 1（Receive 传给 Dispatch 的设备号唯一来源）
    MsgProto* hs = (MsgProto*)IdeXmalloc(sizeof(MsgProto));
    (void)memset_s(hs, sizeof(MsgProto), 0, sizeof(MsgProto));
    hs->msgType = MsgType::MSG_CTRL;
    hs->status = MsgStatus::MSG_STATUS_HAND_SHAKE;
    hs->reqType = 1U;
    hs->devId = 1U;
    SharedPtr<MsgProto> handshake(hs, IdeXfree);
    g_respStatuses.clear();
    g_devIdWiringReadCount = 0;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
    MOCKER(AdxMsgProto::SendResponse).stubs().will(invoke(RecordSendResponseStub));
    MOCKER(HdcRead).stubs().will(invoke(HdcReadWithIdThenEndStub));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Process(handle, handshake));
    ASSERT_EQ(2U, g_respStatuses.size());                           // 握手应答 + REQ_WITH_ID 应答
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, g_respStatuses[0]);
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, g_respStatuses[1]); // 反查命中（设备号取自信道握手）
}

// ---------------------------------------------------------------------------
// ResolveSlotAddress：分支3 args 槽地址解引用。判定矩阵 = needResolveAddr × addrType
// （TRADITIONAL/RAW/NOTILING）+ 读失败/槽 0/WORKSPACE 兜底。从 Dispatch 入口驱动分支3 全链，
// 只桩 CopyTensorData 与 RecordDumpDataToQueue。桩按 size 分流：8=读槽（回填 g_slotContent）、
// 1024=描述符读取、其余=数据拷贝（只记源与长度）；tensor 尺寸恒用 16 避免与 8 撞型。
// 返回值契约：可解 tensor 全部解出 → NONE_ERROR；任一解引用失败 → MEMORY_ERROR 且整条请求不落盘
// （不写半份/零填充文件），故失败用例断言 MEMORY_ERROR + 零数据拷贝。
// ---------------------------------------------------------------------------
static constexpr uintptr_t RESOLVE_TEST_SLOT_ADDR = 0x1000U; // 登记的槽地址标识
static constexpr uintptr_t RESOLVE_TEST_DESC_ADDR = 0x3000U; // 槽内解出的描述符地址
static constexpr uintptr_t RESOLVE_TEST_DATA_ADDR = 0x2000U; // 描述符/槽内解出的数据地址
static constexpr size_t RESOLVE_TEST_DESC_SIZE = 1024U;      // RuntimeTensorDesc 总长（aicpu ABI）
static int g_slotReadCount = 0;                              // 8B 解引用读槽次数
static int g_descReadCount = 0;                              // 1024B 描述符读取次数
static int g_dataCopyCount = 0;                              // 数据拷贝次数
static const void* g_lastSlotReadSrc = nullptr;              // 解引用读的源（应为槽地址）
static const void* g_lastDataCopySrc = nullptr;              // 数据拷贝的源（应为解出地址）
static size_t g_lastDataCopySize = 0U;                       // 数据拷贝的长度（NOTILING 重算 size）
static uintptr_t g_slotContent = RESOLVE_TEST_DESC_ADDR;     // 槽内容（TRADITIONAL 场景改填数据地址）
static bool g_slotReadFail = false;                          // 读槽桩失败开关
static bool g_descReadFail = false;                          // 描述符读取桩失败开关
static uintptr_t g_descDataAddr = RESOLVE_TEST_DATA_ADDR;    // 描述符 dataAddr 字段
static int64_t g_descDtype = 1LL;                            // 描述符 dtype（默认 DT_FLOAT16）
static int64_t g_descDimNum = 2LL;                           // 描述符 shape[0]（shape[1]=4、shape[2]=1024）
static std::vector<int64_t> g_descDims = {4LL, 1024LL};      // 描述符 shape[1..dimNum]（默认 4 × 1024）
static int64_t g_originDimNum = 0LL;                         // 描述符 originalShape[0]（默认未填）
static std::vector<int64_t> g_descOriginDims = {};           // 描述符 originalShape[1..originDimNum]
// >0 时第 N 次读槽失败（多 tensor 部分成功场景）
static int g_slotFailOnRead = 0;

static void ResetResolveStub()
{
    g_slotReadCount = 0;
    g_descReadCount = 0;
    g_dataCopyCount = 0;
    g_lastSlotReadSrc = nullptr;
    g_lastDataCopySrc = nullptr;
    g_lastDataCopySize = 0U;
    g_slotContent = RESOLVE_TEST_DESC_ADDR;
    g_slotReadFail = false;
    g_descReadFail = false;
    g_descDataAddr = RESOLVE_TEST_DATA_ADDR;
    g_descDtype = 1LL;
    g_descDimNum = 2LL;
    g_descDims = {4LL, 1024LL};
    g_originDimNum = 0LL;
    g_descOriginDims.clear();
    g_slotFailOnRead = 0;
}

static void* CopyResolveStub(const void* src, uint64_t size, uint32_t devId, bool byWorker)
{
    (void)devId;
    (void)byWorker;
    if (size == sizeof(uint64_t)) { // 解引用读槽：回填槽内容
        ++g_slotReadCount;
        g_lastSlotReadSrc = src;
        if (g_slotReadFail || ((g_slotFailOnRead > 0) && (g_slotReadCount == g_slotFailOnRead))) {
            return nullptr;
        }
        void* buf = std::malloc(sizeof(uint64_t));
        if (buf != nullptr) {
            const uint64_t content = static_cast<uint64_t>(g_slotContent);
            (void)memcpy_s(buf, sizeof(uint64_t), &content, sizeof(content));
        }
        return buf;
    }
    if (size == RESOLVE_TEST_DESC_SIZE) { // RuntimeTensorDesc 读取：按桩参数拼最小描述符
        ++g_descReadCount;
        if (g_descReadFail) {
            return nullptr;
        }
        uint8_t* buf = static_cast<uint8_t*>(std::calloc(RESOLVE_TEST_DESC_SIZE, 1U));
        if (buf == nullptr) {
            return nullptr;
        }
        const uint64_t dataAddr = static_cast<uint64_t>(g_descDataAddr);
        (void)memcpy_s(buf, sizeof(uint64_t), &dataAddr, sizeof(dataAddr));            // dataAddr（偏移 0）
        (void)memcpy_s(buf + 16U, sizeof(int64_t), &g_descDtype, sizeof(g_descDtype)); // dtype（偏移 16）
        int64_t shape[33] = {0};
        shape[0] = g_descDimNum;
        for (size_t i = 0U; (i < g_descDims.size()) && (i + 1U < 33U); ++i) {
            shape[i + 1U] = g_descDims[i];
        }
        (void)memcpy_s(buf + 24U, sizeof(shape), shape, sizeof(shape)); // shape（偏移 24）
        // originalShape 紧随 shape：24 + 33×8 = 288
        int64_t originShape[33] = {0};
        originShape[0] = g_originDimNum;
        for (size_t i = 0U; (i < g_descOriginDims.size()) && (i + 1U < 33U); ++i) {
            originShape[i + 1U] = g_descOriginDims[i];
        }
        (void)memcpy_s(buf + 288U, sizeof(originShape), originShape, sizeof(originShape));
        return buf;
    }
    ++g_dataCopyCount; // 数据拷贝：只记源与长度，内容随意
    g_lastDataCopySrc = src;
    g_lastDataCopySize = static_cast<size_t>(size);
    return std::malloc(static_cast<size_t>(size));
}

class ADX_DUMP_RESOLVE_SLOT_TEST : public testing::Test {
protected:
    virtual void SetUp()
    {
        savedPath_ = DumpOpCache::GetConfiguredDumpPath();
        DumpOpCache::SetConfiguredDumpPath("/tmp/adx_ut_dump");
        DumpOpCache::SetConfiguredDumpMode(0U); // 不按 dump_mode 过滤 tensor
        DumpOpCache::Instance().Clear();
        DumpOpCache::BumpEpoch();
        ResetResolveStub();
    }

    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
        DumpOpCache::SetConfiguredDumpPath(savedPath_);
        DumpOpCache::SetConfiguredDumpMode(0U);
        DumpOpCache::Instance().Clear();
    }

    // 登记一条 (dev=1, stream=61, task=85)：needResolve 控制是否解地址，addrType 按用例指定，
    // tensorAddr 统一用 SLOT_ADDR。
    static void RegisterOp(
        bool needResolve, const std::string& modelName, AddressType addrType, TensorType type = TensorType::INPUT,
        size_t tensorSize = 16U, bool nullAddr = false)
    {
        TensorInfo tensor{};
        tensor.type = type;
        tensor.tensorSize = tensorSize;
        tensor.tensorAddr =
            nullAddr ? nullptr : reinterpret_cast<int64_t*>(static_cast<uintptr_t>(RESOLVE_TEST_SLOT_ADDR));
        tensor.addrType = addrType;
        RegisterEntry(needResolve, modelName, {tensor});
    }

    // 多 tensor 登记：用于验证"任一解失败即整条放弃"的原子性契约与跳过规则。
    static void RegisterEntry(bool needResolve, const std::string& modelName, const std::vector<TensorInfo>& tensors)
    {
        DumpOpCache::Entry entry{};
        entry.deviceId = 1U;
        entry.streamId = 61U;
        entry.taskId = 85U;
        entry.opType = "Add";
        entry.opName = "add_op";
        entry.modelName = modelName;
        entry.needResolveAddr = needResolve;
        entry.tensorInfos = tensors;
        DumpOpCache::Instance().Register(entry);
    }

    // 带 ID 请求（消息设备号 1；不登记连接，走消息设备号反查，命中设备 1 条目）
    static SharedPtr<MsgProto> MakeResolveWithIdMsg()
    {
        const uint32_t streamId = 61U;
        const uint32_t taskId = 85U;
        const uint32_t total = sizeof(MsgProto) + sizeof(DumpChunk) + 8U;
        MsgProto* msg = (MsgProto*)IdeXmalloc(total);
        (void)memset_s(msg, total, 0, total);
        msg->msgType = MsgType::MSG_DATA;
        msg->devId = 1U;
        msg->sliceLen = sizeof(DumpChunk) + 8U;
        DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
        (void)strcpy_s(chunk->fileName, MAX_FILE_PATH_LENGTH, "dump_data_with_id");
        chunk->bufLen = 8U;
        chunk->isLastChunk = 1U;
        chunk->flag = IDE_DUMP_REQ_WITH_ID;
        (void)memcpy_s(chunk->dataBuf, chunk->bufLen, &streamId, sizeof(streamId));
        (void)memcpy_s(chunk->dataBuf + sizeof(streamId), sizeof(taskId), &taskId, sizeof(taskId));
        return SharedPtr<MsgProto>(msg, IdeXfree);
    }

    // 公共动作：桩好 D2H 与落盘队列后 Dispatch 一条带 ID 请求（走分支3 全链）
    static void DispatchWithId(AdxDumpReceive::DumpResponse& resp)
    {
        AdxDumpReceive receiver;
        SharedPtr<MsgProto> msg = MakeResolveWithIdMsg();
        DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
        CommHandle handle;
        handle.type = OptType::COMM_HDC;
        handle.session = static_cast<OptHandle>(0x61);
        MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
        MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).stubs().will(invoke(CopyResolveStub));
        ASSERT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, msg->devId, resp));
    }

private:
    std::string savedPath_;
};

// GE 线 + TRADITIONAL：读槽恰 1 次（源=槽地址），数据拷贝源 = 解出的真实地址（先解后拷）
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Traditional_DerefOnce)
{
    g_slotContent = RESOLVE_TEST_DATA_ADDR; // TRADITIONAL：槽内直接是数据地址
    RegisterOp(true, "net", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(g_lastSlotReadSrc));
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(16U, g_lastDataCopySize); // 登记 16B 直拷：TRADITIONAL/RAW 不动 size
    EXPECT_EQ(RESOLVE_TEST_DATA_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
}

// 场景判据是显式标记而非 modelName 非空：GE WithCfg 允许空 model 名——此类条目同样要解
// （按值判会漏解，正是 needResolveAddr 标记要堵的洞）
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_FlagGoverns_EmptyModelNameStillResolves)
{
    g_slotContent = RESOLVE_TEST_DATA_ADDR;
    RegisterOp(true, "", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(16U, g_lastDataCopySize); // 登记 16B 直拷：TRADITIONAL/RAW 不动 size
    EXPECT_EQ(RESOLVE_TEST_DATA_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
}

// 反向契约：非 WithCfg 线登记（单算子），即使 modelName 非空也不解——判据只认标记位
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_FlagGoverns_NameWithoutFlagSkips)
{
    RegisterOp(false, "net", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(16U, g_lastDataCopySize); // 登记 16B 直拷：TRADITIONAL/RAW 不动 size
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
}

// 单算子线（无标记 + 历史填值 TRADITIONAL 但实为裸地址）：场景层整体不解，直拷登记地址
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_SingleOpLine_NoDeref)
{
    RegisterOp(false, "", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(16U, g_lastDataCopySize); // 登记 16B 直拷：TRADITIONAL/RAW 不动 size
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
}

// GE 线 + RAW（GE 特殊场景：槽优化的地址登记）：解 0 次，直拷登记地址
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Raw_NoDeref)
{
    RegisterOp(true, "net", AddressType::RAW);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(16U, g_lastDataCopySize); // 登记 16B 直拷：TRADITIONAL/RAW 不动 size
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
}

// GE 线 + NOTILING：槽 → 描述符 → 真实地址/size 双解。dtype=fp16、shape=[4,1024] →
// size = 2×4096 = 8192；数据拷贝源 = 描述符 dataAddr，长度用重算后的 8192（非登记的 16）。
// 登记 size 按 GE 的 max-shape 口径给 8192（运行期 shape 与之相等，不触发上界检查）
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_ResolvedViaDesc)
{
    RegisterOp(true, "net", AddressType::NOTILING, TensorType::INPUT, 8192U);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(g_lastSlotReadSrc));
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(1, g_dataCopyCount);
    EXPECT_EQ(RESOLVE_TEST_DATA_ADDR, reinterpret_cast<uintptr_t>(g_lastDataCopySrc));
    EXPECT_EQ(8192U, g_lastDataCopySize); // dtypeSize(2) × 4 × 1024，按描述符重算（登记值仅作上界）
}

// GE 线 + NOTILING + 描述符推导 size 超过登记值：视为描述符异常，整条失败不落盘
// （防止异常描述符把 size 放大到无界，驱动 128MB 分片循环拷贝/零填充）
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_DescSizeExceedsRegistered_ResolveFails_NoDump)
{
    RegisterOp(true, "net", AddressType::NOTILING, TensorType::INPUT, 1024U); // 描述符推导 8192 > 登记 1024
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status);
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 描述符字节数溢出：shape 乘积不溢出，但乘 dtype 字节数会溢出 uint64
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_DescByteSizeOverflow_ResolveFails_NoDump)
{
    g_descDims = {4294967296LL, 2147483648LL}; // 乘积 = 2^63 未溢出，但 ×2 字节/元素折算字节数时溢出
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status);
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_NegativeDim_ResolveFails_NoDump)
{
    g_descDims = {-1LL, 0LL};
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status);
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 描述符读取失败：读槽成功、读描述符 D2H 失败 → 整条失败，不落盘
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_DescReadFail_ResolveFails_NoDump)
{
    g_descReadFail = true;
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_slotReadCount);
    // 确实尝试过读描述符
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 描述符 dataAddr 为 0：整条失败，不把空地址交给拷贝机
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_DescNullDataAddr_ResolveFails_NoDump)
{
    g_descDataAddr = 0U;
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 不支持的 dtype（DT_STRING）：整条失败 + ERROR 留痕
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_UnsupportedDtype_ResolveFails_NoDump)
{
    g_descDtype = static_cast<int64_t>(GeDataType::DT_STRING);
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 畸形维数（shape[0]=33 > 32）：整条失败（负维数值转 size_t 变大数同被拦）
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_BadDimNum_ResolveFails_NoDump)
{
    g_descDimNum = 33LL;
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + NOTILING + 槽内描述符地址为 0：整条失败
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Notiling_NullDescAddr_ResolveFails_NoDump)
{
    g_slotContent = 0U; // 槽内容 = 0
    RegisterOp(true, "net", AddressType::NOTILING);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_slotReadCount);
    // 描述符地址为空，不再读
    EXPECT_EQ(0, g_descReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + TRADITIONAL + 读槽 D2H 失败：整条失败，不再尝试数据拷贝
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_SlotReadFail_ResolveFails_NoDump)
{
    g_slotReadFail = true;
    RegisterOp(true, "net", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_slotReadCount);                              // 确实尝试过读槽
    EXPECT_EQ(0, g_dataCopyCount);
}

// GE 线 + TRADITIONAL + 槽内容为 0（异常现场）：整条失败，不把空地址交给拷贝机
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_NullSlotContent_ResolveFails_NoDump)
{
    g_slotContent = 0U;
    RegisterOp(true, "net", AddressType::TRADITIONAL);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status); // 解地址失败：错误码应答
    EXPECT_EQ(1, g_slotReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// WORKSPACE 不落盘（与拷贝机同款过滤）：连 D2H 都不做，文件头保留该 tensor、数据段无内容
TEST_F(ADX_DUMP_RESOLVE_SLOT_TEST, ResolveSlotAddr_GeLine_Workspace_Skipped)
{
    RegisterOp(true, "net", AddressType::TRADITIONAL, TensorType::WORKSPACE);
    AdxDumpReceive::DumpResponse resp;

    DispatchWithId(resp);

    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(0, g_dataCopyCount);
}

// ---------------------------------------------------------------------------
// ResolveSlotAddress 直调：上面的 Dispatch 全链覆盖"解失败即整条不落盘"的对外契约，
// 但 shape/originalShape 回填、多 tensor 原子性、按 dtype 折算等后置条件在全链里不可见，
// 这里逐项断言。ResolveSlotAddress 是 adx_dump_receive.cpp 的导出符号（头文件未声明），
// 前置声明后直调。
// ---------------------------------------------------------------------------
namespace Adx {
bool ResolveSlotAddress(OperatorInfo& opInfo, const DumpOpCache::Entry& entry, uint32_t devId);
}

class ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST : public testing::Test {
protected:
    void SetUp() override
    {
        ResetResolveStub();
        MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).stubs().will(invoke(CopyResolveStub));
    }

    void TearDown() override
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }

    static DumpOpCache::Entry MakeEntry(AddressType addrType, TensorType type, size_t tensorSize, bool nullAddr = false)
    {
        DumpOpCache::Entry entry{};
        entry.deviceId = 1U;
        entry.streamId = 61U;
        entry.taskId = 85U;
        entry.opName = "add_op";
        entry.opType = "Add";
        entry.needResolveAddr = true;
        TensorInfo tensor{};
        tensor.type = type;
        tensor.tensorSize = tensorSize;
        tensor.tensorAddr =
            nullAddr ? nullptr : reinterpret_cast<int64_t*>(static_cast<uintptr_t>(RESOLVE_TEST_SLOT_ADDR));
        tensor.addrType = addrType;
        entry.tensorInfos.push_back(tensor);
        return entry;
    }

    static OperatorInfo MakeOpInfo(const DumpOpCache::Entry& entry)
    {
        OperatorInfo opInfo{};
        opInfo.tensorInfos = entry.tensorInfos;
        return opInfo;
    }
};

// NOTILING：地址/size/shape/originalShape 四件事一起按描述符回填（OUTPUT 侧，INPUT 由全链覆盖）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_FillsAddrSizeShapeAndOriginShape)
{
    g_descDimNum = 2LL;
    g_descDims = {4LL, 1024LL};
    g_originDimNum = 3LL;
    g_descOriginDims = {1LL, 2LL, 4LL};
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::OUTPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    const TensorInfo& tensor = opInfo.tensorInfos[0];
    EXPECT_EQ(RESOLVE_TEST_DATA_ADDR, reinterpret_cast<uintptr_t>(tensor.tensorAddr));
    EXPECT_EQ(8192U, tensor.tensorSize);
    EXPECT_EQ((std::vector<int64_t>{4LL, 1024LL}), tensor.shape);
    EXPECT_EQ((std::vector<int64_t>{1LL, 2LL, 4LL}), tensor.originShape);
}

// NOTILING + 描述符推导值恰好等于登记值：边界放行（`>` 而非 `>=`，等值是 GE 登记的常见形态）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_DescSizeEqualsRegistered_Passes)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    EXPECT_EQ(8192U, opInfo.tensorInfos[0].tensorSize);
}

// NOTILING + 登记 size 为 0：没有上界可校，描述符推导值照常生效（不因 0 提前跳过）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_RegisteredSizeZero_UsesDescSize)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 0U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    EXPECT_EQ(8192U, opInfo.tensorInfos[0].tensorSize); // 2B × 4 × 1024
    EXPECT_EQ(1, g_descReadCount);
}

// NOTILING + 含 0 维：元素个数 0 → size 0（合法空 tensor，不当异常）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_ZeroDim_SizeIsZero)
{
    g_descDims = {4LL, 0LL};
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    EXPECT_EQ(0U, opInfo.tensorInfos[0].tensorSize);
}

// NOTILING + 亚字节 dtype（INT4）：按位折算并向上取整，不是 width×n
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_SubByteDtype_BitPackedSize)
{
    g_descDtype = static_cast<int64_t>(GeDataType::DT_INT4);
    g_descDimNum = 1LL;
    g_descDims = {3LL};
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    EXPECT_EQ(2U, opInfo.tensorInfos[0].tensorSize); // 3 × 4bit = 12bit → 2B（若按 1004×3 会是 3012）
}

TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_NegativeDim_ResolveFails)
{
    g_descDims = {-1LL, 0LL};
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_FALSE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(opInfo.tensorInfos[0].tensorAddr));
}

// NOTILING + 维数连乘溢出 uint64：判失败，不把回绕后的尺寸当真实大小
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_ShapeProductOverflow_ResolveFails)
{
    g_descDimNum = 32LL;
    g_descDims.assign(32U, INT64_MAX);
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_FALSE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(1, g_descReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(opInfo.tensorInfos[0].tensorAddr)); // 未改写
}

// NOTILING + originalShape 维数超限：判失败（与 shape[] 同口径校验）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Notiling_BadOriginDimNum_ResolveFails)
{
    g_originDimNum = 33LL;
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_FALSE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(0, g_dataCopyCount);
}

// 多 tensor：第二个解失败 → 整个算子判失败（第一个已解出的地址不用于落盘）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, MultiTensor_SecondResolveFails_WholeResolveFails)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    entry.tensorInfos.push_back(entry.tensorInfos[0]); // 两个 NOTILING tensor
    OperatorInfo opInfo = MakeOpInfo(entry);
    // 第二个 tensor 的读槽失败
    g_slotFailOnRead = 2;

    EXPECT_FALSE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(2, g_slotReadCount);
    EXPECT_EQ(1, g_descReadCount); // 第一个 tensor 的描述符已读，第二个没走到
}

// TRADITIONAL：只换地址，size/shape 原样保留（登记值即真实尺寸，GE 已按 shape 算好）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Traditional_OnlyRewritesAddr)
{
    g_slotContent = RESOLVE_TEST_DATA_ADDR;
    DumpOpCache::Entry entry = MakeEntry(AddressType::TRADITIONAL, TensorType::INPUT, 16U);
    entry.tensorInfos[0].shape = {2LL, 2LL};
    OperatorInfo opInfo = MakeOpInfo(entry);

    ASSERT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));

    EXPECT_EQ(RESOLVE_TEST_DATA_ADDR, reinterpret_cast<uintptr_t>(opInfo.tensorInfos[0].tensorAddr));
    EXPECT_EQ(16U, opInfo.tensorInfos[0].tensorSize);
    EXPECT_EQ((std::vector<int64_t>{2LL, 2LL}), opInfo.tensorInfos[0].shape);
    EXPECT_EQ(0, g_descReadCount); // 不再读描述符
}

// 登记地址为空：跳过（不解、不报错），由落盘侧按"addr 空 + size>0"做零占位
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, NullAddr_Skipped)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::TRADITIONAL, TensorType::INPUT, 16U, true);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(nullptr, opInfo.tensorInfos[0].tensorAddr);
}

// TRADITIONAL + 登记 size 为 0：跳过（无内容可拷），不再读槽
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Traditional_ZeroSize_Skipped)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::TRADITIONAL, TensorType::INPUT, 0U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(opInfo.tensorInfos[0].tensorAddr));
}

// WORKSPACE 即使登记成 NOTILING 也不解（与拷贝机同款过滤）
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, Workspace_NotResolved)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::WORKSPACE, 8192U);
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(0, g_descReadCount);
}

// 未标记为 args 槽（单算子线）：整体不解，任何类型都不动
TEST_F(ADX_DUMP_RESOLVE_SLOT_DIRECT_TEST, NoResolveFlag_Untouched)
{
    DumpOpCache::Entry entry = MakeEntry(AddressType::NOTILING, TensorType::INPUT, 8192U);
    entry.needResolveAddr = false;
    OperatorInfo opInfo = MakeOpInfo(entry);

    EXPECT_TRUE(ResolveSlotAddress(opInfo, entry, entry.deviceId));
    EXPECT_EQ(0, g_slotReadCount);
    EXPECT_EQ(RESOLVE_TEST_SLOT_ADDR, reinterpret_cast<uintptr_t>(opInfo.tensorInfos[0].tensorAddr));
    EXPECT_EQ(8192U, opInfo.tensorInfos[0].tensorSize);
}
