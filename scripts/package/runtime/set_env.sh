#!/bin/bash
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

# 本脚本通常以 source 方式加载，记录调用方原始 errexit 状态，避免 set -e 泄漏到调用方 shell。
case "$-" in
    *e*) __setenv_errexit_was_set="y" ;;
    *) __setenv_errexit_was_set="n" ;;
esac
set -e

append_env() {
    local name="$1"
    local value="$2"
    local env_value="$(eval echo "\${${name}:-}")"

    if [ "$env_value" = "" ]; then
        read -r $name <<EOF
$value
EOF
    else
        read -r $name <<EOF
$env_value:$value
EOF
    fi
    export $name
}

prepend_env() {
    local name="$1"
    local value="$2"
    local env_value="$(eval echo "\${${name}:-}")"

    if [ "$env_value" = "" ]; then
        read -r $name <<EOF
$value
EOF
    else
        read -r $name <<EOF
$value:$env_value
EOF
    fi
    export $name
}

remove_env() {
    local name="$1"
    local regex="$2"
    local env_value="$(eval echo "\${${name}:-}")"

    read -r $name <<EOF
$(echo "${env_value}" | tr ':' '\n' | grep -v -E "${regex}" | tr '\n' ':' | sed 's/:$//')
EOF
    export $name
}

setenv_main() {
    local version_dirpath install_dirpath my_ld_library_path my_path driver_install_path_param dep_hal_path
    local dep_hal_name="libascend_hal.so"
    local dep_info_file="/etc/ascend_install.info"
    local is_install_driver="n"
    local architecture remove_regex

    version_dirpath="$(dirname "$(readlink -f "$BASH_SOURCE")")"
    install_dirpath="$(dirname "$version_dirpath")"

    # The installation directory is literal; only the version separator is a pattern.
    local escaped_dirpath
    escaped_dirpath=$(printf '%s' "$install_dirpath" | sed 's/[][(){}.^$*+?|\\]/\\&/g')
    remove_regex="^${escaped_dirpath}/cann[/_-]"
    remove_env "PATH" "$remove_regex"
    remove_env "LD_LIBRARY_PATH" "$remove_regex"
    remove_env "PYTHONPATH" "$remove_regex"
    remove_env "CMAKE_PREFIX_PATH" "$remove_regex"

    # 判断driver包是否存在
    my_ld_library_path="$LD_LIBRARY_PATH"
    if [ ! -z "$my_ld_library_path" ]; then
        my_ld_library_path="$(echo "$my_ld_library_path" | tr ':' ' ')"
        for my_path in ${my_ld_library_path}; do
            if echo "$my_path" | grep -q "driver"; then
                if [ -d "$my_path" ]; then
                    dep_hal_path="$(find "$my_path" -name "$dep_hal_name" 2> /dev/null || true)"
                    if [ ! -z "${dep_hal_path}" ]; then
                        is_install_driver="y"
                    fi
                fi
            fi
        done
    fi

    if [ -f "$dep_info_file" ]; then
        driver_install_path_param="$(grep -iw driver_install_path_param $dep_info_file | cut --only-delimited -d"=" -f2-)"
        if [ ! -z "${driver_install_path_param}" ]; then
            my_path="${driver_install_path_param}/driver/lib64"
            if [ -d "$my_path" ]; then
                dep_hal_path="$(find "$my_path" -name "$dep_hal_name" 2> /dev/null || true)"
                if [ ! -z "${dep_hal_path}" ]; then
                    is_install_driver="y"
                fi
            fi
        fi
    fi

    case ":$PATH:" in
        *:/sbin:*) ;;
        *) export PATH="$PATH:/sbin" ;;
    esac

    # 检查 ldconfig 是否存在，并查找指定库
    if command -v ldconfig > /dev/null; then
        if ldconfig -p | grep -q -- "$dep_hal_name"; then
            is_install_driver="y"
        fi
    fi

    if command -v arch > /dev/null; then
        architecture="$(arch)"
    else
        architecture="$(uname -m)"
    fi

    prepend_env "PATH" "$version_dirpath/bin:$version_dirpath/tools/ccec_compiler/bin:$version_dirpath/tools/profiler/bin:$version_dirpath/tools/ascend_system_advisor/asys:$version_dirpath/tools/show_kernel_debug_data:$version_dirpath/tools/msobjdump"
    prepend_env "LD_LIBRARY_PATH" "$version_dirpath/lib64:$version_dirpath/lib64/plugin/opskernel:$version_dirpath/lib64/plugin/nnengine:$version_dirpath/opp/built-in/op_impl/ai_core/tbe/op_tiling/lib/linux/$architecture:/usr/local/Ascend/driver/lib64:/usr/local/Ascend/driver/lib64/common:/usr/local/Ascend/driver/lib64/driver"
    # make compatibility with older versions of behavior
    export PYTHONPATH="$version_dirpath/python/site-packages:$version_dirpath/opp/built-in/op_impl/ai_core/tbe:$PYTHONPATH"

    if [ "$is_install_driver" = "n" ]; then
        append_env "LD_LIBRARY_PATH" "$version_dirpath/devlib"
    fi

    export ASCEND_OPP_PATH="$version_dirpath/opp"
    export ASCEND_AICPU_PATH="$version_dirpath"
    export TOOLCHAIN_HOME="$version_dirpath/toolkit"
    export ASCEND_HOME_PATH="$version_dirpath"
    export ASCEND_TOOLKIT_HOME="$version_dirpath"
    prepend_env "CMAKE_PREFIX_PATH" "$version_dirpath/lib64/cmake"
    prepend_env "CMAKE_PREFIX_PATH" "$version_dirpath/toolkit/tools/tikicpulib/lib/cmake"
}

setenv_main "$@"

# 恢复调用方原始 errexit 状态，避免污染 source 本脚本的 shell。
if [ "$__setenv_errexit_was_set" = "n" ]; then
    set +e
fi
unset __setenv_errexit_was_set
