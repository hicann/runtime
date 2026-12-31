/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "platform/platform_info.h"
#include "platform_info_stub.h"

namespace {
constexpr uint64_t DEFAULT_L0A_SIZE = 100;
constexpr uint64_t DEFAULT_L0B_SIZE = 200;
constexpr uint64_t DEFAULT_L0C_SIZE = 300;
constexpr uint64_t DEFAULT_L1_SIZE = 400;
constexpr uint64_t DEFAULT_UB_SIZE = 500;

uint32_t g_stubPlatformInfoInitRet = 0;
uint32_t g_stubPlatformInfoRet = 0;
uint64_t g_stubPlatformInfoL0aSize = DEFAULT_L0A_SIZE;
uint64_t g_stubPlatformInfoL0bSize = DEFAULT_L0B_SIZE;
uint64_t g_stubPlatformInfoL0cSize = DEFAULT_L0C_SIZE;
uint64_t g_stubPlatformInfoL1Size = DEFAULT_L1_SIZE;
uint64_t g_stubPlatformInfoUbSize = DEFAULT_UB_SIZE;
} // namespace

void SetStubPlatformInfoInitRet(uint32_t ret) { g_stubPlatformInfoInitRet = ret; }

void SetStubPlatformInfoRet(uint32_t ret) { g_stubPlatformInfoRet = ret; }

void SetStubPlatformInfoAicoreSize(
    uint64_t l0aSize, uint64_t l0bSize, uint64_t l0cSize, uint64_t l1Size, uint64_t ubSize)
{
    g_stubPlatformInfoL0aSize = l0aSize;
    g_stubPlatformInfoL0bSize = l0bSize;
    g_stubPlatformInfoL0cSize = l0cSize;
    g_stubPlatformInfoL1Size = l1Size;
    g_stubPlatformInfoUbSize = ubSize;
}

void ResetStubPlatformInfo()
{
    g_stubPlatformInfoInitRet = 0;
    g_stubPlatformInfoRet = 0;
    g_stubPlatformInfoL0aSize = DEFAULT_L0A_SIZE;
    g_stubPlatformInfoL0bSize = DEFAULT_L0B_SIZE;
    g_stubPlatformInfoL0cSize = DEFAULT_L0C_SIZE;
    g_stubPlatformInfoL1Size = DEFAULT_L1_SIZE;
    g_stubPlatformInfoUbSize = DEFAULT_UB_SIZE;
}

namespace fe {
PlatformInfoManager::PlatformInfoManager() : init_flag_(false), runtime_init_flag_(false), opti_compilation_info_() {}

PlatformInfoManager::~PlatformInfoManager() {}

PlatformInfoManager& PlatformInfoManager::Instance()
{
    static PlatformInfoManager platform_info;
    return platform_info;
}

PlatformInfoManager& PlatformInfoManager::GeInstance()
{
    static PlatformInfoManager ge_platform_info;
    return ge_platform_info;
}

uint32_t PlatformInfoManager::GetPlatformInfoWithOutSocVersion(
    PlatformInfo& platform_info, OptionalInfo& opti_compilation_info)
{
    return 0;
}

uint32_t fe::PlatformInfoManager::InitializePlatformInfo() { return g_stubPlatformInfoInitRet; }

uint32_t PlatformInfoManager::GetPlatformInfo(
    const string SoCVersion, PlatformInfo& platform_info, OptionalInfo& opti_compilation_info)
{
    (void)SoCVersion;
    (void)opti_compilation_info;
    if (g_stubPlatformInfoRet != 0U) {
        return g_stubPlatformInfoRet;
    }
    platform_info.vector_core_spec.ub_size = 262144;
    platform_info.soc_info.ai_core_cnt = 8;
    platform_info.soc_info.vector_core_cnt = 7;
    platform_info.ai_core_spec.l0_a_size = g_stubPlatformInfoL0aSize;
    platform_info.ai_core_spec.l0_b_size = g_stubPlatformInfoL0bSize;
    platform_info.ai_core_spec.l0_c_size = g_stubPlatformInfoL0cSize;
    platform_info.ai_core_spec.l1_size = g_stubPlatformInfoL1Size;
    platform_info.ai_core_spec.ub_size = g_stubPlatformInfoUbSize;
    return 0;
}
} // namespace fe
