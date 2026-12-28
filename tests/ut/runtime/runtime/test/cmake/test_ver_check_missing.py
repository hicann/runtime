#!/usr/bin/env python3
# -*- coding: UTF-8 -*-
# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""ver_check.sh must not report a version match when an input file is missing."""

import subprocess
import shutil
import tempfile
import unittest
from pathlib import Path


def find_ver_check():
    for parent in Path(__file__).resolve().parents:
        candidate = parent / "scripts/package/runtime/scripts/ver_check.sh"
        if candidate.is_file():
            return candidate
    raise RuntimeError("cannot locate ver_check.sh")


SCRIPT = find_ver_check()


class TestVerCheckMissingFiles(unittest.TestCase):
    def run_check(self, version_info, dep_version):
        return subprocess.run(
            ["sh", str(SCRIPT), str(version_info), "driver", str(dep_version)],
            capture_output=True,
            text=True,
            check=False,
            timeout=60,
        )

    def run_success_check(self, root):
        script_dir = root / "scripts"
        script_dir.mkdir()
        script = script_dir / "ver_check.sh"
        shutil.copy2(SCRIPT, script)
        (script_dir / "common_func.inc").write_text(
            "check_pkg_ver_deps() {\n"
            "    ver_check_status=SUCC\n"
            "}\n"
        )
        version_info = root / "version.info"
        dep_version = root / "driver" / "version.info"
        dep_version.parent.mkdir()
        version_info.write_text("Version=1.0\n")
        dep_version.write_text("Version=1.0\n")
        return subprocess.run(
            ["sh", str(script), str(version_info), "driver", str(dep_version)],
            capture_output=True,
            text=True,
            check=False,
            timeout=60,
        )

    def test_missing_version_info_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dep = root / "driver" / "version.info"
            dep.parent.mkdir()
            dep.write_text("Version=1.0\n")
            result = self.run_check(root / "version.info", dep)
            self.assertEqual(result.returncode, 1)
            self.assertIn("not exists", result.stdout)
            self.assertNotIn("Check version matched", result.stdout)

    def test_missing_dep_version_info_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            version_info = root / "version.info"
            version_info.write_text("Version=1.0\n")
            result = self.run_check(version_info, root / "driver" / "version.info")
            self.assertEqual(result.returncode, 1)
            self.assertIn("not exists", result.stdout)
            self.assertNotIn("Check version matched", result.stdout)

    def test_existing_version_info_matches(self):
        with tempfile.TemporaryDirectory() as directory:
            result = self.run_success_check(Path(directory))
            self.assertEqual(result.returncode, 0)
            self.assertIn("Check version matched", result.stdout)


if __name__ == "__main__":
    unittest.main()
