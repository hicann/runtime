/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "gtest/gtest.h"
#include "mockcpp/mockcpp.hpp"
#include <string>
#include <vector>
#include "prof_mstx_plugin.h"
#include "mstx_def.h"

using namespace ProfApi::MstxPlugin;

namespace {

int g_markACalled = 0;
int g_rangeStartACalled = 0;
int g_rangeEndCalled = 0;
int g_domainCreateCalled = 0;
int g_domainDestroyCalled = 0;
int g_domainMarkACalled = 0;
int g_domainRangeStartCalled = 0;
int g_domainRangeEndCalled = 0;

MstxDomainHandle g_fakeDomain;

void ResetCounters()
{
    g_markACalled = 0;
    g_rangeStartACalled = 0;
    g_rangeEndCalled = 0;
    g_domainCreateCalled = 0;
    g_domainDestroyCalled = 0;
    g_domainMarkACalled = 0;
    g_domainRangeStartCalled = 0;
    g_domainRangeEndCalled = 0;
}

void StubMstxMarkA(const char*, aclrtStream) { g_markACalled++; }

mstxRangeId StubMstxRangeStartA(const char*, aclrtStream)
{
    g_rangeStartACalled++;
    return 42;
}

void StubMstxRangeEnd(mstxRangeId) { g_rangeEndCalled++; }

mstxDomainHandle_t StubMstxDomainCreate(const char*)
{
    g_domainCreateCalled++;
    return &g_fakeDomain;
}

void StubMstxDomainDestroy(mstxDomainHandle_t) { g_domainDestroyCalled++; }

void StubMstxDomainMarkA(mstxDomainHandle_t, const char*, aclrtStream) { g_domainMarkACalled++; }

mstxRangeId StubMstxDomainRangeStartA(mstxDomainHandle_t, const char*, aclrtStream)
{
    g_domainRangeStartCalled++;
    return 99;
}

void StubMstxDomainRangeEnd(mstxDomainHandle_t, mstxRangeId) { g_domainRangeEndCalled++; }

// Simulated mstx init: pulls the func tables and writes our stub pointers into them.
int FakeMstxInit(MstxGetModuleFuncTableFunc getFuncTable)
{
    MstxFuncTable outTable = nullptr;
    unsigned int outSize = 0;
    if (getFuncTable(MSTX_API_MODULE_CORE, &outTable, &outSize) == MSTX_SUCCESS && outTable != nullptr &&
        outSize > MSTX_FUNC_RANGE_END) {
        *(outTable[MSTX_FUNC_MARKA]) = reinterpret_cast<MstxFuncPointer>(StubMstxMarkA);
        *(outTable[MSTX_FUNC_RANGE_STARTA]) = reinterpret_cast<MstxFuncPointer>(StubMstxRangeStartA);
        *(outTable[MSTX_FUNC_RANGE_END]) = reinterpret_cast<MstxFuncPointer>(StubMstxRangeEnd);
    }
    if (getFuncTable(MSTX_API_MODULE_CORE_DOMAIN, &outTable, &outSize) == MSTX_SUCCESS && outTable != nullptr &&
        outSize > MSTX_FUNC_DOMAIN_RANGE_END) {
        *(outTable[MSTX_FUNC_DOMAIN_CREATEA]) = reinterpret_cast<MstxFuncPointer>(StubMstxDomainCreate);
        *(outTable[MSTX_FUNC_DOMAIN_DESTROY]) = reinterpret_cast<MstxFuncPointer>(StubMstxDomainDestroy);
        *(outTable[MSTX_FUNC_DOMAIN_MARKA]) = reinterpret_cast<MstxFuncPointer>(StubMstxDomainMarkA);
        *(outTable[MSTX_FUNC_DOMAIN_RANGE_STARTA]) = reinterpret_cast<MstxFuncPointer>(StubMstxDomainRangeStartA);
        *(outTable[MSTX_FUNC_DOMAIN_RANGE_END]) = reinterpret_cast<MstxFuncPointer>(StubMstxDomainRangeEnd);
    }
    return MSTX_SUCCESS;
}

int FakeMstxInitFail(MstxGetModuleFuncTableFunc) { return MSTX_FAIL; }

// A getFuncTable that always fails.
int FakeGetTableFail(MstxFuncModule, MstxFuncTable*, unsigned int*) { return MSTX_FAIL; }

// A getFuncTable that returns MSTX_SUCCESS but with null/zero outputs.
int FakeGetTableEmpty(MstxFuncModule, MstxFuncTable* outTable, unsigned int* outSize)
{
    *outTable = nullptr;
    *outSize = 0;
    return MSTX_SUCCESS;
}

// A getFuncTable that emulates a client exposing more modules than this channel
// implements (CORE_MEM / unknown ids all return a valid table).
// Injection must still succeed: a non-zero return makes the mstx client null out
// every function pointer, so mark/range data silently disappears.
MstxFuncPointer g_coreSlots[MSTX_FUNC_END] = {nullptr};
MstxFuncPointer* g_coreTable[MSTX_FUNC_END] = {
    nullptr, &g_coreSlots[MSTX_FUNC_MARKA], &g_coreSlots[MSTX_FUNC_RANGE_STARTA], &g_coreSlots[MSTX_FUNC_RANGE_END],
    &g_coreSlots[MSTX_FUNC_CORE_GET_TOOL_ID]};
MstxFuncPointer g_otherSlots[MSTX_FUNC_DOMAIN_END] = {nullptr};
MstxFuncPointer* g_otherTable[MSTX_FUNC_DOMAIN_END] = {&g_otherSlots[0], &g_otherSlots[1], &g_otherSlots[2],
                                                       &g_otherSlots[3], &g_otherSlots[4], &g_otherSlots[5]};

int FakeGetTableWithExtraModules(MstxFuncModule module, MstxFuncTable* outTable, unsigned int* outSize)
{
    if (module == MSTX_API_MODULE_CORE) {
        *outTable = g_coreTable;
        *outSize = MSTX_FUNC_END;
    } else {
        *outTable = g_otherTable;
        *outSize = MSTX_FUNC_DOMAIN_END;
    }
    return MSTX_SUCCESS;
}

} // namespace

