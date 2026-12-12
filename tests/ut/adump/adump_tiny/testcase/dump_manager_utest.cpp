/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <fstream>
#include <functional>
#include <thread>
#include "mockcpp/mockcpp.hpp"
#include "dump_manager.h"
#include "dump_config_converter.h"

using namespace Adx;
#define JSON_BASE ADUMP_BASE_DIR "ut/adump_base/stub/data/json/"
class TinyDumpManagerUtest : public testing::Test {
protected:
    virtual void SetUp() {}
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(TinyDumpManagerUtest, Test_SetDumpConfig_WithMemory)
{
    std::string configData = "{\"dump_path\":\"/tmp\"}";
    int32_t ret = DumpManager::Instance().SetDumpConfig(configData.c_str(), configData.size(), "/tmp");
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_SetDumpConfig_WithMemory_NullParams)
{
    int32_t ret = DumpManager::Instance().SetDumpConfig(nullptr, 0, "/tmp");
    EXPECT_EQ(ret, ADUMP_FAILED);

    ret = DumpManager::Instance().SetDumpConfig("data", 0, nullptr);
    EXPECT_EQ(ret, ADUMP_FAILED);

    ret = DumpManager::Instance().SetDumpConfig(nullptr, 10, nullptr);
    EXPECT_EQ(ret, ADUMP_FAILED);
}

TEST_F(TinyDumpManagerUtest, Test_UnSetDumpConfig)
{
    int32_t ret = DumpManager::Instance().UnSetDumpConfig();
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_KFCResourceInit) { DumpManager::Instance().KFCResourceInit(); }

TEST_F(TinyDumpManagerUtest, Test_IsEnableDump)
{
    EXPECT_EQ(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR), false);
    EXPECT_EQ(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW), false);
}

