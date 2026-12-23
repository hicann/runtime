/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "mockcpp/mockcpp.hpp"
#include "gtest/gtest.h"
#include <iostream>
#include <fstream>
#include "errno/error_code.h"
#include "hdc_api.h"
#include "adx_config.h"
#include "memory_utils.h"
#include "securec.h"

using namespace analysis::dvvp::common::error;
using namespace Analysis::Dvvp::Adx;
using namespace IdeDaemon::Common::Config;

extern int g_sprintf_s_flag;
static char* g_hdcReadBuf = nullptr;
static int g_hdcReadBufLen = 0;
static int g_hdcReadRecvBufCount = 1;

static char* PrepareHdcReadPacket(IdeDaemonPackageType type, int8_t isLast, int& bufLen, int& recvBufCount)
{
    recvBufCount = 1;
    bufLen = 100;
    char* bufTmp = static_cast<char*>(malloc(bufLen));
    memset(bufTmp, 0, bufLen);
    struct IdeHdcPacket* packet = reinterpret_cast<struct IdeHdcPacket*>(bufTmp);
    packet->type = type;
    packet->isLast = isLast;
    packet->len = bufLen - sizeof(struct IdeHdcPacket);
    g_hdcReadBuf = bufTmp;
    g_hdcReadBufLen = bufLen;
    g_hdcReadRecvBufCount = recvBufCount;
    return bufTmp;
}

class HDC_API_UTEST : public testing::Test {
protected:
    virtual void SetUp() { GlobalMockObject::reset(); }
    virtual void TearDown()
    {
        GlobalMockObject::verify();
        GlobalMockObject::reset();
    }
};

TEST_F(HDC_API_UTEST, HdcClientDestroy)
{
    HDC_CLIENT client = (HDC_CLIENT)0x123456;

    MOCKER(drvHdcClientDestroy).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    // drvHdcClientDestroy failed
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcClientDestroy(client));

    // HdcClientDestroy success

    EXPECT_EQ(IDE_DAEMON_OK, HdcClientDestroy(client));
}

TEST_F(HDC_API_UTEST, HdcServerCreate)
{
    int32_t logDevId = 1;
    drvHdcServiceType type = (drvHdcServiceType)(0x12345678);
    HdcServerCreate(logDevId, type);
    MOCKER(drvHdcServerCreate)
        .stubs()
        .will(returnValue(DRV_ERROR_DEVICE_NOT_READY))
        .then(returnValue(DRV_ERROR_NO_DEVICE));
    EXPECT_EQ(HdcServerCreate(logDevId, type), nullptr);
    EXPECT_EQ(HdcServerCreate(logDevId, type), nullptr);
}

TEST_F(HDC_API_UTEST, HdcServerDestroy)
{
    HDC_SERVER server = (HDC_SERVER)(0x12345678);

    MOCKER(drvHdcServerDestroy)
        .stubs()
        .will(returnValue(DRV_ERROR_CLIENT_BUSY))
        .then(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    HdcServerDestroy(nullptr);
    HdcServerDestroy(server);
    HdcServerDestroy(server);
    EXPECT_TRUE(server == (HDC_SERVER)0x12345678);
}

TEST_F(HDC_API_UTEST, HdcServerAccept)
{
    HDC_SERVER server = (HDC_SERVER)(0x12345678);

    MOCKER(drvHdcSessionAccept).stubs().will(returnValue(DRV_ERROR_NONE));
    HDC_SESSION session = HdcServerAccept(server);
    EXPECT_TRUE(session == nullptr);
}

TEST_F(HDC_API_UTEST, HdcRead_invalid_parameters)
{
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(NULL, NULL, NULL));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcReadNb(NULL, NULL, NULL));
}

TEST_F(HDC_API_UTEST, HdcReadAllocMsgFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;

    MOCKER(drvHdcAllocMsg).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len, 0));
}

TEST_F(HDC_API_UTEST, HdcReadRecvFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;

    MOCKER(halHdcRecv).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len));
}