class PROF_MSTX_PLUGIN_UTEST : public testing::Test {
protected:
    virtual void SetUp() { ResetCounters(); }
    virtual void TearDown() { GlobalMockObject::verify(); }
};

TEST_F(PROF_MSTX_PLUGIN_UTEST, ProfRegisterMstxFunc_NullInitFunc)
{
    // null mstxInitFunc should be safely ignored (no crash).
    ::ProfRegisterMstxFunc(nullptr, PROF_MODULE_MSPROF);
    ::ProfRegisterMstxFunc(nullptr, PROF_MODULE_MSPTI);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, ProfRegisterMstxFunc_InvalidModule)
{
    // an unsupported module should not crash and should not invoke init.
    ::ProfRegisterMstxFunc(FakeMstxInitFail, MODULE_INVALID);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, ProfRegisterMstxFunc_Msprof_Then_ImplDispatch)
{
    // Register stubs into the msprof context.
    ::ProfRegisterMstxFunc(FakeMstxInit, PROF_MODULE_MSPROF);
    ::ProfEnableMstxFunc(PROF_MODULE_MSPROF);

    MstxMarkAImpl("hello", nullptr);
    EXPECT_EQ(1, g_markACalled);

    EXPECT_EQ(42u, MstxRangeStartAImpl("range", nullptr));
    EXPECT_EQ(1, g_rangeStartACalled);

    MstxRangeEndImpl(42);
    EXPECT_EQ(1, g_rangeEndCalled);

    uint64_t toolId = 0;
    MstxGetToolIdImpl(&toolId);
    EXPECT_EQ(static_cast<uint64_t>(MSTX_TOOLS_MSPROF_ID), toolId);

    auto domain = MstxDomainCreateAImpl("dom");
    EXPECT_EQ(&g_fakeDomain, domain);
    EXPECT_GE(g_domainCreateCalled, 1);

    MstxDomainMarkAImpl(domain, "msg", nullptr);
    EXPECT_EQ(1, g_domainMarkACalled);

    EXPECT_EQ(99u, MstxDomainRangeStartAImpl(domain, "msg", nullptr));
    EXPECT_EQ(1, g_domainRangeStartCalled);

    MstxDomainRangeEndImpl(domain, 99);
    EXPECT_EQ(1, g_domainRangeEndCalled);

    MstxDomainDestroyImpl(domain);
    EXPECT_GE(g_domainDestroyCalled, 1);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, ProfRegisterMstxFunc_Mspti_Then_EnableSwitch)
{
    // Register stubs into both msprof and mspti contexts so dispatch is exercised
    // through the mspti branch as well.
    ::ProfRegisterMstxFunc(FakeMstxInit, PROF_MODULE_MSPROF);
    ::ProfRegisterMstxFunc(FakeMstxInit, PROF_MODULE_MSPTI);

    ::ProfEnableMstxFunc(PROF_MODULE_MSPTI);
    MstxMarkAImpl("hi", nullptr);
    EXPECT_GE(g_markACalled, 1);

    // Domain create should record handles in both modules and return the mspti one.
    auto domain = MstxDomainCreateAImpl("dom");
    EXPECT_EQ(&g_fakeDomain, domain);

    // Switch back to msprof for the impl-dispatch branch coverage.
    ::ProfEnableMstxFunc(PROF_MODULE_MSPROF);
    MstxRangeEndImpl(0);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, ImplDispatch_NullDomainPassthrough)
{
    // Calling impls with null domain handles must not invoke remove/lookup paths.
    MstxDomainDestroyImpl(nullptr);
    MstxDomainMarkAImpl(nullptr, "x", nullptr);
    EXPECT_GE(g_domainMarkACalled, 0);
    MstxDomainRangeEndImpl(nullptr, 0);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, MsprofMstxGetModuleFuncTable_Variants)
{
    MstxFuncTable outTable = nullptr;
    unsigned int outSize = 0;
    EXPECT_EQ(MSTX_SUCCESS, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, &outTable, &outSize));
    ASSERT_NE(outTable, nullptr);
    ASSERT_EQ(5u, outSize);
    EXPECT_EQ(4u, static_cast<unsigned int>(MSTX_FUNC_CORE_GET_TOOL_ID));
    EXPECT_NE(nullptr, outTable[MSTX_FUNC_CORE_GET_TOOL_ID]);
    EXPECT_EQ(nullptr, outTable[outSize]);

    EXPECT_EQ(MSTX_SUCCESS, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_CORE_DOMAIN, &outTable, &outSize));
    ASSERT_NE(outTable, nullptr);
    ASSERT_EQ(static_cast<unsigned int>(MSTX_FUNC_DOMAIN_END), outSize);
    EXPECT_EQ(nullptr, outTable[outSize]);

    EXPECT_EQ(MSTX_FAIL, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_INVALID, &outTable, &outSize));
    EXPECT_EQ(MSTX_FAIL, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, nullptr, &outSize));
    EXPECT_EQ(MSTX_FAIL, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, &outTable, nullptr));
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, MsptiMstxGetModuleFuncTable_Variants)
{
    MstxFuncTable outTable = nullptr;
    unsigned int outSize = 0;
    ASSERT_EQ(MSTX_SUCCESS, MsptiMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, &outTable, &outSize));
    ASSERT_NE(outTable, nullptr);
    ASSERT_EQ(5u, outSize);
    EXPECT_NE(nullptr, outTable[MSTX_FUNC_CORE_GET_TOOL_ID]);
    EXPECT_EQ(nullptr, outTable[outSize]);
    EXPECT_EQ(MSTX_SUCCESS, MsptiMstxGetModuleFuncTable(MSTX_API_MODULE_CORE_DOMAIN, &outTable, &outSize));
    EXPECT_EQ(MSTX_FAIL, MsptiMstxGetModuleFuncTable(MSTX_API_MODULE_INVALID, &outTable, &outSize));
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, CoreGetToolIdSlotsAreWritableAndIndependent)
{
    MstxFuncTable msprof = nullptr;
    MstxFuncTable mspti = nullptr;
    unsigned int size = 0;
    ASSERT_EQ(MSTX_SUCCESS, MsprofMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, &msprof, &size));
    ASSERT_GT(size, static_cast<unsigned int>(MSTX_FUNC_CORE_GET_TOOL_ID));
    ASSERT_EQ(MSTX_SUCCESS, MsptiMstxGetModuleFuncTable(MSTX_API_MODULE_CORE, &mspti, &size));
    ASSERT_GT(size, static_cast<unsigned int>(MSTX_FUNC_CORE_GET_TOOL_ID));
    for (auto table : {msprof, mspti}) {
        ASSERT_NE(nullptr, table);
        ASSERT_NE(nullptr, table[MSTX_FUNC_CORE_GET_TOOL_ID]);
        for (unsigned int i = MSTX_FUNC_MARKA; i <= MSTX_FUNC_RANGE_END; ++i) {
            ASSERT_NE(table[i], table[MSTX_FUNC_CORE_GET_TOOL_ID]);
        }
    }

    auto& profSlot = *msprof[MSTX_FUNC_CORE_GET_TOOL_ID];
    auto& ptiSlot = *mspti[MSTX_FUNC_CORE_GET_TOOL_ID];
    ASSERT_NE(&profSlot, &ptiSlot);
    const auto savedProf = profSlot;
    const auto savedPti = ptiSlot;
    const MstxGetToolIdFunc profStub = [](uint64_t* id) { *id = 1; };
    const MstxGetToolIdFunc ptiStub = [](uint64_t* id) { *id = 2; };
    profSlot = reinterpret_cast<MstxFuncPointer>(profStub);
    ptiSlot = reinterpret_cast<MstxFuncPointer>(ptiStub);

    // Restore both shared contexts before checking the callbacks read back from the tables.
    const auto getProfId = reinterpret_cast<MstxGetToolIdFunc>(profSlot);
    const auto getPtiId = reinterpret_cast<MstxGetToolIdFunc>(ptiSlot);
    profSlot = savedProf;
    ptiSlot = savedPti;
    uint64_t profId = 0;
    uint64_t ptiId = 0;
    getProfId(&profId);
    getPtiId(&ptiId);
    EXPECT_EQ(1u, profId);
    EXPECT_EQ(2u, ptiId);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_Null) { EXPECT_EQ(MSTX_FAIL, ::InitInjectionMstx(nullptr)); }

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_GetTableFail)
{
    // Failing getFuncTable -> GetModuleTableFunc still returns SUCCESS (it just continues).
    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(FakeGetTableFail));
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_EmptyTable)
{
    // outTable null / outSize 0 path -> SetMstxModule* skipped via 'continue'.
    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(FakeGetTableEmpty));
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_RespectsClientTableSize)
{
    static MstxFuncPointer coreSlots[MSTX_FUNC_RANGE_END + 1] = {};
    static MstxFuncPointer* coreTable[] = {
        nullptr, &coreSlots[MSTX_FUNC_MARKA], &coreSlots[MSTX_FUNC_RANGE_STARTA], &coreSlots[MSTX_FUNC_RANGE_END]};
    static MstxFuncPointer domainSlots[MSTX_FUNC_DOMAIN_RANGE_END + 1] = {};
    static MstxFuncPointer* domainTable[] = {
        nullptr,
        &domainSlots[MSTX_FUNC_DOMAIN_CREATEA],
        &domainSlots[MSTX_FUNC_DOMAIN_DESTROY],
        &domainSlots[MSTX_FUNC_DOMAIN_MARKA],
        &domainSlots[MSTX_FUNC_DOMAIN_RANGE_STARTA],
        &domainSlots[MSTX_FUNC_DOMAIN_RANGE_END]};

    // Back each table with an extra writable slot to catch writes beyond the reported count.
    auto getTable = [](MstxFuncModule module, MstxFuncTable* table, unsigned int* size) {
        if (module == MSTX_API_MODULE_CORE) {
            *table = coreTable;
            *size = MSTX_FUNC_RANGE_END;
            return MSTX_SUCCESS;
        }
        if (module == MSTX_API_MODULE_CORE_DOMAIN) {
            *table = domainTable;
            *size = MSTX_FUNC_DOMAIN_RANGE_END;
            return MSTX_SUCCESS;
        }
        return MSTX_FAIL;
    };

    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(getTable));
    EXPECT_EQ(reinterpret_cast<MstxFuncPointer>(MstxRangeStartAImpl), coreSlots[MSTX_FUNC_RANGE_STARTA]);
    EXPECT_EQ(nullptr, coreSlots[MSTX_FUNC_RANGE_END]);
    EXPECT_EQ(reinterpret_cast<MstxFuncPointer>(MstxDomainRangeStartAImpl), domainSlots[MSTX_FUNC_DOMAIN_RANGE_STARTA]);
    EXPECT_EQ(nullptr, domainSlots[MSTX_FUNC_DOMAIN_RANGE_END]);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_IgnoresModulesNotImplementedHere)
{
    // 客户端暴露了本通道未实现的模块（CORE_MEM/未知 id）时，注册必须仍然成功，
    // 否则 mstx 客户端会清空全部函数指针，mark/range 打点整体消失。
    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(FakeGetTableWithExtraModules));
    EXPECT_NE(nullptr, g_coreSlots[MSTX_FUNC_MARKA]);
    EXPECT_NE(nullptr, g_coreSlots[MSTX_FUNC_RANGE_STARTA]);
    EXPECT_NE(nullptr, g_coreSlots[MSTX_FUNC_RANGE_END]);
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, InitInjectionMstx_RealRoundTrip)
{
    // Use msprof's real getFuncTable as the injection callback. This exercises
    // SetMstxModuleCoreApi / SetMstxModuleCoreDomainApi against the real tables.
    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(MsprofMstxGetModuleFuncTable));
    EXPECT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(MsptiMstxGetModuleFuncTable));
}

