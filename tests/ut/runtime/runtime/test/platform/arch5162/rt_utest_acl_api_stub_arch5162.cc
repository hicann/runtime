/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstdint>
#include <initializer_list>
#include <type_traits>

#include "aclrt/set_device_vxx.h"
#include "acl_rt_impl.h"
#include "gtest/gtest.h"
#include "rt_inner_device.h"

namespace {
template <aclError expectedValue>
struct AclErrorPolicy {
    template <typename ReturnType>
    static ReturnType Expected()
    {
        return static_cast<ReturnType>(expectedValue);
    }
};

using RtFeatureNotSupportPolicy = AclErrorPolicy<ACL_ERROR_RT_FEATURE_NOT_SUPPORT>;
using AclFeatureUnsupportedPolicy = AclErrorPolicy<ACL_ERROR_FEATURE_UNSUPPORTED>;
using InvalidExceptionInfoPolicy = AclErrorPolicy<ACL_ERROR_INVALID_EXCEPTION_INFO>;
using CountOneNullGuardPolicy = AclErrorPolicy<ACL_ERROR_INVALID_PARAM>;
using RunModeDeviceNullGuardPolicy = AclErrorPolicy<ACL_ERROR_INVALID_PARAM>;
using DelegatedMallocFlowPolicy = AclErrorPolicy<ACL_ERROR_INVALID_PARAM>;
using SuccessNoopPolicy = AclErrorPolicy<ACL_SUCCESS>;

struct NullptrPolicy {
    template <typename ReturnType>
    static ReturnType Expected()
    {
        return nullptr;
    }
};

struct ZeroPolicy {
    template <typename ReturnType>
    static ReturnType Expected()
    {
        return ReturnType{};
    }
};

struct VoidNoopPolicy {};

template <typename T>
typename std::enable_if<!std::is_reference<T>::value, T>::type DefaultArgument()
{
    return T{};
}

template <typename T>
typename std::enable_if<std::is_lvalue_reference<T>::value, T>::type DefaultArgument()
{
    static typename std::remove_reference<T>::type value{};
    return value;
}

template <typename ReturnType, typename... Args>
ReturnType InvokeWithDefaultArguments(ReturnType (*api)(Args...))
{
    return api(DefaultArgument<Args>()...);
}

template <typename Policy, typename ReturnType, typename... Args>
void VerifyStub(Policy, ReturnType (*impl)(Args...), ReturnType (*api)(Args...))
{
    const ReturnType expected = Policy::template Expected<ReturnType>();
    EXPECT_EQ(InvokeWithDefaultArguments(impl), expected);
    EXPECT_EQ(InvokeWithDefaultArguments(api), expected);
}

template <typename... Args>
void VerifyStub(VoidNoopPolicy, void (*impl)(Args...), void (*api)(Args...))
{
    InvokeWithDefaultArguments(impl);
    InvokeWithDefaultArguments(api);
}
} // namespace

