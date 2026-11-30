/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef DUMP_TENSOR_H
#define DUMP_TENSOR_H

#include "adump_pub.h"

namespace Adx {
class DumpTensor {
public:
    template <typename TensorInfoT>
    explicit DumpTensor(const TensorInfoT& tensorInfo)
        : type_(tensorInfo.type),
          dataType_(tensorInfo.dataType),
          format_(tensorInfo.format),
          shape_(tensorInfo.shape),
          originShape_(tensorInfo.originShape),
          size_(tensorInfo.tensorSize),
          address_(tensorInfo.tensorAddr),
          addrType_(tensorInfo.addrType),
          argsOffSet_(tensorInfo.argsOffSet)
    {}

    ~DumpTensor() = default;
    int32_t GetDataType() const;
    int32_t GetFormat() const;
    std::vector<int64_t> GetShape() const;
    std::vector<int64_t> GetOriginShape() const;
    size_t GetSize() const;
    const void* GetAddress() const;
    void SetAddress(const void* address);
    AddressType GetAddressType() const;
    uint32_t GetArgsOffSet() const;
    // 下发：登记/反查用——DumpTensor → TensorInfo（登记缓存/数据回传 数据载体）。
    // type 构造时捕获（GetInputOutputTensors 已按 type 分 input/output 桶，语境在桶上），
    // 无需调用方再传；placement 不存（登记缓存 场景必为 kOnDeviceHbm——分桶时已过滤，写死）。
    TensorInfo ToTensorInfo() const
    {
        TensorInfo tensor{};
        tensor.type = type_;
        tensor.tensorSize = size_;
        tensor.format = format_;
        tensor.dataType = dataType_;
        tensor.tensorAddr = const_cast<int64_t*>(reinterpret_cast<const int64_t*>(address_));
        tensor.addrType = addrType_;
        tensor.placement = TensorPlacement::kOnDeviceHbm;
        tensor.argsOffSet = argsOffSet_;
        tensor.shape = shape_;
        tensor.originShape = originShape_;
        return tensor;
    }

private:
    TensorType type_;
    int32_t dataType_;
    int32_t format_;
    std::vector<int64_t> shape_;
    std::vector<int64_t> originShape_;
    size_t size_;
    const void* address_;
    AddressType addrType_;
    uint32_t argsOffSet_;
};
} // namespace Adx
#endif // DUMP_TENSOR_H