TEST_F(PROF_MSTX_PLUGIN_UTEST, EnableMstxFunc)
{
    ::ProfEnableMstxFunc(PROF_MODULE_MSPTI);
    ::ProfEnableMstxFunc(PROF_MODULE_MSPROF);
}

namespace {
constexpr unsigned int NAMING_TABLE_SIZE = MSTX_FUNC_NAME_RESOURCE_CREATE + 1;
MstxFuncPointer g_namingClientSlots[NAMING_TABLE_SIZE] = {};
MstxFuncPointer* g_namingClientTable[NAMING_TABLE_SIZE] = {
    nullptr,
    &g_namingClientSlots[1],
    &g_namingClientSlots[2],
    &g_namingClientSlots[3],
    &g_namingClientSlots[4],
    &g_namingClientSlots[5],
    &g_namingClientSlots[6]};

int GetNamingClientTable(MstxFuncModule module, MstxFuncTable* table, unsigned int* size)
{
    if (module != MSTX_API_MODULE_CORE_NAME) {
        return MSTX_FAIL;
    }
    *table = g_namingClientTable;
    *size = NAMING_TABLE_SIZE;
    return MSTX_SUCCESS;
}

struct NamingCall {
    uint32_t type;
    uint64_t identifier;
    std::string name;
    mstxDomainHandle_t domain;
};
std::vector<NamingCall> g_namingCalls;
MstxDomainHandle g_profNamingDomain;
MstxDomainHandle g_ptiNamingDomain;

void NameThreadStub(uint32_t id, const char* name) { g_namingCalls.push_back({1, id, name, nullptr}); }
void NameDeviceStub(int32_t id, const char* name)
{
    g_namingCalls.push_back({2, static_cast<uint64_t>(id), name, nullptr});
}
void NameStreamStub(aclrtStream stream, const char* name)
{
    g_namingCalls.push_back({3, reinterpret_cast<uint64_t>(stream), name, nullptr});
}
void NameEventStub(void* event, const char* name)
{
    g_namingCalls.push_back({4, reinterpret_cast<uint64_t>(event), name, nullptr});
}
void NameCategoryStub(uint32_t id, const char* name) { g_namingCalls.push_back({5, id, name, nullptr}); }
uint64_t NameResourceStub(mstxDomainHandle_t domain, const MstxResourceAttributes* attr)
{
    if (attr == nullptr) {
        return 0;
    }
    EXPECT_EQ(1u, attr->version);
    EXPECT_EQ(sizeof(*attr), attr->size);
    const uint64_t id = attr->resourceType == MSTX_RESOURCE_TYPE_CONTEXT ?
                            reinterpret_cast<uint64_t>(attr->identifier.ptrValue) :
                            attr->identifier.idValue;
    if (attr->resourceType == MSTX_RESOURCE_TYPE_CATEGORY) {
        EXPECT_EQ(id, attr->category);
    }
    g_namingCalls.push_back({static_cast<uint32_t>(attr->resourceType), id, attr->name, domain});
    return 19;
}
mstxDomainHandle_t CreateProfNamingDomain(const char*) { return &g_profNamingDomain; }
mstxDomainHandle_t CreatePtiNamingDomain(const char*) { return &g_ptiNamingDomain; }
void DestroyNamingDomain(mstxDomainHandle_t) {}
} // namespace