TEST_F(HDC_API_UTEST, HdcReadRecvNoData)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    MOCKER(halHdcRecv).stubs().will(returnValue(DRV_ERROR_NON_BLOCK));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_RECV_NODATA, HdcRead(session, &buf, &recv_len));
}

TEST_F(HDC_API_UTEST, HdcReadSocketClose)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;

    MOCKER(halHdcRecv).stubs().will(returnValue(DRV_ERROR_SOCKET_CLOSE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_SOCK_CLOSE, HdcRead(session, &buf, &recv_len));
}

TEST_F(HDC_API_UTEST, HdcReadGetMsgBufferFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    int recvBufCount = 1;
    g_hdcReadRecvBufCount = recvBufCount;

    MOCKER(halHdcRecv)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&g_hdcReadRecvBufCount, sizeof(g_hdcReadRecvBufCount)), any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len));
}

TEST_F(HDC_API_UTEST, HdcReadFreeMsgFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    int bufLen = 0;
    int recvBufCount = 0;
    char* bufTmp = PrepareHdcReadPacket(IDE_DAEMON_LITTLE_PACKAGE, 1, bufLen, recvBufCount);

    MOCKER(halHdcRecv)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&g_hdcReadRecvBufCount, sizeof(g_hdcReadRecvBufCount)), any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer)
        .stubs()
        .with(
            any(), any(), outBoundP(&g_hdcReadBuf, sizeof(g_hdcReadBuf)),
            outBoundP(&g_hdcReadBufLen, sizeof(g_hdcReadBufLen)))
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len));
    free(bufTmp);
}

TEST_F(HDC_API_UTEST, HdcReadReuseMsgFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    int bufLen = 0;
    int recvBufCount = 0;
    char* bufTmp = PrepareHdcReadPacket(IDE_DAEMON_LITTLE_PACKAGE, 0, bufLen, recvBufCount);

    MOCKER(halHdcRecv)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&g_hdcReadRecvBufCount, sizeof(g_hdcReadRecvBufCount)), any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer)
        .stubs()
        .with(
            any(), any(), outBoundP(&g_hdcReadBuf, sizeof(g_hdcReadBuf)),
            outBoundP(&g_hdcReadBufLen, sizeof(g_hdcReadBufLen)))
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcReuseMsg).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len));
    free(bufTmp);
}

TEST_F(HDC_API_UTEST, HdcReadStorePackageFailed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    int bufLen = 0;
    int recvBufCount = 0;
    char* bufTmp = PrepareHdcReadPacket(IDE_DAEMON_BIG_PACKAGE, 1, bufLen, recvBufCount);

    MOCKER(halHdcRecv)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&g_hdcReadRecvBufCount, sizeof(g_hdcReadRecvBufCount)), any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer)
        .stubs()
        .with(
            any(), any(), outBoundP(&g_hdcReadBuf, sizeof(g_hdcReadBuf)),
            outBoundP(&g_hdcReadBufLen, sizeof(g_hdcReadBufLen)))
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcRead(session, &buf, &recv_len));
    free(bufTmp);
}

TEST_F(HDC_API_UTEST, HdcRead)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 100;
    int bufLen = 0;
    int recvBufCount = 0;
    char* bufTmp = PrepareHdcReadPacket(IDE_DAEMON_LITTLE_PACKAGE, 1, bufLen, recvBufCount);

    MOCKER(halHdcRecv)
        .stubs()
        .with(any(), any(), any(), any(), outBoundP(&g_hdcReadRecvBufCount, sizeof(g_hdcReadRecvBufCount)), any())
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcGetMsgBuffer)
        .stubs()
        .with(
            any(), any(), outBoundP(&g_hdcReadBuf, sizeof(g_hdcReadBuf)),
            outBoundP(&g_hdcReadBufLen, sizeof(g_hdcReadBufLen)))
        .will(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcFreeMsg).stubs().will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(DRV_ERROR_NONE, HdcRead(session, &buf, &recv_len));
    free(buf);
    free(bufTmp);
}

