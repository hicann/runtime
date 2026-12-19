/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include <string.h>
#include <google/protobuf/util/json_util.h>
#include "errno/error_code.h"
#include "msprof_dlog.h"
#include "osal.h"
#include "socket/local_socket.h"
#include "utils/utils.h"

using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::common::utils;
using namespace analysis::dvvp::common::socket;

class LOCAL_SOCKET_UTEST : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Create)
{
    GlobalMockObject::verify();
    int backlog = 1;
    std::string key = "";
    EXPECT_EQ(LocalSocket::Create(key, backlog), PROFILING_FAILED);

    key = "create";
    MOCKER(OsalSocket).stubs().will(returnValue(OSAL_EN_ERROR)).then(returnValue(OSAL_EN_OK));
    EXPECT_EQ(LocalSocket::Create(key, backlog), PROFILING_FAILED);

    MOCKER(OsalBind)
        .stubs()
        .will(returnValue(OSAL_EN_ERROR))
        .then(returnValue(OSAL_EN_ERROR))
        .then(returnValue(OSAL_EN_OK));
    MOCKER(OsalGetErrorCode).stubs().will(returnValue(0)).then(returnValue(EADDRINUSE));
    MOCKER_CPP(&LocalSocket::Close).stubs().will(ignoreReturnValue());
    EXPECT_EQ(LocalSocket::Create(key, backlog), PROFILING_FAILED);
    EXPECT_EQ(LocalSocket::Create(key, backlog), SOCKET_ERR_EADDRINUSE);

    MOCKER(OsalChmod).stubs().will(returnValue(OSAL_EN_ERROR)).then(returnValue(OSAL_EN_OK));
    MOCKER(OsalListen).stubs().will(returnValue(OSAL_EN_ERROR)).then(returnValue(OSAL_EN_OK));
    EXPECT_EQ(LocalSocket::Create(key, backlog), PROFILING_FAILED);
    EXPECT_EQ(LocalSocket::Create(key, backlog), PROFILING_FAILED);

