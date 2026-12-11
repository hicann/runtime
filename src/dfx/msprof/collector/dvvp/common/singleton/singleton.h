/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ANALYSIS_DVVP_COMMON_SINGLETON_SINGLETON_H
#define ANALYSIS_DVVP_COMMON_SINGLETON_SINGLETON_H

#include <atomic>
#include <mutex>

namespace analysis {
namespace dvvp {
namespace common {
namespace singleton {
// 所有 Singleton<T> 共享的"已析构"标志，任一实例析构后置位。
inline std::atomic<bool>& SingletonDestroyedFlag()
{
    static std::atomic<bool> flag{false};
    return flag;
}

template <class T>
class Singleton {
public:
    static T* instance()
    {
        static T value;
        static std::atomic<bool> registered{false};
        // 仅首次调用登记实例地址，供析构时判断是否为 instance() 持有的对象。
        if (!registered.load(std::memory_order_acquire)) {
            InstanceAddress().store(static_cast<Singleton<T>*>(&value), std::memory_order_release);
            registered.store(true, std::memory_order_release);
        }
        return &value;
    }
    // 任一通过 instance() 获取的单例析构后返回 true。
    static bool destroyed() { return SingletonDestroyedFlag().load(std::memory_order_acquire); }
    virtual ~Singleton()
    {
        // 仅 instance() 持有的对象析构才置位，栈对象析构不影响该标志。
        if (this == InstanceAddress().load(std::memory_order_acquire)) {
            SingletonDestroyedFlag().store(true, std::memory_order_release);
        }
    }

protected:
    Singleton() {}                          // ctor hidden
    Singleton(Singleton const&);            // copy ctor hidden
    Singleton& operator=(Singleton const&); // assign op. hidden

private:
    static std::atomic<void*>& InstanceAddress()
    {
        static std::atomic<void*> address{nullptr};
        return address;
    }
};
} // namespace singleton
} // namespace common
} // namespace dvvp
} // namespace analysis

#endif
