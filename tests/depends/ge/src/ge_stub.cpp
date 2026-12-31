/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
#include "acl_stub.h"

namespace {
std::string STAGES_STR = "[TEST][TEST]";
}

uint32_t aclStub::InitializePlatformInfo() { return 0; }

uint32_t aclStub::GetPlatformInfos(
    const std::string SoCVersion, fe::PlatFormInfos& platformInfo, fe::OptionalInfos& optionalInfo)
{
    return 0;
}

uint32_t aclStub::InitRuntimePlatformInfos(const std::string& SoCVersion) { return 0; }

uint32_t aclStub::GetRuntimePlatformInfosByDevice(const uint32_t& device_id, fe::PlatFormInfos& platform_infos)
{
    return 0;
}

bool aclStub::GetPlatformResWithLock(const std::string& label, std::map<std::string, std::string>& res) { return true; }

bool aclStub::GetPlatformResWithLock(const string& label, const string& key, string& val) { return true; }

uint32_t aclStub::UpdateRuntimePlatformInfosByDevice(const uint32_t& device_id, fe::PlatFormInfos& platform_infos)
{
    return 0;
}

std::unique_ptr<const char_t[]> aclStub::GetErrMgrErrorMessage()
{
    const char* str = "default";
    std::unique_ptr<const char[]> errMsg(new char[std::strlen(str) + 1]);
    std::strcpy(const_cast<char*>(errMsg.get()), str);
    return errMsg;
}

int aclStub::Init() { return 0; }

int32_t aclStub::ReportPredefinedErrMsg(const char* errorCode, const ErrorMsgArgs& keys, const ErrorMsgArgs& values)
{
    (void)errorCode;
    (void)keys;
    (void)values;
    return 0;
}

int32_t aclStub::ReportInnerErrMsg(const char* errorCode, const char* message)
{
    (void)errorCode;
    (void)message;
    return 0;
}

int error_message::ErrMgrInit(error_message::ErrorMessageMode error_mode)
{
    (void)error_mode;
    return MockFunctionTest::aclStubInstance().Init();
}

std::unique_ptr<const char_t[]> error_message::GetErrMgrErrorMessage()
{
    return MockFunctionTest::aclStubInstance().GetErrMgrErrorMessage();
}

int32_t error_message::ReportPredefinedErrMsg(const char* error_code) { return 0; }

int32_t error_message::ReportPredefinedErrMsg(
    const char* error_code, const std::vector<const char*>& key, const std::vector<const char*>& value)
{
    return MockFunctionTest::aclStubInstance().ReportPredefinedErrMsg(error_code, key, value);
}

int32_t error_message::ReportInnerErrMsg(
    const char* file_name, const char* func, uint32_t line, const char* error_code, const char* format, ...)
{
    char message[4096] = {};
    va_list args;
    va_start(args, format);
    const int result = vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if ((result < 0) || (static_cast<size_t>(result) >= sizeof(message))) {
        return -1;
    }
    return MockFunctionTest::aclStubInstance().ReportInnerErrMsg(error_code, message);
}

namespace fe {
PlatformInfoManager::PlatformInfoManager() : init_flag_(false) {}

PlatformInfoManager::~PlatformInfoManager() {}

PlatformInfoManager& PlatformInfoManager::GeInstance()
{
    static PlatformInfoManager ge_platform_info;
    return ge_platform_info;
}

uint32_t PlatformInfoManager::InitRuntimePlatformInfos(const std::string& SoCVersion)
{
    return MockFunctionTest::aclStubInstance().InitRuntimePlatformInfos(SoCVersion);
}

uint32_t PlatformInfoManager::GetRuntimePlatformInfosByDevice(
    const uint32_t& device_id, PlatFormInfos& platform_infos, bool need_deep_copy)
{
    (void)need_deep_copy;
    return MockFunctionTest::aclStubInstance().GetRuntimePlatformInfosByDevice(device_id, platform_infos);
}

uint32_t PlatformInfoManager::UpdateRuntimePlatformInfosByDevice(
    const uint32_t& device_id, PlatFormInfos& platform_infos)
{
    return MockFunctionTest::aclStubInstance().UpdateRuntimePlatformInfosByDevice(device_id, platform_infos);
}

uint32_t fe::PlatformInfoManager::InitializePlatformInfo()
{
    return MockFunctionTest::aclStubInstance().InitializePlatformInfo();
}

uint32_t fe::PlatformInfoManager::GetPlatformInfos(
    const std::string SoCVersion, fe::PlatFormInfos& platformInfo, fe::OptionalInfos& optionalInfo)
{
    return MockFunctionTest::aclStubInstance().GetPlatformInfos(SoCVersion, platformInfo, optionalInfo);
}

bool PlatFormInfos::GetPlatformResWithLock(const std::string& label, std::map<std::string, std::string>& res)
{
    return MockFunctionTest::aclStubInstance().GetPlatformResWithLock(label, res);
}

bool PlatFormInfos::GetPlatformResWithLock(const string& label, const string& key, string& val)
{
    return MockFunctionTest::aclStubInstance().GetPlatformResWithLock(label, key, val);
}

void PlatFormInfos::SetPlatformResWithLock(const std::string& label, std::map<std::string, std::string>& res)
{
    return;
}
} // namespace fe