    EXPECT_EQ(LocalSocket::Create(key, backlog), EN_OK);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Open)
{
    GlobalMockObject::verify();
    MOCKER(OsalSocket).stubs().will(returnValue(OSAL_EN_ERROR)).then(returnValue(OSAL_EN_OK));
    int ret = LocalSocket::Open();
    EXPECT_EQ(ret, PROFILING_FAILED);
    ret = LocalSocket::Open();
    EXPECT_EQ(ret, EN_OK);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Accept)
{
    GlobalMockObject::verify();
    int fd = -1;
    EXPECT_EQ(LocalSocket::Accept(fd), PROFILING_FAILED);
    fd = 1;
    MOCKER(OsalAccept).stubs().will(returnValue(-1)).then(returnValue(-1)).then(returnValue(10));
    MOCKER(OsalGetErrorCode).stubs().will(returnValue(0)).then(returnValue(EAGAIN));
    EXPECT_EQ(LocalSocket::Accept(fd), PROFILING_FAILED);
    EXPECT_EQ(LocalSocket::Accept(fd), SOCKET_ERR_EAGAIN);

    EXPECT_EQ(LocalSocket::Accept(fd), 10);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Connect)
{
    GlobalMockObject::verify();
    int fd = 1;
    std::string key = "";
    int ret = LocalSocket::Connect(fd, key);
    EXPECT_EQ(ret, PROFILING_FAILED);

    key = "socket";
    MOCKER(OsalConnect).stubs().will(returnValue(OSAL_EN_ERROR)).then(returnValue(OSAL_EN_OK));
    ret = LocalSocket::Connect(fd, key);
    EXPECT_EQ(ret, PROFILING_FAILED);
    ret = LocalSocket::Connect(fd, key);
    EXPECT_EQ(ret, PROFILING_SUCCESS);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_SetRecvTimeOut)
{
    GlobalMockObject::verify();
    int fd = 1;
    long sec = 1;
    long usec = 1;
    MOCKER(setsockopt).stubs().will(returnValue(-1)).then(returnValue(10));
    int ret = LocalSocket::SetRecvTimeOut(fd, sec, usec);
    EXPECT_EQ(ret, PROFILING_FAILED);
    ret = LocalSocket::SetRecvTimeOut(fd, sec, usec);
    EXPECT_EQ(ret, PROFILING_SUCCESS);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_SetSendTimeOut)
{
    GlobalMockObject::verify();
    int fd = 1;
    long sec = 1;
    long usec = 1;
    MOCKER(setsockopt).stubs().will(returnValue(-1)).then(returnValue(10));
    int ret = LocalSocket::SetSendTimeOut(fd, sec, usec);
    EXPECT_EQ(ret, PROFILING_FAILED);
    ret = LocalSocket::SetSendTimeOut(fd, sec, usec);
    EXPECT_EQ(ret, PROFILING_SUCCESS);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Recv)
{
    GlobalMockObject::verify();
    int fd = 0;
    int len = -1;
    int ret = LocalSocket::Recv(fd, &fd, len, fd);
    EXPECT_EQ(ret, PROFILING_FAILED);

    len = 1;
    MOCKER(OsalSocketRecv).stubs().will(returnValue(-1)).then(returnValue(-1)).then(returnValue(10));
    MOCKER(OsalGetErrorCode).stubs().will(returnValue(0)).then(returnValue(EAGAIN));
    EXPECT_EQ(LocalSocket::Recv(fd, &fd, len, fd), PROFILING_FAILED);
    EXPECT_EQ(LocalSocket::Recv(fd, &fd, len, fd), SOCKET_ERR_EAGAIN);
    EXPECT_EQ(LocalSocket::Recv(fd, &fd, len, fd), 10);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Send)
{
    GlobalMockObject::verify();
    int fd = 0;
    int len = -1;
    int ret = LocalSocket::Send(fd, &fd, len, fd);
    EXPECT_EQ(ret, PROFILING_FAILED);

    len = 1;
    MOCKER(OsalSocketSend).stubs().will(returnValue(-1)).then(returnValue(-1)).then(returnValue(0));
    MOCKER(OsalGetErrorCode).stubs().will(returnValue(0)).then(returnValue(EAGAIN));
    EXPECT_EQ(LocalSocket::Send(fd, &fd, len, fd), PROFILING_FAILED);
    EXPECT_EQ(LocalSocket::Send(fd, &fd, len, fd), SOCKET_ERR_EAGAIN);
    EXPECT_EQ(LocalSocket::Send(fd, &fd, len, fd), PROFILING_SUCCESS);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Close)
{
    GlobalMockObject::verify();
    int fd = 0;
    MOCKER(OsalClose).stubs().will(returnValue(OSAL_EN_ERROR));
    LocalSocket::Close(fd);
    EXPECT_EQ(fd, -1);
}

// GetUnixSockAddr 是 private static，本 target 以 -fno-access-control 编译，可以直接调用。
// sun_path 是 108 字节，最多容纳 107 字节路径加结尾 '\0'；
// addrLen = offsetof(sockaddr_un, sun_path) + strlen(sun_path) + 1，Linux 上 offsetof 为 2，
// 所以 106/107 字节的路径分别对应 109/110。
static socklen_t g_lastAddrLen = 0;
static int32_t g_addrCallCount = 0;

static int32_t BindRecordStub(OsalSockHandle sockFd, OsalSockAddr* addr, OsalSocklen addrLen)
{
    (void)sockFd;
    (void)addr;
    g_addrCallCount++;
    g_lastAddrLen = addrLen;
    return OSAL_EN_OK;
}

static int32_t ConnectRecordStub(OsalSockHandle sockFd, OsalSockAddr* addr, OsalSocklen addrLen)
{
    (void)sockFd;
    (void)addr;
    g_addrCallCount++;
    g_lastAddrLen = addrLen;
    return OSAL_EN_OK;
}

static std::string SocketPathOfLen(size_t len)
{
    const std::string prefix = "/tmp/ut-local-socket-";
    if (len <= prefix.size()) {
        return std::string(len, 'a');
    }
    return prefix + std::string(len - prefix.size(), 'a');
}

