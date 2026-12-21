#!/bin/bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Xztxzt.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

# Run both build entry points against a small project without requiring the runtime SDK.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "/tmp/runtime-build.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/tests"
cp "$root/build.sh" "$work/"
cp "$root/tests/build_ut.sh" "$work/tests/"
cd "$work"
export CMAKE_GENERATOR="Unix Makefiles"
cat > CMakeLists.txt <<'CMAKE'
cmake_minimum_required(VERSION 3.16)
project(build_probe NONE)
add_custom_target(marker ALL COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_SOURCE_DIR}/built")
add_custom_target(package)
CMAKE

check_case() {
  local script="$1" input="$2" expected="$3" rc=0
  rm -f built
  printf '%s' "$input" > changed
  bash "$script" -f "$work/changed" > build.log 2>&1 || rc=$?
  if [[ $rc -ne $expected || ( $expected -eq 0 && ! -f built ) || ( $expected -eq 200 && -f built ) ]]; then
    cat build.log >&2
    printf '%s -f with %q: expected exit %d, got %d (check build marker)\n' "$script" "$input" "$expected" "$rc" >&2
    exit 1
  fi
}

for script in build.sh tests/build_ut.sh; do
  rm -rf -- "$work/build"
  check_case "$script" '' 0
  check_case "$script" '   ' 0
  check_case "$script" $'\t\n' 0
  check_case "$script" '""' 0
  check_case "$script" 'docs/test.md' 200
  check_case "$script" $'docs/test.md\nsrc/test.cc' 0
done
