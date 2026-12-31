#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

import importlib
import re
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[6]
CMAKE_DIR = ROOT / "src/runtime/cmake"
sys.path.insert(0, str(CMAKE_DIR))
GENERATOR = importlib.import_module("generate_acl_rt_dispatch_stubs")


class AclRtDispatchStubTest(unittest.TestCase):
    def test_product_dispatch_selection(self):
        headers = list((ROOT / "src/acl/aclrt_impl").glob("acl_rt_*_dispatch.h"))
        memory = {
            "AclMemAlloc", "AclMallocHost", "AclMallocHostWithCfg", "AclHostRegister", "AclHostRegisterV2",
            "AclHostGetDevicePointer", "AclHostGetDevicePointerAddrRange", "AclHostUnregister",
            "AclHostMemMapCapabilities", "AclFreeHostWithDevSync", "AclMemcpyAsyncWithOffset",
            "AclDeviceGetBareTgid", "AclIpcMemGetExportKey", "AclIpcMemClose", "AclIpcMemImportByKey",
            "AclReserveMemAddress", "AclReleaseMemAddress", "AclMallocPhysical", "AclFreePhysical", "AclMapMem",
            "AclUnmapMem", "AclMemMapNoAccess", "AclMemSetAccess", "AclMemGetAccess",
            "AclMemRetainAllocationHandle", "AclMemGetAllocationPropertiesFromHandle", "AclMemGetAddressRange",
            "AclMemGetAllocationGranularity", "AclMemExportToShareableHandle", "AclMemExportToShareableHandleV2",
            "AclMemImportFromShareableHandle", "AclMemImportFromShareableHandleV2",
            "AclMemSetPidToShareableHandle", "AclMemSetPidToShareableHandleV2", "AclMemMapSelectedLink",
            "AclMemMapSetLink", "AclMemRegisterUbSegment", "AclMemGetHandleForAddressRange", "AclMemcpyBatch",
            "AclMemcpyBatchAsync", "AclMemsetD32", "AclMemsetD32Async", "AclLaunchReduceAsyncTask",
            "AclSetMemcpyDesc", "AclMemcpyAsyncWithDesc",
        }
        device = {
            "AclDeviceGetLimit", "AclDeviceSetLimit", "AclDeviceGetSuspendConfig", "AclDeviceSetSuspendConfig",
            "AclDeviceL2CacheFlush", "AclDeviceResumeExecution", "AclDeviceSuspendExecution", "AclDeviceTaskAbort",
        }
        common = memory | device
        for product, expected in (("tiny", common | {"AclGetSocSpec"}), ("arch5162", common)):
            with self.subTest(product=product):
                source = GENERATOR.render_source(CMAKE_DIR / f"{product}_unsupported_acl_rt_dispatch.def", headers)
                self.assertCountEqual(re.findall(r"aclError (Acl\w+)\(", source), expected)
                self.assertEqual(source.count("return ACL_ERROR_RT_FEATURE_NOT_SUPPORT;"), len(expected))
                self.assertIn("namespace cce::runtime {", source)
                self.assertNotIn('extern "C"', source)
                self.assertNotIn("VISIBILITY_DEFAULT", source)

    def render(self, entries, declarations):
        with tempfile.TemporaryDirectory() as directory:
            product_def = Path(directory) / "test.def"
            header = Path(directory) / "test.h"
            product_def.write_text(entries, encoding="utf-8")
            header.write_text(declarations, encoding="utf-8")
            return GENERATOR.render_source(product_def, [header])

    def test_signature_comes_from_declaration(self):
        signature = "aclError AclTest(\n    const char* label, void** output, uint32_t size)"
        source = self.render("ACL_RT_DISPATCH_STUB(AclTest)", signature + ";")
        self.assertIn(signature + "\n{", source)
        self.assertEqual(re.findall(r"\(void\)(\w+);", source), ["label", "output", "size"])

    def test_reject_invalid_product_entries(self):
        entry = "ACL_RT_DISPATCH_STUB(AclTest)"
        for entries, error in ((entry + "\n" + entry, "duplicate"), ("ACL_API_STUB(AclTest)", "invalid"),
                               ("ACL_RT_DISPATCH_STUB(AclUnknown)", "missing")):
            with self.subTest(entries=entries), self.assertRaisesRegex(ValueError, error):
                self.render(entries, "aclError AclTest();")

    def test_reject_ambiguous_or_unnamed_parameters(self):
        entry = "ACL_RT_DISPATCH_STUB(AclTest)"
        with self.assertRaisesRegex(ValueError, "ambiguous"):
            self.render(entry, "aclError AclTest();\naclError AclTest(int value);")
        with self.assertRaisesRegex(ValueError, "named parameter"):
            self.render(entry, "aclError AclTest(void**, uint64_t size);")


if __name__ == "__main__":
    unittest.main()