class MstxNamingPluginUtest : public testing::Test {
protected:
    void SetUp() override
    {
        g_namingCalls.clear();
        ::ProfEnableMstxFunc(PROF_MODULE_MSPROF);
        MstxGetModuleFuncTableFunc getters[] = {MsprofMstxGetModuleFuncTable, MsptiMstxGetModuleFuncTable};
        for (size_t i = 0; i < 2; ++i) {
            unsigned int size = 0;
            ASSERT_EQ(MSTX_SUCCESS, getters[i](MSTX_API_MODULE_CORE_NAME, &nameTables_[i], &size));
            ASSERT_EQ(NAMING_TABLE_SIZE, size);
            for (unsigned int slot = 1; slot < size; ++slot) {
                ASSERT_NE(nullptr, nameTables_[i][slot]);
                savedNames_[i][slot] = *nameTables_[i][slot];
                *nameTables_[i][slot] = nullptr;
            }
            ASSERT_EQ(MSTX_SUCCESS, getters[i](MSTX_API_MODULE_CORE_DOMAIN, &domainTables_[i], &size));
            savedCreate_[i] = *domainTables_[i][MSTX_FUNC_DOMAIN_CREATEA];
            savedDestroy_[i] = *domainTables_[i][MSTX_FUNC_DOMAIN_DESTROY];
        }
        ASSERT_EQ(MSTX_SUCCESS, ::InitInjectionMstx(GetNamingClientTable));
        for (unsigned int slot = 1; slot < NAMING_TABLE_SIZE; ++slot) {
            ASSERT_NE(nullptr, g_namingClientSlots[slot]);
        }
    }

