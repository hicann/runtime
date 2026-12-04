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
#include <cstring>
#include <cstdlib>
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
// dump 数据消息的设备号以连接为准
// 设备侧组装 dump 数据消息时把包头里的设备号固定填 0；host 在握手时按连接登记了每个连接所属的设备号。
// 以下用例让一条"消息设备号 = 0"的带 ID 请求经登记在设备 1 上的连接进入分发，看反查是否命中。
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

// 多卡：算子登记在设备 1，连接也属于设备 1，消息里的设备号是设备侧填的 0——按连接的设备号反查，命中
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_MsgDevIdZero_UsesDeviceOfConnection)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle storedHandle = MakeHdcHandle(0x51);
    receiver.StoreSession(1U, &storedHandle); // 与下面传入的句柄是不同指针、同一 session
    CommHandle handle = MakeHdcHandle(0x51);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    // 命中后走 CopyTensorsAndEnqueue：无 tensor，只把文件头入队一次
    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 同一条连接：设备侧已填真实设备号（与连接一致）时结果相同，不多不少
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_MsgDevIdMatchesConnection_SameResult)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle storedHandle = MakeHdcHandle(0x52);
    receiver.StoreSession(1U, &storedHandle);
    CommHandle handle = MakeHdcHandle(0x52);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(1U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 不串卡：设备 0 与设备 1 各登记一条流号、任务号相同的算子（tensor 尺寸不同）。
// 连接属于设备 1，消息设备号是 0——被拷贝的必须是设备 1 那条（尺寸 32），且拷贝按设备 1 走。
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_SameKeysOnTwoDevices_TakesDeviceOfConnection)
{
    RegisterOp(0U, "add_op_dev0", 16U);
    RegisterOp(1U, "add_op_dev1", 32U);
    AdxDumpReceive receiver;
    CommHandle storedHandle = MakeHdcHandle(0x53);
    receiver.StoreSession(1U, &storedHandle);
    CommHandle handle = MakeHdcHandle(0x53);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));
    MOCKER_CPP(&Adx::DumpMemory::CopyTensorData).stubs().will(invoke(CopyCaptureStub));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
    EXPECT_EQ(32U, g_lastCopySize); // 设备 1 的登记条目
    EXPECT_EQ(1U, g_lastCopyDevId); // 拷贝也按设备 1 走
}

// 未登记的连接（进程内直调传入的是空连接）：沿用消息里的设备号
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_UnknownConnection_UsesDeviceIdInMessage)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver; // 没有任何连接登记
    CommHandle handle = MakeHdcHandle(0x54);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(1U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    MOCKER(&AdxDumpRecord::RecordDumpDataToQueue).stubs().will(returnValue(true));

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_NONE_ERROR, resp.status);
}

// 未知连接 + 消息设备号为 0 + 算子只登记在设备 1：没有可用设备号，按未命中应答（修复前的行为）
TEST_F(ADX_DUMP_SESSION_DEVID_TEST, WithId_UnknownConnection_MsgDevIdZero_Misses)
{
    RegisterOp(1U, "add_op_dev1");
    AdxDumpReceive receiver;
    CommHandle handle = MakeHdcHandle(0x55);
    SharedPtr<MsgProto> msg = MakeWithIdMsg(0U);
    DumpChunk* chunk = reinterpret_cast<DumpChunk*>(msg->data);
    AdxDumpReceive::DumpResponse resp;

    EXPECT_EQ(IDE_DAEMON_OK, receiver.Dispatch(handle, msg, *chunk, resp));
    EXPECT_EQ(MsgStatus::MSG_STATUS_MEMORY_ERROR, resp.status);
}