#define ACL_STUB_POLICY_RT_FEATURE_NOT_SUPPORT RtFeatureNotSupportPolicy
#define ACL_STUB_POLICY_ACL_FEATURE_UNSUPPORTED AclFeatureUnsupportedPolicy
#define ACL_STUB_POLICY_INVALID_EXCEPTION_INFO InvalidExceptionInfoPolicy
#define ACL_STUB_POLICY_NULLPTR NullptrPolicy
#define ACL_STUB_POLICY_ZERO ZeroPolicy
#define ACL_STUB_POLICY_VOID_NOOP VoidNoopPolicy
#define ACL_STUB_POLICY_COUNT_ONE CountOneNullGuardPolicy
#define ACL_STUB_POLICY_RUN_MODE_DEVICE RunModeDeviceNullGuardPolicy
#define ACL_STUB_POLICY_DELEGATE_ACLRT_MALLOC DelegatedMallocFlowPolicy
#define ACL_STUB_POLICY_SUCCESS_NOOP SuccessNoopPolicy
#define ACL_STUB_POLICY_INNER(policy) ACL_STUB_POLICY_##policy
#define ACL_STUB_POLICY(policy) ACL_STUB_POLICY_INNER(policy)
#define ACL_API_CATALOG_VERSION(version)
#define ACL_API_REAL_PROVIDER_COUNT(count)
#define ACL_API_STUB(name, policy) \
    TEST(Arch5162AclEntryStubTest, name) { VerifyStub(ACL_STUB_POLICY(policy){}, &name##Impl, &name); }

#include <arch5162_unsupported_acl_api.def>

TEST(Arch5162AclEntryStubTest, ProfTraceSucceedsWithoutChangingUserData)
{
    uint64_t userdata[] = {1ULL, 2ULL, 3ULL};
    for (const int32_t length : {-1, 0, static_cast<int32_t>(sizeof(userdata))}) {
        EXPECT_EQ(aclrtProfTrace(userdata, length, nullptr), ACL_SUCCESS);
        EXPECT_EQ(aclrtProfTraceImpl(userdata, length, nullptr), ACL_SUCCESS);
        EXPECT_EQ(userdata[0], 1ULL);
        EXPECT_EQ(userdata[1], 2ULL);
        EXPECT_EQ(userdata[2], 3ULL);
    }
}

TEST(Arch5162AclEntryStubTest, DeviceFlagsPreserveOutput)
{
    for (const uint32_t mode : {0U, 1U, 2U, 4U, 3U, UINT32_MAX}) {
        EXPECT_EQ(aclrtSetDeviceFlags(mode), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
        EXPECT_EQ(aclrtSetDeviceFlagsImpl(mode), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    }
    uint32_t flags = UINT32_MAX;
    EXPECT_EQ(aclrtGetDeviceFlags(&flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
    EXPECT_EQ(aclrtGetDeviceFlagsImpl(&flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
    EXPECT_EQ(aclrtGetDeviceFlags(nullptr), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(rtGetDeviceFlags(&flags), ACL_ERROR_RT_FEATURE_NOT_SUPPORT);
    EXPECT_EQ(flags, UINT32_MAX);
}

TEST(Arch5162AclEntryStubTest, GetDeviceCountReportsSingleDevice)
{
    uint32_t count = 0U;
    EXPECT_EQ(aclrtGetDeviceCount(&count), ACL_SUCCESS);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(aclrtGetDeviceCountImpl(&count), ACL_SUCCESS);
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(aclrtGetDeviceCount(nullptr), ACL_ERROR_INVALID_PARAM);
}

TEST(Arch5162AclEntryStubTest, GetRunModeReportsDevice)
{
    aclrtRunMode runMode = ACL_HOST;
    EXPECT_EQ(aclrtGetRunMode(&runMode), ACL_SUCCESS);
    EXPECT_EQ(runMode, ACL_DEVICE);
    runMode = ACL_HOST;
    EXPECT_EQ(aclrtGetRunModeImpl(&runMode), ACL_SUCCESS);
    EXPECT_EQ(runMode, ACL_DEVICE);
    EXPECT_EQ(aclrtGetRunMode(nullptr), ACL_ERROR_INVALID_PARAM);
    EXPECT_EQ(aclrtGetRunModeImpl(nullptr), ACL_ERROR_INVALID_PARAM);
}

TEST(Arch5162AclEntryStubTest, MallocWithCfgFollowsMallocFlow)
{
    for (const aclrtMemMallocPolicy policy : {ACL_MEM_MALLOC_HUGE_FIRST, ACL_MEM_MALLOC_NORMAL_ONLY}) {
        void* withCfgPtr = nullptr;
        void* mallocPtr = nullptr;
        const aclError withCfgError = aclrtMallocWithCfg(&withCfgPtr, 1U, policy, nullptr);
        const aclError mallocError = aclrtMalloc(&mallocPtr, 1U, policy);
        EXPECT_EQ(withCfgError, mallocError);
        EXPECT_EQ(aclrtMallocWithCfg(nullptr, 1U, policy, nullptr), ACL_ERROR_INVALID_PARAM);
        EXPECT_EQ(aclrtMallocWithCfgImpl(nullptr, 1U, policy, nullptr), ACL_ERROR_INVALID_PARAM);
    }
}

#undef ACL_API_STUB
#undef ACL_API_REAL_PROVIDER_COUNT
#undef ACL_API_CATALOG_VERSION
#undef ACL_STUB_POLICY
#undef ACL_STUB_POLICY_INNER
#undef ACL_STUB_POLICY_DELEGATE_ACLRT_MALLOC
#undef ACL_STUB_POLICY_SUCCESS_NOOP
#undef ACL_STUB_POLICY_COUNT_ONE
#undef ACL_STUB_POLICY_RUN_MODE_DEVICE
#undef ACL_STUB_POLICY_VOID_NOOP
#undef ACL_STUB_POLICY_ZERO
#undef ACL_STUB_POLICY_NULLPTR
#undef ACL_STUB_POLICY_INVALID_EXCEPTION_INFO
#undef ACL_STUB_POLICY_ACL_FEATURE_UNSUPPORTED
#undef ACL_STUB_POLICY_RT_FEATURE_NOT_SUPPORT