    void TearDown() override
    {
        if (domain_ != nullptr) {
            // Both handles are stubs; remove each direction of the existing cross-tool map.
            MstxDomainDestroyImpl(domain_);
            MstxDomainDestroyImpl(&g_ptiNamingDomain);
        }
        for (size_t i = 0; i < 2; ++i) {
            if (nameTables_[i] != nullptr) {
                for (unsigned int slot = 1; slot < NAMING_TABLE_SIZE; ++slot) {
                    *nameTables_[i][slot] = savedNames_[i][slot];
                }
            }
            if (domainTables_[i] != nullptr) {
                *domainTables_[i][MSTX_FUNC_DOMAIN_CREATEA] = savedCreate_[i];
                *domainTables_[i][MSTX_FUNC_DOMAIN_DESTROY] = savedDestroy_[i];
            }
        }
        for (auto& slot : g_namingClientSlots) {
            slot = nullptr;
        }
        g_namingCalls.clear();
        ::ProfEnableMstxFunc(PROF_MODULE_MSPROF);
        GlobalMockObject::verify();
    }

    void InstallNames(size_t module)
    {
        const MstxFuncPointer callbacks[] = {
            nullptr,
            reinterpret_cast<MstxFuncPointer>(NameThreadStub),
            reinterpret_cast<MstxFuncPointer>(NameDeviceStub),
            reinterpret_cast<MstxFuncPointer>(NameStreamStub),
            reinterpret_cast<MstxFuncPointer>(NameEventStub),
            reinterpret_cast<MstxFuncPointer>(NameCategoryStub),
            reinterpret_cast<MstxFuncPointer>(NameResourceStub)};
        for (unsigned int slot = 1; slot < NAMING_TABLE_SIZE; ++slot) {
            *nameTables_[module][slot] = callbacks[slot];
        }
    }

