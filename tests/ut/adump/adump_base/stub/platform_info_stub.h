/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef TEST_PLATFORM_INFO_STUB_H
#define TEST_PLATFORM_INFO_STUB_H

#include <cstdint>

// 设置 fe::PlatformInfoManager::InitializePlatformInfo() 桩返回值
void SetStubPlatformInfoInitRet(uint32_t ret);

// 设置 fe::PlatformInfoManager::GetPlatformInfo() 桩返回值（非 0 时不填充数据）
void SetStubPlatformInfoRet(uint32_t ret);

// 设置 fe::PlatformInfoManager::GetPlatformInfo() 填充的本地内存容量五项
void SetStubPlatformInfoAicoreSize(
    uint64_t l0aSize, uint64_t l0bSize, uint64_t l0cSize, uint64_t l1Size, uint64_t ubSize);

// 恢复桩默认行为：初始化与读取均成功，五项为 100/200/300/400/500
void ResetStubPlatformInfo();

#endif // TEST_PLATFORM_INFO_STUB_H