TEST_F(TinyDumpManagerUtest, Test_DumpOperator)
{
    std::vector<TensorInfo> tensors;
    rtStream_t stream = nullptr;
    int32_t ret = DumpManager::Instance().DumpOperator("", "", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_DumpOperatorV2)
{
    std::vector<TensorInfoV2> tensors;
    rtStream_t stream = nullptr;
    int32_t ret = DumpManager::Instance().DumpOperatorV2("", "", tensors, stream);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_RegisterExceptionDumpCallback)
{
    auto callback = [](void*, ExceptionDumpInfo*, uint32_t, uint32_t*, ExceptionDumpMode*) -> uint32_t { return 0; };
    int32_t ret = DumpManager::Instance().RegisterExceptionDumpCallback(callback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_UnregisterExceptionDumpCallback_Null)
{
    int32_t ret = DumpManager::Instance().UnregisterExceptionDumpCallback(nullptr);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_UnregisterExceptionDumpCallback_NotRegistered)
{
    auto callback = [](void*, ExceptionDumpInfo*, uint32_t, uint32_t*, ExceptionDumpMode*) -> uint32_t { return 0; };
    int32_t ret = DumpManager::Instance().UnregisterExceptionDumpCallback(callback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_UnregisterExceptionDumpCallback_Success)
{
    auto callback = [](void*, ExceptionDumpInfo*, uint32_t, uint32_t*, ExceptionDumpMode*) -> uint32_t { return 0; };
    int32_t ret = DumpManager::Instance().RegisterExceptionDumpCallback(callback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);

    ret = DumpManager::Instance().UnregisterExceptionDumpCallback(callback);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

TEST_F(TinyDumpManagerUtest, Test_GetDumpSetting) { DumpManager::Instance().GetDumpSetting(); }

TEST_F(TinyDumpManagerUtest, Test_AdumpGetDumpSwitch)
{
    uint64_t switchVal = DumpManager::Instance().AdumpGetDumpSwitch();
    EXPECT_EQ(switchVal, 0);
}

TEST_F(TinyDumpManagerUtest, Test_RegisterCallback_NullFunc)
{
    int32_t ret = DumpManager::Instance().RegisterCallback(1, nullptr, nullptr);
    EXPECT_EQ(ret, ADUMP_FAILED);
}

TEST_F(TinyDumpManagerUtest, Test_RegisterCallback_Success)
{
    auto func = [](uint64_t, const char*, int32_t) -> int32_t { return 0; };
    int32_t ret = DumpManager::Instance().RegisterCallback(1, func, func);
    EXPECT_EQ(ret, ADUMP_SUCCESS);
}

// 观测回调桩：记录最近一次回调收到的 dumpSwitch 与配置内容（专用 module id，避免与存量用例冲突）
namespace {
constexpr uint32_t TINY_SWITCH_CB_MODULE = 9301;
constexpr uint32_t TINY_SWITCH_FAIL_CB_MODULE = 9302;
constexpr int32_t TINY_SWITCH_CB_FAIL_RET = -100;
uint64_t g_tinySwitchCbSwitch = 0;
std::string g_tinySwitchCbConfig;
bool g_tinySwitchEnableCbCalled = false;
bool g_tinySwitchDisableCbCalled = false;

void TinySwitchResetCbState()
{
    g_tinySwitchCbSwitch = 0;
    g_tinySwitchCbConfig.clear();
    g_tinySwitchEnableCbCalled = false;
    g_tinySwitchDisableCbCalled = false;
}

int32_t TinySwitchRecordEnableCb(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    g_tinySwitchEnableCbCalled = true;
    g_tinySwitchCbSwitch = dumpSwitch;
    g_tinySwitchCbConfig.assign((dumpConfig == nullptr) ? "" : dumpConfig, (size < 0) ? 0U : static_cast<size_t>(size));
    return ADUMP_SUCCESS;
}

int32_t TinySwitchRecordDisableCb(uint64_t dumpSwitch, const char* dumpConfig, int32_t size)
{
    g_tinySwitchDisableCbCalled = true;
    g_tinySwitchCbSwitch = dumpSwitch;
    g_tinySwitchCbConfig.assign((dumpConfig == nullptr) ? "" : dumpConfig, (size < 0) ? 0U : static_cast<size_t>(size));
    return ADUMP_SUCCESS;
}

int32_t TinySwitchAlwaysFailCb(uint64_t, const char*, int32_t) { return TINY_SWITCH_CB_FAIL_RET; }
} // namespace

// dumpSwitch 修复行为验证：状态在用例间共享（DumpManager 单例），TearDown 统一恢复
class TinyDumpManagerSwitchUtest : public testing::Test {
protected:
    virtual void SetUp() { TinySwitchResetCbState(); }

    virtual void TearDown()
    {
        TinySwitchResetCbState();
        // 关闭 dump 开关并清理配置缓存（UnSet 按支持类型判定，typed/JSON 开启均可关闭）
        (void)DumpManager::Instance().UnSetDumpConfig();
        // 兜底关闭：UnSet 首循环依赖 IsEnableDump 门控，防御其回归时状态泄漏到后续用例
        DumpConfig offCfg;
        offCfg.dumpStatus = ADUMP_DUMP_STATUS_SWITCH_OFF;
        (void)DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, offCfg);
        (void)DumpManager::Instance().SetDumpConfig(DumpType::OP_OVERFLOW, offCfg);
        GlobalMockObject::verify();
    }

    DumpConfig MakeOnConfig() const
    {
        DumpConfig cfg;
        cfg.dumpPath = "/tmp";
        cfg.dumpStatus = "on";
        cfg.dumpMode = "all";
        cfg.dumpSwitch = OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP;
        return cfg;
    }
};

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_OperatorEnableAndQuery)
{
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, MakeOnConfig()), ADUMP_SUCCESS);
    // 修复核心断言：开启后开关真实生效
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP));
    const DumpSetting setting = DumpManager::Instance().GetDumpSetting();
    EXPECT_TRUE(setting.GetDumpStatusEx());
    EXPECT_EQ(setting.GetDumpMode(), (DUMP_MODE_INPUT | DUMP_MODE_OUTPUT | DUMP_MODE_WORKSPACE));
    EXPECT_EQ(setting.GetDumpData(), "tensor");
    // 开启后可查询落盘路径（InitDumpPath 已追加时间戳子目录）
    const char* dumpPath = DumpManager::Instance().GetDataDumpPath();
    ASSERT_NE(dumpPath, nullptr);
    EXPECT_EQ(std::string(dumpPath).rfind("/tmp/", 0), 0U) << "dumpPath=" << dumpPath;
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_OperatorDisable)
{
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, MakeOnConfig()), ADUMP_SUCCESS);
    DumpConfig cfg = MakeOnConfig();
    cfg.dumpStatus = ADUMP_DUMP_STATUS_SWITCH_OFF;
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_OverflowEnableAndDisable)
{
    DumpConfig cfg = MakeOnConfig();
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OP_OVERFLOW, cfg), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
    cfg.dumpStatus = ADUMP_DUMP_STATUS_SWITCH_OFF;
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OP_OVERFLOW, cfg), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_InvalidStatus)
{
    DumpConfig cfg = MakeOnConfig();
    cfg.dumpStatus = "unknown";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_FAILED);
    cfg.dumpStatus = "";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_InvalidMode)
{
    DumpConfig cfg = MakeOnConfig();
    cfg.dumpMode = "bad_mode";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_EmptyPath)
{
    DumpConfig cfg = MakeOnConfig();
    cfg.dumpPath = "";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_InvalidStatsItem)
{
    DumpConfig cfg = MakeOnConfig();
    cfg.dumpStatsItem.emplace_back("BadItem");
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, cfg), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ExceptionTypeNoop)
{
    // 031 不支持 exception dump：保持"静默成功"的既有行为，且不改变开关状态
    const auto types = {DumpType::EXCEPTION, DumpType::ARGS_EXCEPTION, DumpType::AIC_ERR_DETAIL_DUMP};
    for (const auto dumpType : types) {
        EXPECT_EQ(DumpManager::Instance().SetDumpConfig(dumpType, MakeOnConfig()), ADUMP_SUCCESS);
        EXPECT_FALSE(DumpManager::Instance().IsEnableDump(dumpType));
    }
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ByJsonOperatorFlow)
{
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP));
    // 产品闭环：UnSet 后开关关闭且开关值清零，不残留旧值
    ASSERT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), 0U);
}