TEST_F(HDC_API_UTEST, HdcReadNb)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* recv_buf;
    int recv_len;

    MOCKER(drvHdcAllocMsg).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcReadNb(session, &recv_buf, &recv_len));
}

TEST_F(HDC_API_UTEST, HdcRead_ScheduledModeNoData)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = nullptr;
    int recv_len = 0;
    const uint32_t timeout = 10;
    const uint32_t scheduledTimeout = (timeout + IDE_RESPONSE_WAIT_TIME) * IDE_HDC_WAIT_TIME_SECS;

    MOCKER(halHdcRecv)
        .expects(once())
        .with(any(), any(), any(), eq(static_cast<unsigned long long>(IDE_DAEMON_TIMEOUT)), any(), eq(scheduledTimeout))
        .will(returnValue(DRV_ERROR_NON_BLOCK));
    MOCKER(drvHdcFreeMsg).expects(once()).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_RECV_NODATA, HdcRead(session, &buf, &recv_len, timeout));
    EXPECT_EQ(nullptr, buf);
}

TEST_F(HDC_API_UTEST, HdcWrite_invalid_parameter)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = (void*)malloc(100);
    int len = 100;

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(NULL, buf, len));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, NULL, len));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, 0));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionWrite(session, buf, 0, 0));

    free(buf);
    buf = NULL;
}

TEST_F(HDC_API_UTEST, HdcWrite)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    uint32_t maxSegment = 100;
    void* buf = (void*)malloc(100);
    int len = 100;
    struct drvHdcMsg* pmsg = (struct drvHdcMsg*)(0x1234567);

    MOCKER(HdcCapacity)
        .stubs()
        .with(outBoundP(&maxSegment, sizeof(maxSegment)))
        .will(returnValue(IDE_DAEMON_ERROR))
        .then(returnValue(IDE_DAEMON_OK));

    MOCKER(drvHdcAllocMsg)
        .stubs()
        .with(any(), outBoundP(&pmsg, sizeof(pmsg)), any())
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvHdcAddMsgBuffer).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(halHdcSend).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvHdcReuseMsg).stubs().will(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvHdcFreeMsg)
        .stubs()
        .will(repeat(DRV_ERROR_NONE, 3))
        .then(returnValue(DRV_ERROR_INVALID_VALUE))
        .then(returnValue(DRV_ERROR_NONE));
    MOCKER(memcpy_s).stubs().will(returnValue(EOK - 1)).then(returnValue(EOK));
    // 1. drvHdcGetCapacity return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcGetCapacity´·ז§

    // 2. drvHdcAllocMsg return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcAllocMsg´·ז§

    // 3. drvHdcAddMsgBuffer return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcAddMsgBuffer´·ז§

    // 4. drvHdcSend return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcSend´·ז§

    // 5. drvHdcReuseMsg return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcReuseMsg´·ז§

    // 6. drvHdcFreeMsg return error
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len)); // drvHdcFreeMsg´·ז§

    // 7. HdcWrite succ
    EXPECT_EQ(IDE_DAEMON_OK, HdcWrite(session, buf, len)); // ֽȷ·ז§
    free(buf);
    buf = NULL;
}

TEST_F(HDC_API_UTEST, HdcWriteNb)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    uint32_t maxSegment = 100;
    void* buf = (void*)malloc(100);
    int len = 100;

    MOCKER(HdcSessionWrite).stubs().will(returnValue(IDE_DAEMON_OK));

    EXPECT_EQ(IDE_DAEMON_OK, HdcWriteNb(session, buf, len));

    free(buf);
    buf = NULL;
}

TEST_F(HDC_API_UTEST, HdcWrite_get_capacity_size_too_small)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    void* buf = (void*)malloc(100);
    int len = 100;

    MOCKER(HdcCapacity).stubs().will(returnValue(IDE_DAEMON_ERROR));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len));
    free(buf);
    buf = NULL;
}