MockFunctionTest::MockFunctionTest() { ResetToDefaultMock(); }

MockFunctionTest& MockFunctionTest::aclStubInstance()
{
    static MockFunctionTest stub;
    return stub;
};

void MockFunctionTest::ResetToDefaultMock()
{
    // delegates the default actions of the RTS methods to aclStub
    ON_CALL(*this, aclReserveMemAddress)
        .WillByDefault([this](void** virPtr, size_t size, size_t alignment, void* expectPtr, uint64_t flags) {
            return aclStub::aclReserveMemAddress(virPtr, size, alignment, expectPtr, flags);
        });
    ON_CALL(*this, aclReleaseMemAddress).WillByDefault([this](void* virPtr) {
        return aclStub::aclReleaseMemAddress(virPtr);
    });
    ON_CALL(*this, aclMallocPhysical)
        .WillByDefault([this](rtDrvMemHandle* handle, size_t size, rtDrvMemProp_t* prop, uint64_t flags) {
            return aclStub::aclMallocPhysical(handle, size, prop, flags);
        });
    ON_CALL(*this, aclFreePhysical).WillByDefault([this](rtDrvMemHandle handle) {
        return aclStub::aclFreePhysical(handle);
    });
    ON_CALL(*this, aclMapMem)
        .WillByDefault([this](void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags) {
            return aclStub::aclMapMem(virPtr, size, offset, handle, flags);
        });
    ON_CALL(*this, aclUnmapMem).WillByDefault([this](void* virPtr) { return aclStub::aclUnmapMem(virPtr); });
    ON_CALL(*this, aclMemMapNoAccess)
        .WillByDefault([this](void* virPtr, size_t size, size_t offset, rtDrvMemHandle handle, uint64_t flags) {
            return aclStub::aclMemMapNoAccess(virPtr, size, offset, handle, flags);
        });
    ON_CALL(*this, aclMemSetAccess)
        .WillByDefault([this](void* virPtr, size_t size, rtMemAccessDesc* desc, size_t count) {
            return aclStub::aclMemSetAccess(virPtr, size, desc, count);
        });
    ON_CALL(*this, aclMemGetAccess).WillByDefault([this](void* virPtr, rtMemLocation* location, uint64_t* flag) {
        return aclStub::aclMemGetAccess(virPtr, location, flag);
    });
    ON_CALL(*this, aclMemRetainAllocationHandle).WillByDefault([this](void* virPtr, rtDrvMemHandle* handle) {
        return aclStub::aclMemRetainAllocationHandle(virPtr, handle);
    });
    ON_CALL(*this, aclMemGetAllocationPropertiesFromHandle)
        .WillByDefault([this](rtDrvMemHandle handle, rtDrvMemProp_t* prop) {
            return aclStub::aclMemGetAllocationPropertiesFromHandle(handle, prop);
        });
    ON_CALL(*this, aclMemGetAddressRange).WillByDefault([this](void* ptr, void** pbase, size_t* psize) {
        return aclStub::aclMemGetAddressRange(ptr, pbase, psize);
    });
    ON_CALL(*this, aclMemGetAllocationGranularity)
        .WillByDefault([this](rtDrvMemProp_t* prop, rtDrvMemGranularityOptions option, size_t* granularity) {
            return aclStub::aclMemGetAllocationGranularity(prop, option, granularity);
        });
    const auto exportToShareableHandle =
        [this](rtDrvMemHandle handle, rtDrvMemHandleType handleType, uint64_t flags, uint64_t* shareableHandle) {
            return aclStub::aclMemExportToShareableHandle(handle, handleType, flags, shareableHandle);
        };
    ON_CALL(*this, aclMemExportToShareableHandle).WillByDefault(exportToShareableHandle);
    const auto exportToShareableHandleV2 =
        [this](rtDrvMemHandle handle, aclrtMemSharedHandleType shareType, uint64_t flags, void* shareableHandle) {
            return aclStub::aclMemExportToShareableHandleV2(handle, shareType, flags, shareableHandle);
        };
    ON_CALL(*this, aclMemExportToShareableHandleV2).WillByDefault(exportToShareableHandleV2);
    ON_CALL(*this, aclMemImportFromShareableHandle)
        .WillByDefault([this](uint64_t shareableHandle, int32_t deviceId, rtDrvMemHandle* handle) {
            return aclStub::aclMemImportFromShareableHandle(shareableHandle, deviceId, handle);
        });
    ON_CALL(*this, aclMemImportFromShareableHandleV2)
        .WillByDefault([this](
                           const void* shareableHandle, aclrtMemSharedHandleType shareType, uint64_t flags,
                           int32_t deviceId, rtDrvMemHandle* handle) {
            return aclStub::aclMemImportFromShareableHandleV2(shareableHandle, shareType, flags, deviceId, handle);
        });
    ON_CALL(*this, aclMemSetPidToShareableHandle)
        .WillByDefault([this](uint64_t shareableHandle, int32_t* pid, uint32_t pidNum) {
            return aclStub::aclMemSetPidToShareableHandle(shareableHandle, pid, pidNum);
        });
    const auto setPidToShareableHandleV2 =
        [this](const void* shareableHandle, aclrtMemSharedHandleType shareType, int32_t* pid, uint32_t pidNum) {
            return aclStub::aclMemSetPidToShareableHandleV2(shareableHandle, shareType, pid, pidNum);
        };
    ON_CALL(*this, aclMemSetPidToShareableHandleV2).WillByDefault(setPidToShareableHandleV2);
    ON_CALL(*this, aclMemMapSelectedLink)
        .WillByDefault([this](void* virPtrDst, size_t size, void* virPtrSrc, uint32_t linkIdx) {
            return aclStub::aclMemMapSelectedLink(virPtrDst, size, virPtrSrc, linkIdx);
        });
    ON_CALL(*this, aclMemMapSetLink).WillByDefault([this](rtDrvMemHandle handle, aclrtMemLinkType adviceLink) {
        return aclStub::aclMemMapSetLink(handle, adviceLink);
    });
    ON_CALL(*this, aclMemRegisterUbSegment).WillByDefault([this](void* addr, size_t size) {
        return aclStub::aclMemRegisterUbSegment(addr, size);
    });
    const auto getHandleForAddressRange =
        [this](void* ptr, size_t size, aclrtMemRangeHandleType handleType, uint64_t flags, void* handle) {
            return aclStub::aclMemGetHandleForAddressRange(ptr, size, handleType, flags, handle);
        };
    ON_CALL(*this, aclMemGetHandleForAddressRange).WillByDefault(getHandleForAddressRange);
    ON_CALL(*this, aclGetDevice).WillByDefault([this](int32_t* deviceId) { return aclStub::aclGetDevice(deviceId); });
    ON_CALL(*this, rtEventGetTimeStamp).WillByDefault([this](uint64_t* timestamp, rtEvent_t evt) {
        return aclStub::rtEventGetTimeStamp(timestamp, evt);
    });
    ON_CALL(*this, rtSetDeviceFlags).WillByDefault([this](uint32_t flags) { return aclStub::rtSetDeviceFlags(flags); });
    ON_CALL(*this, rtGetDeviceFlags).WillByDefault([this](uint32_t* flags) {
        return aclStub::rtGetDeviceFlags(flags);
    });
    ON_CALL(*this, rtDvppMallocWithFlag)
        .WillByDefault([this](void** devPtr, uint64_t size, uint32_t flag, uint16_t moduleId) {
            return aclStub::rtDvppMallocWithFlag(devPtr, size, flag, moduleId);
        });
    ON_CALL(*this, rtDvppMalloc).WillByDefault([this](void** devPtr, uint64_t size, uint16_t moduleId) {
        return aclStub::rtDvppMalloc(devPtr, size, moduleId);
    });
    ON_CALL(*this, rtDvppFree).WillByDefault([this](void* devPtr) { return aclStub::rtDvppFree(devPtr); });
    ON_CALL(*this, rtMalloc).WillByDefault([this](void** devPtr, uint64_t size, rtMemType_t type, uint16_t moduleId) {
        return aclStub::rtMalloc(devPtr, size, type, moduleId);
    });
    ON_CALL(*this, rtMemAllocManaged)
        .WillByDefault([this](void** ptr, uint64_t size, uint32_t flag, const uint16_t moduleId) {
            return aclStub::rtMemAllocManaged(ptr, size, flag, moduleId);
        });
    ON_CALL(*this, rtMemManagedAdvise)
        .WillByDefault([this](const void* const ptr, uint64_t size, uint16_t advise, rtMemManagedLocation location) {
            return aclStub::rtMemManagedAdvise(ptr, size, advise, location);
        });
    ON_CALL(*this, rtMemManagedGetAttr)
        .WillByDefault(
            [this](rtMemManagedRangeAttribute attribute, const void* ptr, size_t size, void* data, size_t dataSize) {
                return aclStub::rtMemManagedGetAttr(attribute, ptr, size, data, dataSize);
            });
    ON_CALL(*this, rtMemManagedGetAttrs)
        .WillByDefault([this](
                           rtMemManagedRangeAttribute* attributes, size_t numAttributes, const void* ptr, size_t size,
                           void** data, size_t* dataSizes) {
            return aclStub::rtMemManagedGetAttrs(attributes, numAttributes, ptr, size, data, dataSizes);
        });
    ON_CALL(*this, rtFree).WillByDefault([this](void* devPtr) { return aclStub::rtFree(devPtr); });
    const auto mallocDevice = [](void** devPtr, uint64_t, aclrtMemMallocPolicy, uint64_t alignedSize, rtMemType_t,
                                 uint16_t) {
        *devPtr = malloc(alignedSize);
        return ACL_SUCCESS;
    };
    ON_CALL(*this, aclrtMalloc).WillByDefault(mallocDevice);
    ON_CALL(*this, aclrtMallocCached).WillByDefault(mallocDevice);
    ON_CALL(*this, aclrtMallocHost).WillByDefault([](void** hostPtr, uint64_t size, uint16_t) {
        *hostPtr = malloc(size);
        return ACL_SUCCESS;
    });
    ON_CALL(*this, aclrtFree).WillByDefault([this](void* devPtr) { return aclStub::aclrtFree(devPtr); });
    ON_CALL(*this, aclrtFreeHost).WillByDefault([this](void* hostPtr) { return aclStub::aclrtFreeHost(hostPtr); });
    ON_CALL(*this, aclrtFreeWithDevSync).WillByDefault([this](void* devPtr) {
        return aclStub::aclrtFreeWithDevSync(devPtr);
    });
    ON_CALL(*this, aclrtFreeHostWithDevSync).WillByDefault([this](void* hostPtr) {
        return aclStub::aclrtFreeHostWithDevSync(hostPtr);
    });
    ON_CALL(*this, rtMallocHost).WillByDefault([this](void** hostPtr, uint64_t size, uint16_t moduleId) {
        return aclStub::rtMallocHost(hostPtr, size, moduleId);
    });
    ON_CALL(*this, rtFreeHost).WillByDefault([this](void* devPtr) { return aclStub::rtFreeHost(devPtr); });
    ON_CALL(*this, rtFreeWithDevSync).WillByDefault([this](void* devPtr) {
        return aclStub::rtFreeWithDevSync(devPtr);
    });
    ON_CALL(*this, rtFreeHostWithDevSync).WillByDefault([this](void* hostPtr) {
        return aclStub::rtFreeHostWithDevSync(hostPtr);
    });
    ON_CALL(*this, rtMallocCached)
        .WillByDefault([this](void** devPtr, uint64_t size, rtMemType_t type, uint16_t moduleId) {
            return aclStub::rtMallocCached(devPtr, size, type, moduleId);
        });
    ON_CALL(*this, rtMemcpy)
        .WillByDefault([this](void* dst, uint64_t destMax, const void* src, uint64_t count, rtMemcpyKind_t kind) {
            return aclStub::rtMemcpy(dst, destMax, src, count, kind);
        });
    ON_CALL(*this, rtMemGetHandleForAddressRange)
        .WillByDefault([this](void* ptr, size_t size, rtMemRangeHandleType handleType, uint64_t flags, void* handle) {
            return aclStub::rtMemGetHandleForAddressRange(ptr, size, handleType, flags, handle);
        });
    ON_CALL(*this, GetErrMgrErrorMessage).WillByDefault([this]() { return aclStub::GetErrMgrErrorMessage(); });
    ON_CALL(*this, ReportPredefinedErrMsg)
        .WillByDefault([this](const char* errorCode, const ErrorMsgArgs& keys, const ErrorMsgArgs& values) {
            return aclStub::ReportPredefinedErrMsg(errorCode, keys, values);
        });
    ON_CALL(*this, ReportInnerErrMsg).WillByDefault([this](const char* errorCode, const char* message) {
        return aclStub::ReportInnerErrMsg(errorCode, message);
    });
    ON_CALL(*this, rtHostMemMapCapabilities)
        .WillByDefault([this](uint32_t deviceId, rtHacType hacType, rtHostMemMapCapability* capabilities) {
            return aclStub::rtHostMemMapCapabilities(deviceId, hacType, capabilities);
        });
}
