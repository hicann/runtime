/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "local_socket.h"
#include <cstring>
#include "errno/error_code.h"
#include "msprof_dlog.h"
#include "utils/utils.h"

namespace analysis {
namespace dvvp {
namespace common {
namespace socket {
using namespace analysis::dvvp::common::error;
using namespace analysis::dvvp::common::utils;

int32_t LocalSocket::GetUnixSockAddr(const std::string& key, sockaddr_un& sockAddr, socklen_t& addrLen)
{
    (void)memset_s(&sockAddr, sizeof(sockAddr), 0, sizeof(sockAddr));
    addrLen = 0;
    // sun_path[0] == '\0' 在 AF_UNIX 里表示 abstract 命名空间套接字：它没有对应的文件 inode，
    // Create() 里的 chmod 0600 对它无效，本机任意用户都能连上来。这里显式要求 key 是文件系统路径
    // 空串与「首字节是 NUL」是两种完全不同的输入，分开打文案，排障时不用回猜
    if (key.empty()) {
        MSPROF_LOGE("local socket path is empty");
        return PROFILING_FAILED;
    }
    if (key[0] == '\0') {
        MSPROF_LOGE(
            "local socket path starts with a NUL byte, it would become an abstract socket, size=%zu", key.size());
        return PROFILING_FAILED;
    }
    if (key.size() > sizeof(sockAddr.sun_path) - 1) {
        MSPROF_LOGE(
            "local socket path too long: %zu bytes, max %zu bytes, path=%s", key.size(), sizeof(sockAddr.sun_path) - 1,
            key.c_str());
        return PROFILING_FAILED;
    }
    auto ret = strcpy_s(sockAddr.sun_path, sizeof(sockAddr.sun_path), key.c_str());
    if (ret != EOK) {
        // 拷贝失败时 securec 会把 sun_path[0] 置成 '\0'，继续用这个地址会退化成 abstract 套接字，
        // 所以失败必须返回错误，不能只打日志
        MSPROF_LOGE("local socket path copy failed, ret=%d, path=%s", ret, key.c_str());
        return PROFILING_FAILED;
    }
    sockAddr.sun_family = PF_LOCAL;
    // 地址长度按实际写入 sun_path 的路径长度算。原来用 key.size() 拼 addrlen，
    // 路径超长时 addrlen 会超过 sizeof(sockaddr_un)，bind/connect 直接 EINVAL 失败，日志里看不出原因
    addrLen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + strlen(sockAddr.sun_path) + 1);
    return PROFILING_SUCCESS;
}

int32_t LocalSocket::Create(const std::string& key, int32_t backlog)
{
    if (key.empty()) {
        MSPROF_LOGE("key is empty");
        return PROFILING_FAILED;
    }
    sockaddr_un sockAddr{};
    socklen_t addrLen = 0;
    if (GetUnixSockAddr(key, sockAddr, addrLen) != PROFILING_SUCCESS) {
        return PROFILING_FAILED;
    }
    auto fd = OsalSocket(PF_LOCAL, SOCK_STREAM, 0);
    if (fd == OSAL_EN_ERROR) {
        MSPROF_LOGE("create socket failed: %s", Utils::GetErrno());
        return PROFILING_FAILED;
    }

    OsalUnlink(key.c_str());
    auto ret = OsalBind(fd, reinterpret_cast<OsalSockAddr*>(&sockAddr), addrLen);
    if (ret != OSAL_EN_OK) {
        if (OsalGetErrorCode() == EADDRINUSE) { // Address already in use
            Close(fd);
            return SOCKET_ERR_EADDRINUSE;
        }
        MSPROF_LOGE("bind exception info: %s", Utils::GetErrno());
        OsalUnlink(key.c_str());
        Close(fd);
        return PROFILING_FAILED;
    }

    if (OsalChmod(key.c_str(), S_IRUSR | S_IWUSR) != OSAL_EN_OK) {
        MSPROF_LOGE("chmod socket file %s failed: %s", key.c_str(), Utils::GetErrno());
        OsalUnlink(key.c_str());
        Close(fd);
        return PROFILING_FAILED;
    }

    ret = OsalListen(fd, backlog);
    if (ret != OSAL_EN_OK) {
        MSPROF_LOGE("listen exception info: %s", Utils::GetErrno());
        OsalUnlink(key.c_str());
        Close(fd);
        return PROFILING_FAILED;
    }

    MSPROF_LOGI("local server init: %d", fd);
    return fd;
}

int32_t LocalSocket::Open()
{
    auto fd = OsalSocket(PF_LOCAL, SOCK_STREAM, 0);
    if (fd == OSAL_EN_ERROR) {
        MSPROF_LOGE("open socket failed: %s", Utils::GetErrno());
        return PROFILING_FAILED;
    }
    MSPROF_LOGI("open sock fd: %d", fd);
    return fd;
}

int32_t LocalSocket::Accept(int32_t fd)
{
    if (fd < 0) {
        MSPROF_LOGE("invalid socket: %d", fd);
        return PROFILING_FAILED;
    }

    auto clientFd = OsalAccept(fd, nullptr, nullptr);
    if (clientFd < 0) {
        if (OsalGetErrorCode() == EAGAIN) { // timeout
            return SOCKET_ERR_EAGAIN;
        }
        MSPROF_LOGE("accept exception info: %s", Utils::GetErrno());
        return PROFILING_FAILED;
    }
    return clientFd;
}

int32_t LocalSocket::Connect(int32_t fd, const std::string& key)
{
    if (fd < 0 || key.empty()) {
        MSPROF_LOGE("fd:%d or key:%s invalid", fd, key.c_str());
        return PROFILING_FAILED;
    }
    sockaddr_un sockAddr{};
    socklen_t addrLen = 0;
    if (GetUnixSockAddr(key, sockAddr, addrLen) != PROFILING_SUCCESS) {
        return PROFILING_FAILED;
    }
    if (OsalConnect(fd, reinterpret_cast<OsalSockAddr*>(&sockAddr), addrLen) != OSAL_EN_OK) {
        MSPROF_LOGW("Unable to connect local socket %d to %s with return code %s", fd, key.c_str(), Utils::GetErrno());
        return PROFILING_FAILED;
    }
    return PROFILING_SUCCESS;
}

int32_t LocalSocket::SetRecvTimeOut(int32_t fd, long sec, long usec)
{
    OsalTimeval timeout = {sec, usec};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
        MSPROF_LOGE("set %d recv timeout failed: %s", fd, Utils::GetErrno());
        return PROFILING_FAILED;
    }
    return PROFILING_SUCCESS;
}

int32_t LocalSocket::SetSendTimeOut(int32_t fd, long sec, long usec)
{
    OsalTimeval timeout = {sec, usec};
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == -1) {
        MSPROF_LOGE("set %d send timeout failed: %s", fd, Utils::GetErrno());
        return PROFILING_FAILED;
    }
    return PROFILING_SUCCESS;
}

int32_t LocalSocket::Recv(int32_t fd, void* buff, int32_t len, int32_t flag)
{
    if (fd < 0 || buff == nullptr || len <= 0) {
        return PROFILING_FAILED;
    }

    const int32_t receivedlen = OsalSocketRecv(fd, buff, len, flag);
    if (receivedlen < 0) {
        if (OsalGetErrorCode() == EAGAIN) {
            return SOCKET_ERR_EAGAIN;
        }
        MSPROF_LOGE("sock recv error: %s", Utils::GetErrno());
        return PROFILING_FAILED;
    }

    return receivedlen;
}

int32_t LocalSocket::Send(int32_t fd, const void* buff, int32_t len, int32_t flag)
{
    if (fd < 0 || buff == nullptr || len <= 0) {
        return PROFILING_FAILED;
    }
    const int ret = OsalSocketSend(fd, const_cast<void*>(buff), len, flag);
    if (ret < 0) {
        if (OsalGetErrorCode() == EAGAIN) {
            return SOCKET_ERR_EAGAIN;
        }
        MSPROF_LOGE("sock send error: %s", Utils::GetErrno());
        return PROFILING_FAILED;
    }

    return PROFILING_SUCCESS;
}

void LocalSocket::Close(int32_t& fd)
{
    if (fd >= 0) {
        (void)OsalClose(fd);
        fd = -1;
    }
}
} // namespace socket
} // namespace common
} // namespace dvvp
} // namespace analysis