TEST_F(HDC_API_UTEST, HdcWrite_xmalloc_failed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    uint32_t maxSegment = 1024;
    char* buf = (char*)"test";
    int len = strlen(buf);

    MOCKER(HdcCapacity).stubs().with(outBoundP(&maxSegment, sizeof(maxSegment))).will(returnValue(IDE_DAEMON_OK));

    MOCKER(IdeXmalloc).stubs().will(returnValue((void*)NULL));

    // IdeXmalloc failed
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len));
}

TEST_F(HDC_API_UTEST, HdcWrite_memcpy_s_failed)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);
    uint32_t maxSegment = 1024;
    char* buf = (char*)"test";
    int len = strlen(buf);

    MOCKER(HdcCapacity).stubs().with(outBoundP(&maxSegment, sizeof(maxSegment))).will(returnValue(IDE_DAEMON_OK));

    MOCKER(memcpy_s).stubs().will(returnValue(-1));

    // memcpy_s failed
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcWrite(session, buf, len));
}

TEST_F(HDC_API_UTEST, HdcSessionConnect)
{
    int peer_node = 0;
    int peer_devid = 0;
    HDC_CLIENT client = (HDC_CLIENT)(0x87654321);
    HDC_SESSION session = (HDC_SESSION)(0x12345678);

    MOCKER(drvHdcSessionConnect).stubs().then(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvHdcSetSessionReference).stubs().then(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcSessionClose).expects(once()).with(eq(session)).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionConnect(-1, -1, NULL, NULL));                      // invalid parameters
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionConnect(peer_node, peer_devid, client, &session)); // drvHdcSessionConnect
    EXPECT_EQ(
        IDE_DAEMON_ERROR,
        HdcSessionConnect(peer_node, peer_devid, client, &session)); // drvHdcSetSessionReference failed
    EXPECT_EQ(nullptr, session);
    session = (HDC_SESSION)(0x12345678);
    EXPECT_EQ(DRV_ERROR_NONE, HdcSessionConnect(peer_node, peer_devid, client, &session));
}

TEST_F(HDC_API_UTEST, HdcSessionConnect_NullSessionAfterDriverSuccess)
{
    HDC_CLIENT client = (HDC_CLIENT)(0x87654321);
    HDC_SESSION session = nullptr;

    MOCKER(drvHdcSessionConnect).stubs().will(returnValue(DRV_ERROR_NONE));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionConnect(0, 0, client, &session));
}

TEST_F(HDC_API_UTEST, HalHdcSessionConnect)
{
    int peer_node = 0;
    int peer_devid = 0;
    int host_pid = 123;
    HDC_CLIENT client = (HDC_CLIENT)(0x87654321);
    HDC_SESSION session = (HDC_SESSION)(0x12345678);

    MOCKER(halHdcSessionConnectEx).stubs().then(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));

    MOCKER(drvHdcSetSessionReference).stubs().then(returnValue(DRV_ERROR_NO_DEVICE)).then(returnValue(DRV_ERROR_NONE));
    MOCKER(drvHdcSessionClose).expects(once()).with(eq(session)).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HalHdcSessionConnect(-1, -1, -1, NULL, NULL)); // invalid parameters
    EXPECT_EQ(
        IDE_DAEMON_ERROR,
        HalHdcSessionConnect(peer_node, peer_devid, host_pid, client, &session)); // drvHdcSessionConnect
    EXPECT_EQ(
        IDE_DAEMON_ERROR,
        HalHdcSessionConnect(peer_node, peer_devid, host_pid, client, &session)); // drvHdcSetSessionReference failed
    EXPECT_EQ(nullptr, session);
    session = (HDC_SESSION)(0x12345678);
    EXPECT_EQ(DRV_ERROR_NONE, HalHdcSessionConnect(peer_node, peer_devid, host_pid, client, &session));
}

