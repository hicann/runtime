/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "platform/platform_infos_def.h"
#include "platform_infos_impl.h"
#include "platform_infos_utils.h"
#include "platform_log.h"
#ifndef _OPEN_SOURCE_LLT_
#include "proto/platform_infos.pb.h"
#endif

namespace fe {
#ifndef _OPEN_SOURCE_LLT_
using ProtoBufString = std::string;
using ProtoListDType = platform::tiling::ListDType;
using ProtoPlatformMap = platform::tiling::PlatformMap;
using ProtoBufStringVecMap = ascend_private::protobuf::Map<ProtoBufString, ProtoListDType>;
using ProtoBufStringMapMap = ascend_private::protobuf::Map<ProtoBufString, ProtoPlatformMap>;

static void GetVecMapInfoFromProtoBuf(
    ProtoBufStringVecMap* protoMap, std::map<std::string, std::vector<std::string>>& dstMap)
{
    for (auto mapIter = protoMap->begin(); mapIter != protoMap->end(); ++mapIter) {
        const std::string curMapKey = mapIter->first;
        PF_LOGD("curMapKey:%s", curMapKey.c_str());
        std::vector<std::string> tempVec;
        for (auto index = 0; index < mapIter->second.dtype_size(); index++) {
            tempVec.push_back(mapIter->second.dtype(index));
            PF_LOGD("insert value:%s", mapIter->second.dtype(index).c_str());
        }
        dstMap[curMapKey] = tempVec;
    }
}

static void GetMapMapInfoFromProtoBuf(
    ProtoBufStringMapMap* protoMap, std::map<std::string, std::map<std::string, std::string>>& dstMap)
{
    for (auto mapIter = protoMap->begin(); mapIter != protoMap->end(); ++mapIter) {
        const std::string curMapKey = mapIter->first;
        PF_LOGD("curMapKey:%s", curMapKey.c_str());
        std::map<std::string, std::string> tempMap;
        ProtoPlatformMap& protoTmpMap = mapIter->second;
        for (auto secondIter = protoTmpMap.platform_map().begin(); secondIter != protoTmpMap.platform_map().end();
             ++secondIter) {
            tempMap[secondIter->first] = secondIter->second;
            PF_LOGD("insert key:%s, value:%s", secondIter->first.c_str(), secondIter->second.c_str());
        }
        dstMap[curMapKey] = tempMap;
    }
}
#endif

std::string PlatFormInfos::SaveToBuffer()
{
#ifdef _OPEN_SOURCE_LLT_
    PF_LOGW("_OPEN_SOURCE_LLT_ is defined");
    return "";
#else
    platform::tiling::PlatformInfosDef platformInfosDef;
    for (const auto& iter : GetAICoreIntrinsicDtype()) {
        const auto& dtypes = iter.second;
        platform::tiling::ListDType listDtype;
        for (const auto& dtype : dtypes) {
            listDtype.add_dtype(dtype);
        }
        platformInfosDef.mutable_ai_core_intrinsic_dtype_map()->insert({iter.first, listDtype});
    }
    for (const auto& iter : GetVectorCoreIntrinsicDtype()) {
        const auto& dtypes = iter.second;
        platform::tiling::ListDType listDtype;
        for (const auto& dtype : dtypes) {
            listDtype.add_dtype(dtype);
        }
        platformInfosDef.mutable_vector_core_intrinsic_dtype_map()->insert({iter.first, listDtype});
    }
    for (const auto& iter : GetFixPipeDtypeMap()) {
        const auto& dtypes = iter.second;
        platform::tiling::ListDType listDtype;
        for (const auto& dtype : dtypes) {
            listDtype.add_dtype(dtype);
        }
        platformInfosDef.mutable_fixpipe_dtype_map()->insert({iter.first, listDtype});
    }

    std::map<std::string, std::map<std::string, std::string>> res;
    (void)GetPlatformResWithLock(res);
    for (const auto& iter : res) {
        platform::tiling::PlatformMap platformMap;
        for (const auto& info : iter.second) {
            platformMap.mutable_platform_map()->insert({info.first, info.second});
        }
        platformInfosDef.mutable_platform_res_map()->insert({iter.first, platformMap});
    }
    return platformInfosDef.SerializeAsString();
#endif
}

bool PlatFormInfos::LoadFromBuffer(const char* bufPtr, const size_t bufLen)
{
#ifdef _OPEN_SOURCE_LLT_
    (void)(bufPtr);
    (void)(bufLen);
    return true;
#else
    if (platform_infos_impl_ == nullptr) {
        bool ret = InitByInstance();
        if (!ret) {
            PF_LOGE("PlatFormInfos init failed.");
            return false;
        }
    }
    platform::tiling::PlatformInfosDef platformDefInfos;
    bool parseRet = platformDefInfos.ParseFromArray(bufPtr, bufLen);
    if (!parseRet) {
        PF_LOGE("Parse proto failed.");
        return false;
    }
    std::map<std::string, std::vector<std::string>> aiCoreIntrinsicDtypesMap;
    std::map<std::string, std::vector<std::string>> aiVectorIntrinsicDtypesMap;
    std::map<std::string, std::map<std::string, std::string>> platformResMap;
    std::map<std::string, std::vector<std::string>> fixPipeDtypeMap;

    GetVecMapInfoFromProtoBuf(platformDefInfos.mutable_ai_core_intrinsic_dtype_map(), aiCoreIntrinsicDtypesMap);
    GetVecMapInfoFromProtoBuf(platformDefInfos.mutable_vector_core_intrinsic_dtype_map(), aiVectorIntrinsicDtypesMap);
    GetMapMapInfoFromProtoBuf(platformDefInfos.mutable_platform_res_map(), platformResMap);
    GetVecMapInfoFromProtoBuf(platformDefInfos.mutable_fixpipe_dtype_map(), fixPipeDtypeMap);

    std::lock_guard<std::mutex> lock_guard(plt_info_mutex);
    platform_infos_impl_->SetAICoreIntrinsicDtype(aiCoreIntrinsicDtypesMap);
    platform_infos_impl_->SetVectorCoreIntrinsicDtype(aiVectorIntrinsicDtypesMap);
    for (auto iter = platformResMap.begin(); iter != platformResMap.end(); ++iter) {
        platform_infos_impl_->SetPlatformRes(iter->first, iter->second);
    }
    platform_infos_impl_->SetFixPipeDtypeMap(fixPipeDtypeMap);

    return true;
#endif
}
} // namespace fe
