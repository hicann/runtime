#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
"""Check public Offset copy diagnostics on an online NPU supporting Offset and address-location queries.

This test requires a Runtime build with RUNTIME_ENABLE_ENUM_LOG_NAMES=ON.
Load the standard CANN environment and put the runtime libraries under test first in LD_LIBRARY_PATH.
Run: python3 offset_memcpy_location_npu_test.py --device 0
"""

import argparse
import ctypes as c
from contextlib import ExitStack


ACL_MEMCPY_HOST_TO_DEVICE = 1
ACL_MEMCPY_INNER_DEVICE_TO_DEVICE = 6
ACL_MEM_MALLOC_NORMAL_ONLY = 2
ACL_ERROR_RT_PARAM_INVALID = 107000


def check_offset_diagnostics(device):
    acl = c.CDLL("libacl_rt.so")
    pointer = c.c_void_p
    size = c.c_size_t
    signatures = {
        "aclInit": [c.c_char_p], "aclFinalize": [],
        "aclrtSetDevice": [c.c_int], "aclrtResetDevice": [c.c_int],
        "aclrtCreateStream": [c.POINTER(pointer)], "aclrtDestroyStream": [pointer],
        "aclrtMalloc": [c.POINTER(pointer), size, c.c_int], "aclrtFree": [pointer],
        "aclrtMallocHost": [c.POINTER(pointer), size], "aclrtFreeHost": [pointer],
        "aclrtMemcpy": [pointer, size, pointer, size, c.c_int],
        "aclrtMemcpyAsyncWithOffset": [pointer, size, size, pointer, size, size, c.c_int, pointer],
        "aclGetRecentErrMsg": [],
    }
    for name, args in signatures.items():
        getattr(acl, name).argtypes = args
    acl.aclGetRecentErrMsg.restype = c.c_char_p

    def ok(function, *args):
        result = function(*args)
        if result != 0:
            raise RuntimeError(f"{function.__name__} returned {result}")

    with ExitStack() as cleanup:
        ok(acl.aclInit, None)
        cleanup.callback(ok, acl.aclFinalize)
        ok(acl.aclrtSetDevice, device)
        cleanup.callback(ok, acl.aclrtResetDevice, device)
        stream = pointer()
        ok(acl.aclrtCreateStream, c.byref(stream))
        cleanup.callback(ok, acl.aclrtDestroyStream, stream)

        def device_buffer(byte_count):
            buf = pointer()
            ok(acl.aclrtMalloc, c.byref(buf), byte_count, ACL_MEM_MALLOC_NORMAL_ONLY)
            cleanup.callback(ok, acl.aclrtFree, buf)
            return buf

        def address_slots(data):
            byte_count = c.sizeof(pointer)
            host_slot = pointer()
            ok(acl.aclrtMallocHost, c.byref(host_slot), byte_count)
            cleanup.callback(ok, acl.aclrtFreeHost, host_slot)
            c.memmove(host_slot, c.byref(data), byte_count)
            device_slot = device_buffer(byte_count)
            ok(acl.aclrtMemcpy, device_slot, byte_count, host_slot, byte_count, ACL_MEMCPY_HOST_TO_DEVICE)
            return host_slot, device_slot

        src_host, src_device = address_slots(device_buffer(64))
        dst_host, dst_device = address_slots(device_buffer(64))
        host, dev = "MEMORY_LOC_HOST(0)", "MEMORY_LOC_DEVICE(1)"
        cases = (
            (src_host, dst_device, "src", host, dev),
            (src_device, dst_host, "dst", dev, host),
            (src_host, dst_host, "src and dst", host, host),
        )
        for src, dst, parameter, src_location, dst_location in cases:
            acl.aclGetRecentErrMsg()
            result = acl.aclrtMemcpyAsyncWithOffset(dst, 64, 0, src, 4, 0, ACL_MEMCPY_INNER_DEVICE_TO_DEVICE, stream)
            message = (acl.aclGetRecentErrMsg() or b"").decode()
            if result != ACL_ERROR_RT_PARAM_INVALID:
                raise AssertionError(f"{parameter}: returned {result}\n{message}")
            expected = (
                "EE1017", f"Parameter {parameter} is invalid", f"srcLocation={src_location}",
                f"dstLocation={dst_location}", "aclKind=MEMCPY_INNER_DEVICE_TO_DEVICE(6)",
                "executionRtKind=MEMCPY_ADDR_DEVICE_TO_DEVICE(5)",
            )
            for field in expected:
                if field not in message:
                    raise AssertionError(f"{parameter}: missing {field!r}\n{message}")
            print(f"PASS: {parameter}, srcLocation={src_location}, dstLocation={dst_location}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", type=int, default=0, help="logical NPU device ID")
    check_offset_diagnostics(parser.parse_args().device)