static void ResetAddrRecorder()
{
    g_addrCallCount = 0;
    g_lastAddrLen = 0;
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_GetUnixSockAddr_PathLength)
{
    GlobalMockObject::verify();
    sockaddr_un sockAddr{};
    socklen_t addrLen = 0;

    // 边界内：106 字节路径 addrLen = 2 + 106 + 1 = 109
    EXPECT_EQ(PROFILING_SUCCESS, LocalSocket::GetUnixSockAddr(SocketPathOfLen(106), sockAddr, addrLen));
    EXPECT_EQ(static_cast<socklen_t>(109), addrLen);
    EXPECT_EQ(PF_LOCAL, sockAddr.sun_family);
    // 107 字节路径 addrLen = 2 + 107 + 1 = 110，正好是 sizeof(sockaddr_un)
    EXPECT_EQ(PROFILING_SUCCESS, LocalSocket::GetUnixSockAddr(SocketPathOfLen(107), sockAddr, addrLen));
    EXPECT_EQ(static_cast<socklen_t>(110), addrLen);
    EXPECT_LE(addrLen, static_cast<socklen_t>(sizeof(sockaddr_un)));

    // 108 字节：sun_path 装不下结尾的 '\0'，必须拒绝，且不能留下任何地址长度
    addrLen = 0x5a5a;
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::GetUnixSockAddr(SocketPathOfLen(108), sockAddr, addrLen));
    EXPECT_EQ(static_cast<socklen_t>(0), addrLen);

    // '\0' 开头会被内核当成 abstract 命名空间套接字：没有文件 inode，Create 里的 chmod 0600 无效
    addrLen = 0x5a5a;
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::GetUnixSockAddr(std::string("\0/tmp/ut-sock", 13), sockAddr, addrLen));
    EXPECT_EQ(static_cast<socklen_t>(0), addrLen);

    // 空 key 同样拒绝
    addrLen = 0x5a5a;
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::GetUnixSockAddr(std::string(), sockAddr, addrLen));
    EXPECT_EQ(static_cast<socklen_t>(0), addrLen);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Create_PathLength)
{
    GlobalMockObject::verify();
    const int32_t backlog = 1;
    const int32_t sockFd = 7;
    MOCKER(OsalSocket).stubs().will(returnValue(sockFd));
    MOCKER(OsalUnlink).stubs().will(returnValue(OSAL_EN_OK));
    MOCKER(OsalBind).stubs().will(invoke(BindRecordStub));
    MOCKER(OsalChmod).stubs().will(returnValue(OSAL_EN_OK));
    MOCKER(OsalListen).stubs().will(returnValue(OSAL_EN_OK));

    // 边界内：真的走到 OsalBind，且 addrLen 与实际写入 sun_path 的路径长度一致
    ResetAddrRecorder();
    EXPECT_EQ(sockFd, LocalSocket::Create(SocketPathOfLen(106), backlog));
    EXPECT_EQ(1, g_addrCallCount);
    EXPECT_EQ(static_cast<socklen_t>(109), g_lastAddrLen);

    ResetAddrRecorder();
    EXPECT_EQ(sockFd, LocalSocket::Create(SocketPathOfLen(107), backlog));
    EXPECT_EQ(1, g_addrCallCount);
    EXPECT_EQ(static_cast<socklen_t>(110), g_lastAddrLen);

    // 108 字节：必须在 bind 之前就被拒绝。否则 addrlen 超过 sizeof(sockaddr_un)，
    // bind 只回一个 EINVAL，日志里看不出是路径超长
    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::Create(SocketPathOfLen(108), backlog));
    EXPECT_EQ(0, g_addrCallCount);

    // '\0' 开头的 key 同样不能走到 bind：那会建出本机任意用户都能连的 abstract 套接字
    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::Create(std::string("\0/tmp/ut-sock", 13), backlog));
    EXPECT_EQ(0, g_addrCallCount);
}

TEST_F(LOCAL_SOCKET_UTEST, LocalSocket_Connect_PathLength)
{
    GlobalMockObject::verify();
    const int32_t sockFd = 7;
    MOCKER(OsalConnect).stubs().will(invoke(ConnectRecordStub));

    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_SUCCESS, LocalSocket::Connect(sockFd, SocketPathOfLen(106)));
    EXPECT_EQ(1, g_addrCallCount);
    EXPECT_EQ(static_cast<socklen_t>(109), g_lastAddrLen);

    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_SUCCESS, LocalSocket::Connect(sockFd, SocketPathOfLen(107)));
    EXPECT_EQ(1, g_addrCallCount);
    EXPECT_EQ(static_cast<socklen_t>(110), g_lastAddrLen);

    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::Connect(sockFd, SocketPathOfLen(108)));
    EXPECT_EQ(0, g_addrCallCount);

    ResetAddrRecorder();
    EXPECT_EQ(PROFILING_FAILED, LocalSocket::Connect(sockFd, std::string("\0/tmp/ut-sock", 13)));
    EXPECT_EQ(0, g_addrCallCount);
}
