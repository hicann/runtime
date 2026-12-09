#!/usr/bin/env bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ENV_SCRIPT="${SCRIPT_DIR}/../../../set_sample_env.sh"
OUTPUT_DIR="${SCRIPT_DIR}/build/out"

die() { echo "[ERROR] $*" >&2; exit 1; }

export ASCEND_INSTALL_PATH="${ASCEND_INSTALL_PATH:-${ASCEND_HOME_PATH:-}}"
[[ -d "${ASCEND_INSTALL_PATH}" ]] || die "Set ASCEND_INSTALL_PATH to the CANN Toolkit directory."
[[ -f "${ENV_SCRIPT}" ]] || die "Cannot find ${ENV_SCRIPT}."
source "${ENV_SCRIPT}"
set -euo pipefail

# set_sample_env.sh detects the SoC of Device 0 and locates the installed Ascend C modules.
[[ -n "${SOC_VERSION:-}" ]] || die "SOC_VERSION was not detected."
case "${SOC_VERSION,,}" in
    ascend950|ascend950pr*|ascend950dt*) ;;
    *) die "Unsupported SOC_VERSION: ${SOC_VERSION}. Use Ascend 950PR or Ascend 950DT." ;;
esac
[[ -n "${ASCENDC_CMAKE_DIR:-}" && -f "${ASCENDC_CMAKE_DIR}/ascendc.cmake" && \
   -f "${ASCENDC_CMAKE_DIR}/asc_modules/FindASC.cmake" ]] || die "The Ascend C CMake modules were not found."

cd "${SCRIPT_DIR}"
cmake -S . -B build
cmake --build build -j"$(nproc)"
cmake --install build --prefix "${OUTPUT_DIR}"
exec "${OUTPUT_DIR}/bin/main" "${OUTPUT_DIR}/fatbin/calibrate_readings_kernel/calibrate_readings_kernel.o"
