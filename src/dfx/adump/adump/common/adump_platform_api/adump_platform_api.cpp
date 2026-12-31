/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "adump_platform_api.h"
#include "platform/platform_info.h"
#include "adump_platform_manager.h"
#include "adx_log.h"

namespace Adx {
namespace {
bool GetPlatformInfo(const std::string& socVersion, fe::PlatformInfo& platInfo, fe::OptionalInfo& optionalInfo)
{
    const uint32_t initRet = fe::PlatformInfoManager::GeInstance().InitializePlatformInfo();
    if (initRet != 0U) {
        IDE_LOGW("Init platform info failed, socVersion: %s, ret: %u.", socVersion.c_str(), initRet);
        return false;
    }
    const uint32_t ret = fe::PlatformInfoManager::GeInstance().GetPlatformInfo(socVersion, platInfo, optionalInfo);
    if (ret != 0U) {
        IDE_LOGW("Failed to get platform info, socVersion: %s, ret: %u.", socVersion.c_str(), ret);
        return false;
    }
    return true;
}
} // namespace

bool AdumpPlatformApi::GetUBSizeAndCoreNum(const std::string& socVersion, PlatformType platform, PlatformData& data)
{
    fe::PlatformInfo platInfo{};
    fe::OptionalInfo optionalInfo{};
    if (!GetPlatformInfo(socVersion, platInfo, optionalInfo)) {
        return false;
    }

    auto plat = PlatformReflection<DataDumpInterface>::CreatePlatform(platform);
    IDE_CTRL_VALUE_FAILED(
        plat != nullptr, return false, "Current chip type %u is not adapted.", static_cast<uint32_t>(platform));
    if (plat->IsUbFromAiCore()) {
        data.ubSize = platInfo.ai_core_spec.ub_size;
    } else {
        data.ubSize = platInfo.vector_core_spec.ub_size;
    }
    data.aiCoreCnt = platInfo.soc_info.ai_core_cnt;
    data.vectCoreCnt = platInfo.soc_info.vector_core_cnt;
    return true;
}

bool AdumpPlatformApi::GetAicoreSizeInfo(const std::string& socVersion, BufferSize& bufferSize)
{
    fe::PlatformInfo platInfo{};
    fe::OptionalInfo optionalInfo{};
    if (!GetPlatformInfo(socVersion, platInfo, optionalInfo)) {
        return false;
    }

    bufferSize.l0aSize = platInfo.ai_core_spec.l0_a_size;
    bufferSize.l0bSize = platInfo.ai_core_spec.l0_b_size;
    bufferSize.l0cSize = platInfo.ai_core_spec.l0_c_size;
    bufferSize.l1Size = platInfo.ai_core_spec.l1_size;
    bufferSize.ubSize = platInfo.ai_core_spec.ub_size;
    return true;
}
} // namespace Adx