TEST_F(HDC_API_UTEST, HdcSessionDestroy)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);

    MOCKER(drvHdcSessionClose)
        .stubs()
        .then(returnValue(DRV_ERROR_NO_DEVICE))              // ؔ¼ºµĴ·ז§µ
        .then(returnValue(DRV_ERROR_NONE));                  // ֽȷƜΪ

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionDestroy(NULL));    // invalid parameter
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionDestroy(session)); // drvHdcSessionDestroy´·ז§
    EXPECT_EQ(DRV_ERROR_NONE, HdcSessionDestroy(session));   // ֽȷƜΪ
}

TEST_F(HDC_API_UTEST, HdcSessionClose)
{
    HDC_SESSION session = (HDC_SESSION)(0x12345678);

    MOCKER(drvHdcSessionClose)
        .stubs()
        .then(returnValue(DRV_ERROR_NO_DEVICE))            // ؔ¼ºµĴ·ז§µ
        .then(returnValue(DRV_ERROR_NONE));                // ֽȷƜΪ

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionClose(NULL));    // invalid parameter
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcSessionClose(session)); // drvHdcSessionClose´·ז§
    EXPECT_EQ(DRV_ERROR_NONE, HdcSessionClose(session));   // ֽȷƜΪ
}

TEST_F(HDC_API_UTEST, HdcStorePackage)
{
    struct IoVec ioVec;
    char* buf_tmp = (char*)malloc(100);
    unsigned int buf_len = 100 - sizeof(struct IdeHdcPacket);
    ioVec.base = buf_tmp;
    ioVec.len = buf_len;
    struct IdeHdcPacket* packet = (struct IdeHdcPacket*)buf_tmp;
    memset(buf_tmp, 0, 100);
    packet->type = IDE_DAEMON_BIG_PACKAGE;
    packet->isLast = 1;
    packet->len = buf_len;
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcStorePackage(*packet, ioVec));
    free(buf_tmp);
}

TEST_F(HDC_API_UTEST, HdcStorePackage_data_too_big)
{
    struct IoVec ioVec;
    char* buf_tmp = (char*)malloc(100);
    unsigned int buf_len = 100 - sizeof(struct IdeHdcPacket);
    ioVec.base = buf_tmp;
    ioVec.len = buf_len;
    struct IdeHdcPacket* packet = (struct IdeHdcPacket*)buf_tmp;
    memset(buf_tmp, 0, 100);
    packet->type = IDE_DAEMON_LITTLE_PACKAGE;
    packet->isLast = 1;
    packet->len = UINT32_MAX;
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcStorePackage(*packet, ioVec));
    IdeXfree(buf_tmp);
}

TEST_F(HDC_API_UTEST, HdcStorePackage_IdeXrmalloc_failed)
{
    struct IoVec ioVec;
    char* buf_tmp = (char*)malloc(100);
    struct IdeHdcPacket* packet = (struct IdeHdcPacket*)buf_tmp;
    unsigned int buf_len = 100 - sizeof(struct IdeHdcPacket);
    ioVec.base = buf_tmp;
    ioVec.len = buf_len;
    memset(buf_tmp, 0, 100);
    packet->type = IDE_DAEMON_LITTLE_PACKAGE;
    packet->isLast = 1;
    packet->len = 100 - buf_len;

    MOCKER(IdeXrmalloc).stubs().will(returnValue((void*)NULL));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcStorePackage(*packet, ioVec));
    free(buf_tmp);
}

TEST_F(HDC_API_UTEST, HdcStorePackage_memcpy_s_failed)
{
    struct IoVec ioVec;
    char* buf_tmp = (char*)malloc(100);
    void* new_buf = (char*)malloc(100);
    struct IdeHdcPacket* packet = (struct IdeHdcPacket*)buf_tmp;
    unsigned int buf_len = 100 - sizeof(struct IdeHdcPacket);
    memset(buf_tmp, 0, 100);
    packet->type = IDE_DAEMON_LITTLE_PACKAGE;
    packet->isLast = 1;
    packet->len = 100 - buf_len;
    ioVec.base = buf_tmp;
    ioVec.len = buf_len;

    memset(new_buf, 0, 100);
    struct IdeHdcPacket* packet1 = (struct IdeHdcPacket*)new_buf;
    packet1->type = IDE_DAEMON_LITTLE_PACKAGE;
    packet1->isLast = 1;
    packet1->len = 100 - buf_len;

    MOCKER(IdeXrmalloc).stubs().will(returnValue(new_buf));

    MOCKER(memcpy_s).stubs().will(returnValue(-1));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcStorePackage(*packet1, ioVec));
}

