# 7_model_task_inspection

[简体中文](./README.md) | English

## Description

This sample shows how to inspect the complete task list of a model running instance before executing an ACL Graph and confirm that enabling a backup adds copy work. It captures two graphs on one device. The first graph copies data only to the primary output, and the second writes to both the primary and backup outputs. All 4,096 bytes of the source buffer are `0x5A`.

The program uses `aclmdlRIGetTasks` to query the task count, allocates an array of that size, and fetches the task handles. It executes the graphs only if both task lists are complete and the backup-enabled graph has more tasks. It clears both outputs before each execution and checks every byte afterward. Both graphs must produce `0x5A` in the primary output. The backup output must stay at `0x00` for the first graph and change to `0x5A` for the second.

## Product Support

| Product | Supported |
| --- | :---: |
| Atlas A2 series products | Yes |
| Atlas A3 series products | Yes |
| Ascend 950PR/Ascend 950DT | Yes |

## Compile and Run

Use `npu-smi info` to check the product model before running. The program uses the currently visible logical device 0. Replace `/path/to/cann` with the CANN installation directory containing `set_env.sh` and `lib64/libacl_rt.so`, then run the following commands from the repository root. See the [Sample Usage Guide](../../../README_en.md) for environment setup.

```bash
export ASCEND_INSTALL_PATH=/path/to/cann
bash example/2_advanced_features/model_ri/7_model_task_inspection/run.sh
```

If the ACL headers are outside the CANN installation's `include` directory, set `ASCEND_CANN_INCLUDE_PATH` to the directory containing both `acl/acl.h` and `acl/acl_rt.h`. For example, to use the repository's public headers, check that they match the installed Runtime library version and run the following command from the repository root.

```bash
ASCEND_CANN_INCLUDE_PATH="$PWD/include/external" \
    bash example/2_advanced_features/model_ri/7_model_task_inspection/run.sh
```

## CANN RUNTIME API

The sample uses these APIs for the following operations.

- Initialization and resource management
    - `aclInit` and `aclFinalize` initialize and deinitialize the runtime.
    - `aclrtSetDevice` specifies the compute device for the current thread.
    - `aclrtResetDeviceForce` forcibly resets the current compute device and releases its resources.
    - `aclrtMalloc` and `aclrtFree` allocate and release the source, primary output, and backup output buffers.
    - `aclrtCreateStream` and `aclrtDestroyStream` create and destroy the stream.
- Graph capture and task listing
    - `aclmdlRICaptureBegin` and `aclmdlRICaptureEnd` start and end task capture to obtain a model running instance.
    - `aclrtMemcpyAsync` records copy tasks from the source buffer to the primary or backup output.
    - `aclmdlRIGetTasks` queries the task count with a null `tasks` pointer, then fetches the task handles for the entire model running instance into an array with enough capacity.
- Execution and data verification
    - `aclrtMemset` fills the source buffer and clears the outputs before each execution.
    - `aclmdlRIExecuteAsync` and `aclrtSynchronizeStream` execute the graph and wait for completion.
    - `aclrtMemcpy` copies the outputs back to the host for verification.
    - `aclmdlRIDestroy` destroys the model running instance before the buffers it references are released.

## Sample Output

A successful run produces output similar to the following. The exact task counts may vary by environment.

```text
[INFO]  Primary-only graph task count = 1
[INFO]  Backup-enabled graph task count = 2
[INFO]  Primary-only graph verified 4096 bytes per buffer (primary=0x5A, backup=0x00)
[INFO]  Backup-enabled graph verified 4096 bytes per buffer (primary=0x5A, backup=0x5A)
[INFO]  Graph task inspection and output verification passed
```