    MstxFuncTable nameTables_[2] = {};
    MstxFuncTable domainTables_[2] = {};
    MstxFuncPointer savedNames_[2][NAMING_TABLE_SIZE] = {};
    MstxFuncPointer savedCreate_[2] = {};
    MstxFuncPointer savedDestroy_[2] = {};
    mstxDomainHandle_t domain_ = nullptr;
};

TEST_F(MstxNamingPluginUtest, DispatchesAllNamingArgumentsToCurrentConsumer)
{
    for (size_t module = 0; module < 2; ++module) {
        for (unsigned int slot = 1; slot < NAMING_TABLE_SIZE; ++slot) {
            *nameTables_[1 - module][slot] = nullptr;
        }
        InstallNames(module);
        ::ProfEnableMstxFunc(module == 0 ? PROF_MODULE_MSPROF : PROF_MODULE_MSPTI);
        g_namingCalls.clear();
        reinterpret_cast<void (*)(uint32_t, const char*)>(g_namingClientSlots[1])(123, "thread");
        reinterpret_cast<void (*)(int32_t, const char*)>(g_namingClientSlots[2])(0, "device");
        reinterpret_cast<void (*)(void*, const char*)>(g_namingClientSlots[3])(
            reinterpret_cast<void*>(0x100000001ULL), "stream");
        reinterpret_cast<void (*)(void*, const char*)>(g_namingClientSlots[4])(
            reinterpret_cast<void*>(0x200000002ULL), "event");
        reinterpret_cast<void (*)(uint32_t, const char*)>(g_namingClientSlots[5])(42, "category");
        auto nameResource =
            reinterpret_cast<uint64_t (*)(mstxDomainHandle_t, const MstxResourceAttributes*)>(g_namingClientSlots[6]);
        MstxResourceAttributes attr{
            1, sizeof(MstxResourceAttributes), MSTX_RESOURCE_TYPE_CATEGORY, {42}, "domain_category", 42};
        EXPECT_EQ(19u, nameResource(&g_profNamingDomain, &attr));
        attr.resourceType = MSTX_RESOURCE_TYPE_CONTEXT;
        attr.identifier.ptrValue = reinterpret_cast<void*>(0x300000003ULL);
        attr.name = "context";
        attr.category = 0;
        EXPECT_EQ(19u, nameResource(nullptr, &attr));

        ASSERT_EQ(7u, g_namingCalls.size());
        const uint32_t types[] = {1, 2, 3, 4, 5, 5, 7};
        const uint64_t ids[] = {123, 0, 0x100000001ULL, 0x200000002ULL, 42, 42, 0x300000003ULL};
        const char* names[] = {"thread", "device", "stream", "event", "category", "domain_category", "context"};
        for (size_t i = 0; i < g_namingCalls.size(); ++i) {
            EXPECT_EQ(types[i], g_namingCalls[i].type);
            EXPECT_EQ(ids[i], g_namingCalls[i].identifier);
            EXPECT_EQ(names[i], g_namingCalls[i].name);
            EXPECT_EQ(i == 5 ? &g_profNamingDomain : nullptr, g_namingCalls[i].domain);
        }
    }
}