TEST_F(HDC_API_UTEST, HdcCapacity)
{
    unsigned int segment = 0;

    struct drvHdcCapacity capacity;
    capacity.maxSegment = 32 * 1024;

    MOCKER(drvHdcGetCapacity)
        .stubs()
        .with(outBoundP(&capacity, sizeof(capacity)))
        .will(returnValue(DRV_ERROR_NO_DEVICE))
        .then(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcCapacity(&segment));
    EXPECT_EQ(IDE_DAEMON_OK, HdcCapacity(&segment));
    EXPECT_EQ(IDE_DAEMON_ERROR, HdcCapacity(NULL));
}

TEST_F(HDC_API_UTEST, HdcCapacity_invalid_segment)
{
    unsigned int segment = 0;

    struct drvHdcCapacity capacity;
    capacity.maxSegment = 32;

    MOCKER(drvHdcGetCapacity).stubs().with(outBoundP(&capacity, sizeof(capacity))).will(returnValue(DRV_ERROR_NONE));

    EXPECT_EQ(IDE_DAEMON_ERROR, HdcCapacity(&segment));
}

TEST_F(HDC_API_UTEST, IdeGetDevIdBySession)
{
    HDC_SESSION session = (HDC_SESSION)0x1234567;
    int devId = -1;
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetDevIdBySession(NULL, NULL));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetDevIdBySession(session, NULL));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetDevIdBySession(NULL, &devId));

    MOCKER(halHdcGetSessionAttr).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetDevIdBySession(session, &devId));
    GlobalMockObject::verify();

    EXPECT_EQ(IDE_DAEMON_OK, IdeGetDevIdBySession(session, &devId));
    EXPECT_EQ(0, devId);
}

TEST_F(HDC_API_UTEST, IdeGetVfIdBySession)
{
    HDC_SESSION session = (HDC_SESSION)0x1234567;
    int vfId = -1;
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetVfIdBySession(NULL, vfId));

    MOCKER(halHdcGetSessionAttr).stubs().will(returnValue(DRV_ERROR_NO_DEVICE));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeGetVfIdBySession(session, vfId));
    GlobalMockObject::verify();

    EXPECT_EQ(IDE_DAEMON_OK, IdeGetVfIdBySession(session, vfId));
    EXPECT_EQ(0, vfId);
}

TEST_F(HDC_API_UTEST, IdeCreatePacket)
{
    MOCKER(memcpy_s).stubs().will(returnValue(EOK - 1)).then(returnValue(EOK));

    HDC_SESSION session = (HDC_SESSION)0x1234567;
    int bufLen = 4;
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeCreatePacket(IDE_EXEC_COMMAND_REQ, nullptr, 0, nullptr, nullptr));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeCreatePacket(IDE_EXEC_COMMAND_REQ, "test", 0xffffffff, (void**)0x123456, &bufLen));
    EXPECT_EQ(IDE_DAEMON_ERROR, IdeCreatePacket(IDE_EXEC_COMMAND_REQ, "test", bufLen, (void**)0x123456, &bufLen));
}

TEST_F(HDC_API_UTEST, IdeXrmalloc)
{
    MOCKER(memcpy_s).stubs().will(returnValue(EOK - 1)).then(returnValue(EOK));
    MOCKER(IdeXmalloc).stubs().will(returnValue((void*)123));
    MOCKER(IdeXfree).stubs().will(ignoreReturnValue());

    char ptr[4] = "aa";

    EXPECT_EQ(nullptr, IdeXrmalloc((void*)ptr, 4, 4));
}
