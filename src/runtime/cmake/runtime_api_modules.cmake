# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
include_guard(GLOBAL)

# Only real factories contribute an entry. Keep this list in initialization order.
function(generate_runtime_api_module_table target sources)
    set(impl "${RUNTIME_API_DIR}/impl")
    set(providers
        "Mbuf=${impl}/api_impl_mbuf.cc"
        "Soma=${impl}/api_impl_soma.cc"
        "Event=${impl}/api_impl_creator.cc"
        "KernelFunc=${impl}/api_impl_kernel_func.cc"
        "Esched=${impl}/api_impl_esched.cc"
        "Snapshot=${RUNTIME_CORE_DIR}/../feature/snapshot/api_impl_snapshot.cc"
        "RtConfig=${impl}/api_impl_rt_config.cc"
        "DeviceTopology=${impl}/api_impl_device_topology.cc"
        "KernelArgs=${impl}/api_impl_kernel_args.cc"
        "IpcMemory=${impl}/api_impl_ipc_memory.cc"
        "MemQueue=${impl}/api_impl_mem_queue.cc"
        "HostMemory=${impl}/api_impl_host_memory.cc"
        "Vmm=${impl}/api_impl_vmm.cc"
        "Xpu=${impl}/api_impl_xpu_creator.cc"
    )
    set(entries "")
    set(selected "")
    foreach(provider IN LISTS providers)
        string(REPLACE "=" ";" pair "${provider}")
        list(GET pair 0 module)
        list(GET pair 1 source)
        get_filename_component(source "${source}" ABSOLUTE)
        if(NOT source IN_LIST sources)
            continue()
        endif()
        if(module IN_LIST selected)
            message(FATAL_ERROR "${target} includes multiple factories for ${module}")
        endif()
        list(APPEND selected "${module}")
        set(args "&Runtime::apiImpl${module}_, CreateImpl${module}AndGet, DestroyImpl${module}")
        string(APPEND entries "    MakeApiModule<${args}>(),\n")
    endforeach()
    list(LENGTH selected count)
    get_target_property(build_dir ${target} BINARY_DIR)
    set(dir "${build_dir}/generated/api_modules/${target}")
    file(GENERATE OUTPUT "${dir}/runtime_api_module_table.inc"
        CONTENT "static constexpr std::array<ApiModuleOps, ${count}> modules{{\n${entries}}};\n")
    target_include_directories(${target} PRIVATE "${dir}")
endfunction()

# Product libraries and UT archives can select different providers in one build.
function(configure_runtime_api_modules directory)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        get_target_property(sources ${target} SOURCES)
        list(FILTER sources INCLUDE REGEX "(^|/)(runtime|api_impl_[^/]+)\\.cc$")
        set(paths "")
        foreach(source IN LISTS sources)
            get_filename_component(path "${source}" ABSOLUTE BASE_DIR "${directory}")
            list(APPEND paths "${path}")
        endforeach()
        if("${RUNTIME_CORE_DIR}/src/runtime.cc" IN_LIST paths)
            generate_runtime_api_module_table(${target} "${paths}")
        endif()
    endforeach()
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        configure_runtime_api_modules("${child}")
    endforeach()
endfunction()
