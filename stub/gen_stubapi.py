#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2025 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

import os
import re
import sys

PATTERN_FUNCTION = re.compile(
    r'[A-Z][A-Z0-9_]*(?:_API|_VISIBILITY)\s+[^;{}]*?\w+\([^();]*\);|.+\w+\([^();]*\);'
)
PATTERN_RETURN = re.compile(r'([^ ]+[ *])\w+\([^;]+;')

RETURN_STATEMENTS = {
    'aclDataType':          '    return ACL_DT_UNDEFINED;',
    'aclFormat':            '    return ACL_FORMAT_UNDEFINED;',
    'aclError':             '    printf("[ERROR]: stub library cannot be used for execution, please check your \
environment variables and compilation options to make sure you use the correct ACL library.\\n");\n    \
return static_cast<aclError>(ACL_ERROR_COMPILING_STUB_MODE);',
    'void':                 '',
    'size_t':               '    return static_cast<size_t>(0);',
    'uint8_t':              '    return static_cast<uint8_t>(0);',
    'int32_t':              '    return static_cast<int32_t>(0);',
    'uint32_t':             '    return static_cast<uint32_t>(0);',
    'int64_t':              '    return static_cast<int64_t>(0);',
    'uint64_t':             '    return static_cast<uint64_t>(0);',
    'aclFloat16':           '    return static_cast<aclFloat16>(0);',
    'float':                '    return 0.0f;',
    'aclvdecCallback':      '    return nullptr;',
    'acldvppPixelFormat':   '    return PIXEL_FORMAT_YUV_400;',
    'bool':                 '    return false;',
    'acldvppStreamFormat':  '    return H265_MAIN_LEVEL;',
    'aclvencCallback':      '    return nullptr;',
    'double':               '    return static_cast<double>(0.0f);',
    'acldvppBorderType':    '    return BORDER_CONSTANT;',
    'acltdtTensorType':     '    return ACL_TENSOR_DATA_TENSOR;',
    'aclrtBinary':          '    return nullptr;',
    'aclprofSubscribeOpFlag':'   return ACL_SUBSCRIBE_NONE;',
    'aclrtAllocatorDesc':   '    return nullptr;'
}


def collect_header_files(path):
    """input path,return relevant header files"""
    acl_headers = []
    tdt_channel_headers = []
    tdt_queue_headers = []
    prof_headers = []
    for root, dirs, files in os.walk(path):
        files.sort()
        for file in files:
            if file.find("acl_tdt.h") >= 0:
                file_path = os.path.join(root, file)
                file_path = file_path.replace('\\', '/')
                tdt_channel_headers.append(file_path)
            elif file.find("acl_tdt_queue.h") >= 0:
                file_path = os.path.join(root, file)
                file_path = file_path.replace('\\', '/')
                tdt_queue_headers.append(file_path)
            elif file.find("acl_prof.h") >= 0:
                file_path = os.path.join(root, file)
                file_path = file_path.replace('\\', '/')
                prof_headers.append(file_path)
            elif file == "acl_rt_api.h":
                continue  # skip C++ API header, only process acl_rt.h (pure C API)
            else:
                file_path = os.path.join(root, file)
                file_path = file_path.replace('\\', '/')
                acl_headers.append(file_path)
    return acl_headers, tdt_channel_headers, tdt_queue_headers, prof_headers


def collect_functions(file_path):
    signatures = []
    with open(file_path) as f:
        content = f.read()
        matches = PATTERN_FUNCTION.findall(content)
        for signature in matches:
            signatures.append(signature)
    return signatures


def implement_function(func):
    # remove ';'
    function_def = func[:len(func) - 1]
    function_def += '\n'
    function_def += '{\n'
    normalized_func = re.sub(r'\s+', ' ', func)
    m = PATTERN_RETURN.search(normalized_func)
    if m:
        ret_type = m.group(1).strip()
        if RETURN_STATEMENTS.__contains__(ret_type):
            function_def += RETURN_STATEMENTS[ret_type]
        else:
            if ret_type.endswith('*'):
                function_def += '    return nullptr;'
            else:
                raise RuntimeError("[ERROR] Unhandled return type: " + ret_type)
    else:
        function_def += '    return nullptr;'
    function_def += '\n'
    function_def += '}\n'
    return function_def


def generate_stub_file(inc_dir):
    """input inc_dir and return relevant contents"""
    acl_header_files, tdt_channel_header_files, tdt_queue_header_files, prof_header_files = collect_header_files(inc_dir)
    print("header files have been generated")
    acl_content = generate_function(acl_header_files, inc_dir)
    print("acl_content has been generated")
    tdt_channel_content = generate_function(tdt_channel_header_files, inc_dir)
    print("tdt_channel_content has been generated")
    tdt_queue_content = generate_function(tdt_queue_header_files, inc_dir)
    print("tdt_queue_content has been generated")
    prof_content = generate_function(prof_header_files, inc_dir)
    print("prof_content has been generated")
    return acl_content, tdt_channel_content, tdt_queue_content, prof_content


def generate_function(header_files, inc_dir):
    includes = []
    includes.append('#include <stdio.h>\n')
    # generate includes
    for header in header_files:
        if not header.endswith('.h'):
            continue
        include_str = '#include "{}"\n'.format(header[len(inc_dir):])
        includes.append(include_str)

    content = includes
    print("include content build success")
    total = 0
    content.append('\n')
    # generate implement
    for header in header_files:
        if not header.endswith('.h'):
            continue
        content.append("// stub for {}\n".format(header[len(inc_dir):]))
        functions = collect_functions(header)
        print("inc file:{}, number of functions:{}".format(header, len(functions)))
        total += len(functions)
        for func in functions:
            content.append("{}\n".format(implement_function(func)))
            content.append("\n")
    print("implement content build success")
    print('total number of functions is {}'.format(total))
    return content


def gen_code(inc_dir, acl_stub_path, tdt_channel_stub_path, tdt_queue_stub_path, prof_stub_path):
    """input inc_dir and relevant cpp files"""
    if not inc_dir.endswith('/'):
        inc_dir += '/'
    acl_content, tdt_channel_content, tdt_queue_content, prof_content = generate_stub_file(inc_dir)
    print("acl_content, tdt_channel_content and tdt_queue_content have been generated")
    with open(acl_stub_path, mode='w') as f:
        f.writelines(acl_content)
    with open(tdt_channel_stub_path, mode='w') as f:
        f.writelines(tdt_channel_content)
    with open(tdt_queue_stub_path, mode='w') as f:
        f.writelines(tdt_queue_content)
    with open(prof_stub_path, mode='w') as f:
        f.writelines(prof_content)

if __name__ == '__main__':
    include_dir = sys.argv[1]
    acl_stub_file = sys.argv[2]
    tdt_channel_stub_file = sys.argv[3]
    tdt_queue_stub_file = sys.argv[4]
    prof_stub_file = sys.argv[5]
    gen_code(include_dir, acl_stub_file, tdt_channel_stub_file, tdt_queue_stub_file, prof_stub_file)
