#!/bin/bash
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
env_script="${SCRIPT_DIR}/../../../set_sample_env.sh"
if [[ ! -f "${env_script}" ]]; then
    echo "[ERROR]: Cannot find ${env_script}."
    exit 1
fi
source "${env_script}" || exit 1
# Keep build failures fatal after the shared script restores its shell options.
set -euo pipefail

if [[ -z "${SOC_VERSION:-}" || -z "${ASCENDC_CMAKE_DIR:-}" || ! -f "${ASCENDC_CMAKE_DIR}/ascendc.cmake" ]]; then
    echo "[ERROR]: SOC_VERSION and a valid ASCENDC_CMAKE_DIR are required."
    exit 1
fi

cd "${SCRIPT_DIR}"
cmake -S . -B build \
    -DSOC_VERSION="${SOC_VERSION}" \
    -DASCENDC_CMAKE_DIR="${ASCENDC_CMAKE_DIR}" \
    -DASCEND_CANN_PACKAGE_PATH="${ASCEND_HOME_PATH}"
cmake --build build --parallel
cmake --install build --prefix "${SCRIPT_DIR}/out"
./build/main "${SCRIPT_DIR}/out/fatbin/registered_batch_add_kernel/registered_batch_add_kernel.o"