TEST_F(TinyDumpManagerSwitchUtest, Test_UnSetDumpConfig_TypedEnableThenUnset)
{
    // typed 直开不登记类型集合：UnSet 仍须能关闭（按支持类型判定，不依赖登记）
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, MakeOnConfig()), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    ASSERT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), 0U);
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_LateInitFailureResetsState)
{
    // Init 晚期失败（InitDumpSwitch 之后）：mock 平台查询失败，走 char* 链路
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().will(returnValue(false));
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_FAILED);
    // 失败后开关清零、未使能（残留 dumpPath_ 由 acldumpGetPath 的 IsEnableDump 门控对外遮蔽）
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), 0U);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    // 后注册模块：AUTO 不得把被拒绝的配置当生效配置下发（不触发 enable 回调）
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(
            TINY_SWITCH_CB_MODULE, TinySwitchRecordEnableCb, TinySwitchRecordDisableCb),
        ADUMP_SUCCESS);
    EXPECT_FALSE(g_tinySwitchEnableCbCalled);
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ReenableLateFailureRollsBackStatus)
{
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, MakeOnConfig()), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    MOCKER_CPP(&Adx::AdumpDsmi::DrvGetPlatformType).stubs().will(returnValue(false));
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OPERATOR, MakeOnConfig()), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().GetDumpSetting().GetDumpStatusEx());
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), 0U);
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_OverflowReenablePathFailureRollsBack)
{
    // 溢出 dump 已开启后重配（路径非法失败）：状态一并复位，不残留"已开启"状态
    DumpConfig cfg = MakeOnConfig();
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OP_OVERFLOW, cfg), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
    cfg.dumpPath = "";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(DumpType::OP_OVERFLOW, cfg), ADUMP_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), 0U);
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ByJsonOverflowFlow)
{
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_debug": "on"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
    ASSERT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OP_OVERFLOW));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ByJsonNeedDumpFalse)
{
    // 无开关字段的配置：converter 判定 needDump=false 提前返回，不应改变开关状态
    const std::string json = R"({"dump": {"dump_path": "/tmp"}})";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ByJsonInvalidMode)
{
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_op_switch": "on", "dump_mode": "bad"}})";
    EXPECT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_INPUT_FAILED);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_ByJsonDumpLevelOp)
{
    // dump_level=op 时 switch 仅含 OP 位；IsEnableDump 语义要求 KERNEL 位，保持 false
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_op_switch": "on", "dump_level": "op"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    EXPECT_EQ(DumpManager::Instance().AdumpGetDumpSwitch(), OPERATOR_OP_DUMP);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_CallbackReceivesSwitchAndConfig)
{
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(
            TINY_SWITCH_CB_MODULE, TinySwitchRecordEnableCb, TinySwitchRecordDisableCb),
        ADUMP_SUCCESS);
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    // enable 回调收到真实开关值与原始配置内容
    EXPECT_TRUE(g_tinySwitchEnableCbCalled);
    EXPECT_EQ(g_tinySwitchCbSwitch, (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP));
    EXPECT_EQ(g_tinySwitchCbConfig, json);
    ASSERT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_TRUE(g_tinySwitchDisableCbCalled);
    // disable 回调收到的开关值与关闭状态一致（清零，不残留旧值）
    EXPECT_EQ(g_tinySwitchCbSwitch, 0U);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_SetDumpConfig_EnableCallbackFailedNotBlock)
{
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(
            TINY_SWITCH_FAIL_CB_MODULE, TinySwitchAlwaysFailCb, TinySwitchRecordDisableCb),
        ADUMP_SUCCESS);
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    // fire-and-forget 语义（对齐主版本）：enable 回调失败不阻断开关流程
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    EXPECT_TRUE(g_tinySwitchEnableCbCalled);
    EXPECT_TRUE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
    // 开关已登记，UnSet 仍可正常关闭
    ASSERT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_UnSetDumpConfig_DisableCallbackFailedStillSuccess)
{
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(
            TINY_SWITCH_FAIL_CB_MODULE, TinySwitchRecordEnableCb, TinySwitchAlwaysFailCb),
        ADUMP_SUCCESS);
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    // disable 回调失败不阻断关闭流程（fire-and-forget，与主版本语义一致）
    EXPECT_EQ(DumpManager::Instance().UnSetDumpConfig(), ADUMP_SUCCESS);
    EXPECT_FALSE(DumpManager::Instance().IsEnableDump(DumpType::OPERATOR));
}

TEST_F(TinyDumpManagerSwitchUtest, Test_RegisterCallback_AutoAfterJsonConfig)
{
    const std::string json = R"({"dump": {"dump_path": "/tmp", "dump_mode": "all", "dump_op_switch": "on"}})";
    ASSERT_EQ(DumpManager::Instance().SetDumpConfig(json.c_str(), json.size(), "/tmp"), ADUMP_SUCCESS);
    // 配置已生效后注册模块：AUTO 动作应触发 enable 回调并携带真实开关
    ASSERT_EQ(
        DumpManager::Instance().RegisterCallback(
            TINY_SWITCH_CB_MODULE, TinySwitchRecordEnableCb, TinySwitchRecordDisableCb),
        ADUMP_SUCCESS);
    EXPECT_TRUE(g_tinySwitchEnableCbCalled);
    EXPECT_EQ(g_tinySwitchCbSwitch, (OPERATOR_OP_DUMP | OPERATOR_KERNEL_DUMP));
    EXPECT_EQ(g_tinySwitchCbConfig, json);
}