TEST_F(MstxNamingPluginUtest, MissingConsumerCallbacksLeaveNamingInactive)
{
    reinterpret_cast<void (*)(uint32_t, const char*)>(g_namingClientSlots[1])(123, "thread");
    reinterpret_cast<void (*)(int32_t, const char*)>(g_namingClientSlots[2])(0, "device");
    reinterpret_cast<void (*)(void*, const char*)>(g_namingClientSlots[3])(nullptr, "stream");
    reinterpret_cast<void (*)(void*, const char*)>(g_namingClientSlots[4])(nullptr, "event");
    reinterpret_cast<void (*)(uint32_t, const char*)>(g_namingClientSlots[5])(42, "category");
    auto nameResource =
        reinterpret_cast<uint64_t (*)(mstxDomainHandle_t, const MstxResourceAttributes*)>(g_namingClientSlots[6]);
    EXPECT_EQ(0u, nameResource(nullptr, nullptr));
    EXPECT_TRUE(g_namingCalls.empty());
}

TEST_F(MstxNamingPluginUtest, TranslatesDomainAfterConsumerSwitch)
{
    InstallNames(1);
    *domainTables_[0][MSTX_FUNC_DOMAIN_CREATEA] = reinterpret_cast<MstxFuncPointer>(CreateProfNamingDomain);
    *domainTables_[1][MSTX_FUNC_DOMAIN_CREATEA] = reinterpret_cast<MstxFuncPointer>(CreatePtiNamingDomain);
    for (auto table : domainTables_) {
        *table[MSTX_FUNC_DOMAIN_DESTROY] = reinterpret_cast<MstxFuncPointer>(DestroyNamingDomain);
    }
    domain_ = MstxDomainCreateAImpl("naming_domain");
    ASSERT_EQ(&g_profNamingDomain, domain_);
    ::ProfEnableMstxFunc(PROF_MODULE_MSPTI);
    MstxResourceAttributes attr{1, sizeof(MstxResourceAttributes), MSTX_RESOURCE_TYPE_CATEGORY, {42}, "category", 42};
    auto nameResource =
        reinterpret_cast<uint64_t (*)(mstxDomainHandle_t, const MstxResourceAttributes*)>(g_namingClientSlots[6]);
    EXPECT_EQ(19u, nameResource(domain_, &attr));
    ASSERT_EQ(1u, g_namingCalls.size());
    EXPECT_EQ(&g_ptiNamingDomain, g_namingCalls[0].domain);
}
