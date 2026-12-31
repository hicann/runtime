#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

import csv
import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


def find_generator_path():
    for parent in Path(__file__).resolve().parents:
        generator_path = parent / "src/runtime/cmake/generate_runtime_api_stubs.py"
        if generator_path.is_file():
            return generator_path
    raise RuntimeError("cannot locate src/runtime/cmake/generate_runtime_api_stubs.py")


GENERATOR_PATH = find_generator_path()
REPO_ROOT = GENERATOR_PATH.parents[3]
SPEC = importlib.util.spec_from_file_location("generate_runtime_api_stubs", GENERATOR_PATH)
GENERATOR = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(GENERATOR)


CATALOG = """\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API(module_a, rtError_t, rtUnsupported, (int32_t value), (value), FEATURE_NOT_SUPPORT, EXPORT)
RUNTIME_API(module_a, rtError_t, rtNoop, (void), (), SUCCESS_NOOP, EXPORT)
RUNTIME_API(module_b, void, rtVoidNoop, (void* value), (value), VOID_NOOP, HIDDEN)
RUNTIME_API(module_b, uint32_t, rtMemoryReserved, (void), (), MEMORY_RESERVED, EXPORT)
"""


class GenerateRuntimeApiStubsTest(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.root = Path(self.temp_dir.name)
        self.catalog_path = self.root / "catalog.def"
        self.catalog_path.write_text(CATALOG, encoding="utf-8")

    def tearDown(self):
        self.temp_dir.cleanup()

    def write_product(self, content):
        path = self.root / "product.def"
        path.write_text(content, encoding="utf-8")
        return path

    def run_generator(self, product_path):
        return subprocess.run(
            [
                sys.executable,
                str(GENERATOR_PATH),
                "--catalog",
                str(self.catalog_path),
                "--product-def",
                str(product_path),
                "--product",
                "test",
                "--output",
                str(self.root / "generated.cc"),
                "--report",
                str(self.root / "provider.csv"),
            ],
            check=False,
            capture_output=True,
            text=True,
        )

    def test_distinct_stub_output_paths(self):
        product = self.write_product("RUNTIME_API_CATALOG_VERSION(1)\nRUNTIME_API_STUB(rtNoop)\n")
        for output, report, tests in (("a", "a", "b"), ("a", "b", "a"), ("a", "b", "b")):
            with self.subTest(report=report, tests=tests):
                result = subprocess.run(
                    [sys.executable, str(GENERATOR_PATH), "--catalog", str(self.catalog_path),
                     "--product-def", str(product), "--product", "test", "--output", output,
                     "--report", report, "--test-output", tests],
                    cwd=self.root, capture_output=True, text=True, check=False,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("distinct paths", result.stderr)
                self.assertFalse((self.root / output).exists())

    def test_block_comment_between_type_and_parameter_name(self):
        self.catalog_path.write_text(
            CATALOG.replace("int32_t value", "int32_t/* parameter */value", 1),
            encoding="utf-8",
        )
        product = self.write_product("RUNTIME_API_CATALOG_VERSION(1)\nRUNTIME_API_STUB(rtUnsupported)\n")
        result = self.run_generator(product)
        self.assertEqual(result.returncode, 0, result.stderr)
        source = (self.root / "generated.cc").read_text(encoding="utf-8")
        self.assertIn("rtUnsupported(int32_t value)", source)

    def test_generates_selected_strong_stubs_and_report(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB(rtUnsupported)
RUNTIME_API_STUB(rtNoop)
""")
        version, catalog = GENERATOR.parse_catalog(self.catalog_path)
        product_version, names, stub_visibility, visibility_overrides = GENERATOR.parse_product_def(product_path)

        self.assertEqual(version, product_version)
        self.assertEqual(stub_visibility, "CATALOG")
        self.assertFalse(visibility_overrides)
        source = GENERATOR.render_source("test", [catalog[name] for name in names])
        self.assertIn("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;", source)
        self.assertNotIn("RT_LOG_OUTER_MSG", source)
        self.assertNotIn("ErrorCode::", source)
        self.assertNotIn('#include "error_message_manage.hpp"', source)
        self.assertIn("return ACL_RT_SUCCESS;", source)
        hidden_stub = GENERATOR.render_stub(catalog["rtVoidNoop"])
        self.assertIn("void rtVoidNoop(void* value)", hidden_stub)
        self.assertNotIn("VISIBILITY_DEFAULT", hidden_stub)
        reserved_stub = GENERATOR.render_stub(catalog["rtMemoryReserved"])
        self.assertIn("return RT_MEMORY_RESERVED;", reserved_stub)
        self.assertNotIn("RUNTIME_API_WEAK", source)

        test_source = GENERATOR.render_test_source(
            "test", [catalog["rtUnsupported"], catalog["rtNoop"]]
        )
        self.assertIn(
            "EXPECT_EQ(InvokeWithDefaultArguments(&rtUnsupported), "
            "ACL_ERROR_RT_FEATURE_NOT_SUPPORT);",
            test_source,
        )
        self.assertIn(
            "EXPECT_EQ(InvokeWithDefaultArguments(&rtNoop), ACL_RT_SUCCESS);",
            test_source,
        )
        self.assertEqual(test_source.count("TEST(Arch5162RuntimeApiStubTest,"), 2)

        report_path = self.root / "provider.csv"
        GENERATOR.write_report(report_path, "test", catalog, names)
        with report_path.open(encoding="utf-8", newline="") as report:
            rows = list(csv.DictReader(report))
        self.assertEqual(
            rows[0].keys(), {"product", "api", "module", "stub_visibility", "provider"}
        )
        self.assertEqual(
            {row["api"]: row["provider"] for row in rows},
            {
                "rtMemoryReserved": "weak_real",
                "rtNoop": "strong_stub",
                "rtUnsupported": "strong_stub",
                "rtVoidNoop": "weak_real",
            },
        )

    def test_kernel_args_copy_has_exported_unsupported_stubs(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        name = "rtModelTaskCopyArgsDeviceBuffer"
        self.assertTrue(name in catalog, "missing kernel args Copy API")
        for product in ("tiny", "arch5162"):
            _, names, _, _ = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            self.assertIn(name, names)
            source = GENERATOR.render_source(product, [catalog[name]])
            self.assertIn("void** devBufferAddr", source)
            self.assertIn("size_t* size", source)
            self.assertIn("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;", source)

    def test_device_flags_stub_registration_matches_product_visibility(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        # New APIs must be registered as FEATURE_NOT_SUPPORT stubs in both product
        # defs. Effective visibility follows each product default: tiny keeps the
        # catalog EXPORT, arch5162 hides the stub via its product-level HIDDEN.
        product_defaults = {"tiny": "CATALOG", "arch5162": "HIDDEN"}
        for product, stub_visibility in product_defaults.items():
            _, names, parsed_visibility, visibility_overrides = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            self.assertEqual(parsed_visibility, stub_visibility)
            for name in ("rtSetDeviceFlags", "rtGetDeviceFlags"):
                with self.subTest(product=product, api=name):
                    self.assertIn(name, names)
                    self.assertIn(name, catalog)
                    self.assertEqual(catalog[name].policy, "FEATURE_NOT_SUPPORT")
                    self.assertEqual(catalog[name].visibility, "EXPORT")
                    self.assertNotIn(name, visibility_overrides)
                    self.assertEqual(
                        GENERATOR.resolve_stub_visibility(
                            catalog[name],
                            parsed_visibility,
                            visibility_overrides.get(name),
                        ),
                        "HIDDEN" if product == "arch5162" else "EXPORT",
                    )

    def test_retired_async_memory_apis_follow_product_stub_visibility(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        names_to_check = (
            "rtMemcpyAsync",
            "rtMemcpyAsyncEx",
            "rtMemcpyAsyncWithOffset",
            "rtMemcpyD2DAddrAsync",
            "rtsMemcpyAsyncWithDesc",
            "rtsGetMemcpyDescSize",
        )
        for product, expected_visibility in (
            ("tiny", "EXPORT"),
            ("arch5162", "HIDDEN"),
        ):
            _, names, stub_visibility, visibility_overrides = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            for name in names_to_check:
                with self.subTest(product=product, api=name):
                    self.assertIn(name, names)
                    entry = catalog[name]
                    self.assertEqual(entry.policy, "FEATURE_NOT_SUPPORT")
                    self.assertEqual(
                        GENERATOR.resolve_stub_visibility(
                            entry, stub_visibility, visibility_overrides.get(name)
                        ),
                        expected_visibility,
                    )

    def test_migrated_vmm_entries_are_unsupported_on_tiny_and_arch5162(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        entries = (
            "rtReserveMemAddress",
            "rtReleaseMemAddress",
            "rtFreePhysical",
            "rtMapMem",
            "rtUnmapMem",
            "rtsMemFreeAddress",
            "rtsMemFreePhysical",
            "rtsMemMap",
            "rtsMemUnmap",
            "rtMemMapNoAccess",
            "rtMemExportToShareableHandle",
            "rtsMemExportToShareableHandle",
            "rtMemImportFromShareableHandle",
            "rtsMemImportFromShareableHandle",
            "rtMemSetPidToShareableHandle",
            "rtsMemSetPidToShareableHandle",
            "rtMemGetAllocationGranularity",
            "rtsMemGetAllocationGranularity",
            "rtMemExportToShareableHandleV2",
            "rtMemImportFromShareableHandleV2",
            "rtMemSetPidToShareableHandleV2",
            "rtMemSetAccess",
            "rtMemGetAccess",
            "rtMemRetainAllocationHandle",
            "rtMemGetAllocationPropertiesFromHandle",
            "rtMemGetAddressRange",
            "rtMemMapSelectedLink",
            "rtMemMapSetLink",
        )
        for product in ("tiny", "arch5162"):
            _, names, visibility, overrides = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            for name in entries:
                with self.subTest(product=product, api=name):
                    self.assertIn(name, names)
                    entry = catalog[name]
                    self.assertEqual(entry.policy, "FEATURE_NOT_SUPPORT")
                    self.assertEqual(
                        GENERATOR.resolve_stub_visibility(
                            entry, visibility, overrides.get(name)
                        ),
                        "EXPORT" if product == "tiny" else "HIDDEN",
                    )
            if product == "tiny":
                # The Tiny stub catalog already covers these VMM lifecycle APIs.
                for name in (
                    "rtMallocPhysical",
                    "rtsMemReserveAddress",
                    "rtsMemMallocPhysical",
                ):
                    self.assertIn(name, names)
            else:
                self.assertEqual(overrides["rtMallocPhysical"], "EXPORT")

    def test_product_stubs_do_not_report_errmsg(self):
        catalog_path = REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        _, catalog = GENERATOR.parse_catalog(catalog_path)
        for product in ("tiny", "arch5162"):
            product_path = (
                REPO_ROOT
                / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            _, stub_names, stub_visibility, visibility_overrides = (
                GENERATOR.parse_product_def(product_path)
            )
            source = GENERATOR.render_source(
                product,
                [catalog[name] for name in stub_names],
                stub_visibility,
                visibility_overrides,
            )
            self.assertNotIn("RT_LOG_OUTER_MSG", source)
            self.assertNotIn("ErrorCode::", source)
            self.assertEqual(
                source.count("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;"),
                sum(catalog[name].policy == "FEATURE_NOT_SUPPORT" for name in stub_names),
            )

    def test_arch5162_product_matches_confirmed_api_support(self):
        catalog_path = REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        product_path = REPO_ROOT / "src/runtime/cmake/arch5162_unsupported_runtime_api.def"
        catalog_version, catalog = GENERATOR.parse_catalog(catalog_path)
        product_version, names, stub_visibility, visibility_overrides = GENERATOR.parse_product_def(product_path)

        self.assertEqual(catalog_version, product_version)
        self.assertEqual(stub_visibility, "HIDDEN")
        self.assertEqual(
            visibility_overrides,
            {
                "rtAicpuInfoLoad": "EXPORT",
                "rtAicpuKernelLaunchExWithArgs": "EXPORT",
                "rtAicpuKernelLaunchWithFlag": "EXPORT",
                "rtBinarySetExceptionCallback": "EXPORT",
                "rtCacheLastTaskOpInfo": "EXPORT",
                "rtCheckArchCompatibility": "EXPORT",
                "rtCmoAddrTaskLaunch": "EXPORT",
                "rtCpuKernelLaunchWithFlag": "EXPORT",
                "rtCtxGetOverflowAddr": "EXPORT",
                "rtDebugRegister": "EXPORT",
                "rtDebugRegisterForStream": "EXPORT",
                "rtDebugUnRegister": "EXPORT",
                "rtDebugUnRegisterForStream": "EXPORT",
                "rtDevBinaryRegister": "EXPORT",
                "rtDevBinaryUnRegister": "EXPORT",
                "rtDumpAddrSet": "EXPORT",
                "rtEschedSubmitEventSync": "EXPORT",
                "rtFlushCache": "EXPORT",
                "rtFree": "EXPORT",
                "rtFreeHost": "EXPORT",
                "rtFunctionRegister": "EXPORT",
                "rtFusionLaunch": "EXPORT",
                "rtGetBinaryDeviceBaseAddr": "EXPORT",
                "rtGetC2cCtrlAddr": "EXPORT",
                "rtGetDevMsg": "EXPORT",
                "rtGetDeviceCapability": "EXPORT",
                "rtGetDeviceCount": "EXPORT",
                "rtGetDeviceIDs": "EXPORT",
                "rtGetDeviceStatus": "EXPORT",
                "rtGetFunctionByName": "EXPORT",
                "rtGetRtCapability": "EXPORT",
                "rtGetRunMode": "EXPORT",
                "rtGetTaskBufferLen": "EXPORT",
                "rtInvalidCache": "EXPORT",
                "rtKernelFusionEnd": "EXPORT",
                "rtKernelFusionStart": "EXPORT",
                "rtKernelGetAddrAndPrefCnt": "EXPORT",
                "rtKernelGetAddrAndPrefCntV2": "EXPORT",
                "rtKernelLaunch": "EXPORT",
                "rtKernelLaunchEx": "EXPORT",
                "rtKernelLaunchFwk": "EXPORT",
                "rtKernelLaunchWithFlag": "EXPORT",
                "rtKernelLaunchWithFlagV2": "EXPORT",
                "rtKernelLaunchWithHandle": "EXPORT",
                "rtKernelLaunchWithHandleV2": "EXPORT",
                "rtLaunchDqsTask": "EXPORT",
                "rtLaunchSqeUpdateTask": "EXPORT",
                "rtMalloc": "EXPORT",
                "rtMallocCached": "EXPORT",
                "rtMallocHost": "EXPORT",
                "rtMallocPhysical": "EXPORT",
                "rtMbufAlloc": "EXPORT",
                "rtMbufAllocEx": "EXPORT",
                "rtMbufFree": "EXPORT",
                "rtMbufGetBuffAddr": "EXPORT",
                "rtMbufInit": "EXPORT",
                "rtMemGetInfo": "EXPORT",
                "rtMemGetInfoByType": "EXPORT",
                "rtMemGetInfoEx": "EXPORT",
                "rtMemGrpAddProc": "EXPORT",
                "rtMemGrpAttach": "EXPORT",
                "rtMemGrpCreate": "EXPORT",
                "rtMemGrpQuery": "EXPORT",
                "rtMemQueueAttach": "EXPORT",
                "rtMemQueueCreate": "EXPORT",
                "rtMemQueueDeQueue": "EXPORT",
                "rtMemQueueDeQueueBuff": "EXPORT",
                "rtMemQueueDestroy": "EXPORT",
                "rtMemQueueEnQueue": "EXPORT",
                "rtMemQueueEnQueueBuff": "EXPORT",
                "rtMemQueueGrant": "EXPORT",
                "rtMemQueueInit": "EXPORT",
                "rtMemQueueInitQS": "EXPORT",
                "rtMemQueuePeek": "EXPORT",
                "rtMemQueueQuery": "EXPORT",
                "rtMemQueueQueryInfo": "EXPORT",
                "rtMemQueueReset": "EXPORT",
                "rtMemcpyAsyncPtr": "EXPORT",
                "rtMemcpyEx": "EXPORT",
                "rtMemset": "EXPORT",
                "rtMetadataRegister": "EXPORT",
                "rtModelBindQueue": "EXPORT",
                "rtModelGetHcclStream": "EXPORT",
                "rtModelGetId": "EXPORT",
                "rtNopTask": "EXPORT",
                "rtProfilerTraceEx": "EXPORT",
                "rtQueryDevPid": "EXPORT",
                "rtQueryFunctionRegistered": "EXPORT",
                "rtRegTaskFailCallbackByModule": "EXPORT",
                "rtRegisterAllKernel": "EXPORT",
                "rtSetExceptionExtInfo": "EXPORT",
                "rtSetStreamSqLock": "EXPORT",
                "rtSetStreamSqUnlock": "EXPORT",
                "rtSetTSDevice": "EXPORT",
                "rtStreamSetMode": "EXPORT",
                "rtTaskBuild": "EXPORT",
                "rtsCtxGetFloatOverflowAddr": "EXPORT",
                "rtsDeviceGetInfo": "EXPORT",
                "rtsGetHardwareSyncAddr": "EXPORT",
                "rtsLaunchKernelWithHostArgs": "EXPORT",
                "rtsModelGetId": "EXPORT",
                "rtsPointerGetAttributes": "EXPORT",
                "rtsRegDeviceStateCallback": "EXPORT",
                "rtsRegStreamStateCallback": "EXPORT",
                "rtsStreamGetAttribute": "EXPORT",
                "rtsValueWait": "EXPORT",
                "rtsValueWrite": "EXPORT",
            },
        )
        self.assertIn("rtsProfTrace", names)
        self.assertFalse(set(names) - set(catalog))
        self.assertEqual(names, sorted(names))
        self.assertEqual(len(catalog), 812)
        self.assertEqual(
            sum(catalog[name].policy == "SUCCESS_NOOP" for name in names), 3
        )
        self.assertEqual(
            sum(catalog[name].policy == "VOID_NOOP" for name in names), 1
        )
        generated_tests = GENERATOR.render_test_source(
            "arch5162", [catalog[name] for name in names]
        )
        self.assertEqual(
            generated_tests.count("TEST(Arch5162RuntimeApiStubTest,"), len(names)
        )
        for api in (
            "rtCtxGetCurrentDefaultStream",
            "rtDatadumpInfoLoadWithFlag",
            "rtDevVA2PA",
            "rtEventRecord",
            "rtGeneralCtrl",
            "rtGetDeviceInfo",
            "rtGetEventID",
            "rtGetNotifyID",
            "rtGetOpExecuteTimeoutV2",
            "rtGetOpTimeOutInterval",
            "rtGetSocVersion",
            "rtGetSocSpec",
            "rtGetStreamId",
            "rtGetTsMemType",
            "rtGetVisibleDeviceIdByLogicDeviceId",
            "rtLabelDestroy",
            "rtLabelSet",
            "rtLabelSwitchByIndex",
            "rtMemcpy",
            "rtMemcpyAsyncWithCfg",
            "rtModelCreate",
            "rtModelLoadComplete",
            "rtModelUnbindStream",
            "rtNotifyDestroy",
            "rtNotifyRecord",
            "rtNotifyWait",
            "rtNotifyWaitWithTimeOut",
            "rtNpuClearFloatDebugStatus",
            "rtNpuGetFloatDebugStatus",
            "rtProfilingCommandHandle",
            "rtSetDevice",
            "rtSetModelName",
            "rtSetTaskTag",
            "rtStarsTaskLaunch",
            "rtStarsTaskLaunchWithFlag",
            "rtStreamActive",
            "rtStreamSwitchEx",
            "rtStreamWaitEventWithTimeout",
            "rtsFree",
        ):
            self.assertIn(api, catalog)
            self.assertNotIn(api, names)
        expected_stub_apis = {
            "rtCheckArchCompatibility",
            "rtCtxGetOverflowAddr",
            "rtFreeHost",
            "rtDeviceGetStreamPriorityRange",
            "rtGetAvailEventNum",
            "rtKernelFusionEnd",
            "rtKernelFusionStart",
            "rtModelGetHcclStream",
            "rtModelGetId",
            "rtSetStreamSqLock",
            "rtSetStreamSqUnlock",
            "rtSetTSDevice",
            "rtsCtxGetFloatOverflowAddr",
            "rtsDeviceGetInfo",
            "rtsMallocHost",
            "rtsRegDeviceStateCallback",
            "rtsRegStreamStateCallback",
            "rtAicpuInfoLoad",
            "rtAicpuKernelLaunchExWithArgs",
            "rtAicpuKernelLaunchWithFlag",
            "rtDumpAddrSet",
            "rtGetC2cCtrlAddr",
            "rtGetDevMsg",
            "rtKernelLaunchEx",
            "rtKernelLaunchWithFlagV2",
            "rtKernelLaunchWithHandleV2",
            "rtMemGetInfo",
            "rtMemQueueQuery",
            "rtMemcpyAsyncPtr",
            "rtMemcpyAsyncWithCfgV2",
            "rtMemcpyEx",
            "rtModelBindQueue",
            "rtNopTask",
            "rtRegTaskFailCallbackByModule",
            "rtSetExceptionExtInfo",
            "rtStreamSetMode",
            "rtsGetHardwareSyncAddr",
            "rtsLaunchKernelWithHostArgs",
            "rtsModelGetId",
            "rtsValueWait",
            "rtsValueWrite",
            "rtBinaryLoadWithoutTilingKey",
            "rtDeviceGetHostAtomicCapabilities",
            "rtDeviceGetLimit",
            "rtDeviceGetP2PAtomicCapabilities",
            "rtEventCreate",
            "rtEventCreateExWithFlag",
            "rtEventCreateWithFlag",
            "rtEventDestroy",
            "rtEventElapsedTime",
            "rtEventGetTimeStamp",
            "rtEventRecordWithFlag",
            "rtGetModelByStream",
            "rtMemAlloc",
            "rtMemGetAddressRange",
            "rtMemGetHandleForAddressRange",
            "rtMemMapSelectedLink",
            "rtModelAddHcclStream",
            "rtModelGetTasks",
            "rtModelTaskEnable",
            "rtModelTaskGetEnabled",
            "rtStreamWaitEventWithFlag",
            "rtSnapShotProcessGetRestoreThreadId",
            "rtsMalloc",
            "rtsLaunchUpdateTask",
            "rtsModelAbort",
        }
        for api in expected_stub_apis:
            self.assertIn(api, names)
        # The product also has 628 stubs outside the explicit list above.
        expected_total = 628 + len(expected_stub_apis)
        self.assertEqual(len(names), expected_total)
        self.assertEqual(len(set(catalog) - set(names)), len(catalog) - expected_total)
        # Three SUCCESS_NOOP and one VOID_NOOP are checked separately.
        self.assertEqual(
            sum(catalog[name].policy == "FEATURE_NOT_SUPPORT" for name in names),
            expected_total - 4,
        )
        self.assertEqual(catalog["rtsValueWrite"].policy, "FEATURE_NOT_SUPPORT")
        self.assertEqual(catalog["rtsProfTrace"].policy, "FEATURE_NOT_SUPPORT")
        prof_trace_source = GENERATOR.render_stub(
            catalog["rtsProfTrace"], stub_visibility, visibility_overrides.get("rtsProfTrace")
        )
        self.assertNotIn("VISIBILITY_DEFAULT", prof_trace_source)
        self.assertIn("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;", prof_trace_source)
        self.assertNotIn("rtDeinit", names)
        self.assertNotIn("rtGetDevice", names)
        self.assertEqual(catalog["rtDeinit"].policy, "VOID_NOOP")

    def test_tiny_product_matches_confirmed_api_support(self):
        catalog_version, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        version, names, visibility, overrides = GENERATOR.parse_product_def(
            REPO_ROOT / "src/runtime/cmake/tiny_unsupported_runtime_api.def"
        )
        tiny_stubs = set(names)
        expected_stub_apis = {
            "rtBinaryEnumerateFunctions",
            "rtGetModelByStream",
            "rtGetSocSpec",
            "rtKernelLaunchEx",
            "rtKernelLaunchFwk",
            "rtMalloc",
            "rtModelAddHcclStream",
            "rtNonBlockingLaunchBegin",
            "rtNonBlockingLaunchEnd",
        }
        expected_real_apis = {"rtGetVisibleDeviceIdByLogicDeviceId", "rtModelGetHcclStream", "rtSetDevice"}

        self.assertEqual(version, catalog_version)
        self.assertSetEqual(tiny_stubs - catalog.keys(), set(), "tiny stub names missing from the catalog")
        self.assertSetEqual(expected_stub_apis - tiny_stubs, set(), "missing required tiny stubs")
        self.assertSetEqual(
            expected_real_apis - catalog.keys(), set(), "expected tiny real APIs missing from the catalog"
        )
        self.assertSetEqual(expected_real_apis & tiny_stubs, set(), "unexpected stubs for tiny real APIs")
        self.assertEqual(visibility, "CATALOG")
        self.assertFalse(overrides, "tiny stub visibility follows the catalog")

    def test_rectified_device_and_event_frontends_have_product_stubs(self):
        apis = (
            "rtDeviceGetLimit",
            "rtDeviceGetSuspendConfig",
            "rtDeviceL2CacheFlush",
            "rtDeviceResumeExecution",
            "rtDeviceSetLimit",
            "rtDeviceSetSuspendConfig",
            "rtDeviceSuspendExecution",
            "rtDeviceTaskAbort",
            "rtEventCreate",
            "rtEventCreateExWithFlag",
            "rtEventCreateWithFlag",
            "rtEventDestroy",
            "rtEventElapsedTime",
            "rtEventGetTimeStamp",
            "rtsDeviceTaskAbort",
            "rtsEventCreate",
            "rtsEventCreateEx",
            "rtsEventDestroy",
            "rtsEventElapsedTime",
            "rtsEventGetTimeStamp",
        )
        self.assert_product_stubs(apis)

    def test_query_frontends_are_unsupported_on_tiny_and_arch5162(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        query_apis = (
            "rtGetAvailEventNum",
            "rtsEventGetAvailNum",
            "rtsStreamGetAvailableNum",
            "rtDeviceGetStreamPriorityRange",
            "rtsDeviceGetStreamPriorityRange",
        )
        for product in ("tiny", "arch5162"):
            _, names, visibility, overrides = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            for api in query_apis:
                with self.subTest(product=product, api=api):
                    self.assertIn(api, names)
                    self.assertEqual(catalog[api].policy, "FEATURE_NOT_SUPPORT")
                    self.assertNotIn(api, overrides)
                    if product == "arch5162":
                        self.assertEqual(
                            GENERATOR.resolve_stub_visibility(catalog[api], visibility),
                            "HIDDEN",
                        )
            source = GENERATOR.render_source(product, [catalog[api] for api in query_apis])
            self.assertEqual(
                source.count("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;"), len(query_apis)
            )

    def test_isolated_memory_rt_frontends_are_unsupported_on_small_products(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        memory_names = (
            "rtsMemsetAsync", "rtMemsetD32", "rtMemsetD32Async",
            "rtsMemcpyBatch", "rtsMemcpyBatchAsync", "rtsSetMemcpyDesc",
            "rtMemRegisterUbSegment", "rtMemGetHandleForAddressRange",
            "rtsLaunchReduceAsyncTask", "rtReduceAsync", "rtReduceAsyncV2",
            "rtReduceAsyncWithCfg", "rtReduceAsyncWithCfgV2",
        )
        for product in ("tiny", "arch5162"):
            _, names, _, _ = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            self.assertNotIn("rtMemsetAsync", names)
            self.assertNotIn("rtGetDevice", names)
            self.assertIn("rtsGetDevice", names)
            self.assertEqual(catalog["rtsGetDevice"].policy, "FEATURE_NOT_SUPPORT")
            for name in memory_names:
                with self.subTest(product=product, name=name):
                    self.assertIn(name, names)
                    self.assertEqual(catalog[name].policy, "FEATURE_NOT_SUPPORT")

    def assert_product_stubs(self, apis):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        for product in ("tiny", "arch5162"):
            _, names, visibility, overrides = GENERATOR.parse_product_def(
                REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
            )
            for name in apis:
                with self.subTest(product=product, api=name):
                    self.assertIn(name, names)
                    self.assertEqual(catalog[name].policy, "FEATURE_NOT_SUPPORT")
            source = GENERATOR.render_source(
                product, [catalog[name] for name in apis], visibility, overrides
            )
            self.assertEqual(
                source.count("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;"), len(apis)
            )
            self.assertNotIn("Api::Instance", source)
            self.assertNotIn("RT_VALIDATE_AND_UNWRAP_OBJECT", source)

    def test_stream_batch_mem_op_is_unsupported_on_tiny_and_arch5162(self):
        _, catalog = GENERATOR.parse_catalog(
            REPO_ROOT / "src/runtime/api/runtime_api_stub_catalog.def"
        )
        entry = catalog["rtStreamBatchMemOp"]
        self.assertEqual(entry.policy, "FEATURE_NOT_SUPPORT")
        for product in ("tiny", "arch5162"):
            with self.subTest(product=product):
                _, names, _, _ = GENERATOR.parse_product_def(
                    REPO_ROOT / f"src/runtime/cmake/{product}_unsupported_runtime_api.def"
                )
                self.assertIn(entry.name, names)

    def test_arch5162_acl_tests_reference_product_stubs(self):
        product_path = REPO_ROOT / "src/runtime/cmake/arch5162_unsupported_runtime_api.def"
        _, runtime_stub_names, _, _ = GENERATOR.parse_product_def(product_path)
        runtime_stub_set = set(runtime_stub_names)

        acl_def_path = (
            REPO_ROOT
            / "tests/ut/runtime/runtime/test/platform/arch5162/arch5162_unsupported_acl_api.def"
        )
        content = GENERATOR.strip_comments(acl_def_path.read_text(encoding="utf-8"))
        macros = (
            "ARCH5162_UNSUPPORTED_ACL_API",
            "ARCH5162_UNSUPPORTED_ACL_API_WITH_ARGS",
            "ARCH5162_UNSUPPORTED_ACL_API_WITH_EXPECTED",
            "ARCH5162_UNSUPPORTED_ACL_API_WITH_ARGS_AND_EXPECTED",
            "ARCH5162_UNSUPPORTED_ACL_POINTER_API_WITH_ARGS",
        )
        mappings = []
        for macro in macros:
            for invocation in GENERATOR.extract_invocations(content, macro):
                fields = GENERATOR.split_top_level(invocation)
                mappings.append((fields[0], fields[1]))

        acl_names = [acl_name for acl_name, _ in mappings]
        self.assertEqual(len(acl_names), 253)
        self.assertIn(("aclrtStreamBatchMemOp", "rtStreamBatchMemOp"), mappings)
        self.assertFalse(any(name.startswith("acltdt") for name in acl_names))
        self.assertEqual(len(acl_names), len(set(acl_names)))
        self.assertFalse(
            {runtime_name for _, runtime_name in mappings} - runtime_stub_set
        )

    def test_rejects_duplicate_product_api(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB(rtUnsupported)
RUNTIME_API_STUB(rtUnsupported)
""")
        with self.assertRaisesRegex(ValueError, "duplicate stub APIs"):
            GENERATOR.parse_product_def(product_path)

    def test_hides_product_stubs_and_reports_effective_visibility(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB_VISIBILITY(HIDDEN)
RUNTIME_API_STUB(rtUnsupported, EXPORT)
RUNTIME_API_STUB(rtNoop)
""")
        _, catalog = GENERATOR.parse_catalog(self.catalog_path)
        _, names, stub_visibility, visibility_overrides = GENERATOR.parse_product_def(product_path)

        self.assertEqual(stub_visibility, "HIDDEN")
        source = GENERATOR.render_source(
            "test", [catalog[name] for name in names], stub_visibility, visibility_overrides
        )
        self.assertEqual(source.count("VISIBILITY_DEFAULT"), 1)
        self.assertIn("VISIBILITY_DEFAULT\nrtError_t rtUnsupported", source)
        self.assertNotIn("VISIBILITY_DEFAULT\nrtError_t rtNoop", source)

        report_path = self.root / "provider.csv"
        GENERATOR.write_report(
            report_path, "test", catalog, names, stub_visibility, visibility_overrides
        )
        with report_path.open(encoding="utf-8", newline="") as report:
            rows = {row["api"]: row for row in csv.DictReader(report)}
        self.assertEqual(rows["rtUnsupported"]["stub_visibility"], "EXPORT")
        self.assertEqual(rows["rtNoop"]["stub_visibility"], "HIDDEN")
        self.assertEqual(rows["rtMemoryReserved"]["stub_visibility"], "")
        self.assertEqual(rows["rtVoidNoop"]["stub_visibility"], "")

    def test_rejects_export_override_for_catalog_hidden_api(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB_VISIBILITY(HIDDEN)
RUNTIME_API_STUB(rtVoidNoop, EXPORT)
""")
        result = self.run_generator(product_path)

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("cannot export catalog-hidden API rtVoidNoop", result.stderr)

    def test_rejects_unknown_api_visibility_override(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB(rtUnsupported, UNKNOWN)
""")
        with self.assertRaisesRegex(ValueError, "unsupported stub visibility"):
            GENERATOR.parse_product_def(product_path)

    def test_rejects_product_stub_with_too_many_fields(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB(rtUnsupported, EXPORT, HIDDEN)
""")
        with self.assertRaisesRegex(ValueError, "expects 1 or 2 fields"):
            GENERATOR.parse_product_def(product_path)

    def test_rejects_duplicate_product_stub_visibility(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB_VISIBILITY(HIDDEN)
RUNTIME_API_STUB_VISIBILITY(CATALOG)
RUNTIME_API_STUB(rtUnsupported)
""")
        with self.assertRaisesRegex(ValueError, "at most one RUNTIME_API_STUB_VISIBILITY"):
            GENERATOR.parse_product_def(product_path)

    def test_rejects_unknown_product_stub_visibility(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB_VISIBILITY(UNKNOWN)
RUNTIME_API_STUB(rtUnsupported)
""")
        with self.assertRaisesRegex(ValueError, "unsupported product stub visibility"):
            GENERATOR.parse_product_def(product_path)

    def test_rejects_unknown_policy(self):
        self.catalog_path.write_text(
            "RUNTIME_API_CATALOG_VERSION(1)\n"
            "RUNTIME_API(module, rtError_t, rtApi, (void), (), UNKNOWN, EXPORT)\n",
            encoding="utf-8",
        )
        with self.assertRaisesRegex(ValueError, "unsupported policy"):
            GENERATOR.parse_catalog(self.catalog_path)

    def test_rejects_errmsg_metadata(self):
        for metadata in ('"Calling API"', '"Calling API", "Unsupported operation"'):
            with self.subTest(metadata=metadata):
                self.catalog_path.write_text(
                    "RUNTIME_API_CATALOG_VERSION(1)\n"
                    "RUNTIME_API(module, rtError_t, rtApi, (void), (), FEATURE_NOT_SUPPORT, EXPORT, "
                    + metadata + ")\n", encoding="utf-8",
                )
                with self.assertRaisesRegex(ValueError, "expects 7 fields"):
                    GENERATOR.parse_catalog(self.catalog_path)

    def test_rejects_unknown_visibility(self):
        self.catalog_path.write_text(
            "RUNTIME_API_CATALOG_VERSION(1)\n"
            "RUNTIME_API(module, rtError_t, rtApi, (void), (), FEATURE_NOT_SUPPORT, UNKNOWN)\n",
            encoding="utf-8",
        )
        with self.assertRaisesRegex(ValueError, "unsupported visibility"):
            GENERATOR.parse_catalog(self.catalog_path)

    def test_rejects_unbalanced_signature(self):
        self.catalog_path.write_text(
            "RUNTIME_API_CATALOG_VERSION(1)\n"
            "RUNTIME_API(module, rtError_t, rtApi, (void, (), FEATURE_NOT_SUPPORT)\n",
            encoding="utf-8",
        )
        with self.assertRaisesRegex(ValueError, "unterminated RUNTIME_API invocation"):
            GENERATOR.parse_catalog(self.catalog_path)

    def test_rejects_unknown_product_api(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(1)
RUNTIME_API_STUB(rtUnknown)
""")
        result = self.run_generator(product_path)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unknown APIs", result.stderr)

    def test_rejects_catalog_version_mismatch(self):
        product_path = self.write_product("""\
RUNTIME_API_CATALOG_VERSION(2)
RUNTIME_API_STUB(rtUnsupported)
""")
        result = self.run_generator(product_path)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("catalog version mismatch", result.stderr)


if __name__ == "__main__":
    unittest.main()
