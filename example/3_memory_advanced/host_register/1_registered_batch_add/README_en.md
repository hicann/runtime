# 1_registered_batch_add

## Description

When processing consecutive batches, register the host input and output buffers once so the same device can read and write them directly. This sample submits two vector additions with different inputs on one stream. After synchronizing each batch, the host uses the original addresses to check all 16,384 FP16 results. After both batches, the program unregisters and releases the buffers.

## Product Support

| Product | Supported |
| --- | --- |
| Atlas A2 series products | Yes |
| Atlas A3 series products | Yes |
| Ascend 950PR/Ascend 950DT | Yes |

## Compile and Run

1. Install CANN and the Ascend C compiler. Set `ASCEND_INSTALL_PATH` as described in the [sample guide](../../../README_en.md#running-samples).
2. Run `bash run.sh` in this directory. The script detects the device model and builds the [shared vector addition kernel](../../../kernel_func/add_custom.cpp). The program uses logical device 0.

## CANN RUNTIME API

- Initialization and Device management
    - `aclInit`, `aclFinalize`: Initialize and finalize Runtime.
    - `aclrtSetDevice`: Specify the Device used for computation in the current thread.
    - `aclrtResetDevice`: Reset the current compute Device and release its resources.
- Host memory registration and release
    - `aclrtMallocHost`, `aclrtFreeHost`: Allocate and release pinned Host buffers.
    - [`aclrtHostRegister`](../../../../docs/en/api_ref/11-02_host_memory_management.md#aclrtHostRegister): Register each buffer once and get the mapped device address for both kernel launches.
    - `aclrtHostUnregister`: Unregister the buffers when both batches finish.
- Kernel execution and verification
    - `aclrtBinaryLoadFromFile`, `aclrtBinaryGetFunction`, `aclrtBinaryUnLoad`: Load the binary, look up the vector addition function, and unload the binary.
    - `aclrtLaunchKernelWithHostArgs`: Submit a kernel launch with the mapped addresses as arguments.
    - `aclrtCreateStream`, `aclrtSynchronizeStream`, `aclrtDestroyStream`: Create the Stream, wait for each batch, and destroy the Stream.
    - `aclFloatToFloat16`: Generate FP16 input and expected results.

## Sample Output

The program prints the verification result for both batches. An API, result verification, or cleanup failure causes a nonzero exit code.

The sample ran on Atlas A2 (910B4) with CANN 9.3.0 and exited with code `0`.

```text
[INFO]  Batch 1: verified 16384 FP16 results (1.0 + 2.0 = 3.0).
[INFO]  Batch 2: verified 16384 FP16 results (2.0 + 3.0 = 5.0).
[INFO]  Both batches verified. Host buffers unregistered and released.
```
