# 12_simt_sensor_calibration

## Description

A batch of sensor readings needs an offset of -17 to correct a measurement bias. This sample submits the calibration task on one Device using the same SIMT (Single Instruction Multiple Thread) kernel with two argument formats, an argument array and a contiguous Host argument buffer. Both launches use the same 1,000 input readings (1200 through 2199) and write to separate output buffers. The program reads back and verifies every element in both results, which should each range from 1183 through 2182.

## Product Support

| Product | Supported |
| --- | --- |
| Ascend 950PR/Ascend 950DT | √ |
| Atlas A3 training series/Atlas A3 inference series | × |
| Atlas A2 training series/Atlas A2 inference series | × |

## Compile and Run

1. Use a Linux environment with an Ascend 950PR or Ascend 950DT as Device 0. Use CMake 3.18 or later and install a CANN Toolkit that provides both SIMT launch APIs listed below and the Ascend C SIMT toolchain.
2. Load the CANN environment, change to the sample directory, and run the script. The script detects the model of Device 0 and locates the Ascend C CMake modules.

```bash
# Replace install_root and git_clone_path with the CANN install root and the Runtime repository path
source "${install_root}/cann/set_env.sh"
export ASCEND_INSTALL_PATH="${install_root}/cann"
cd "${git_clone_path}/example/2_advanced_features/kernel/12_simt_sensor_calibration"
bash run.sh
```

## CANN RUNTIME API

The key capabilities and APIs used in this sample are listed below.

- Initialization and deinitialization
    - Use `aclInit` to initialize and `aclFinalize` to deinitialize.
- Device and Stream management
    - Use `aclrtSetDevice` to select Device 0 and `aclrtResetDeviceForce` to reset it.
    - Use `aclrtCreateStream` to create a Stream, `aclrtSynchronizeStream` to wait for kernel execution, and `aclrtDestroyStreamForce` to destroy the Stream.
- Memory management
    - Use `aclrtMalloc` to allocate Device input and output memory, `aclrtMemset` to clear the two output buffers, and `aclrtFree` to release the memory.
    - Use `aclrtMemcpy` to copy the raw readings to the Device and both calibration results back to the Host.
- Kernel loading and execution
    - Use `aclrtBinaryLoadFromFile` to load the kernel binary, `aclrtBinaryGetFunction` to obtain the function handle, and `aclrtBinaryUnLoad` to unload the binary.
    - Use `aclrtLaunchSIMTKernelWithArgsArray` to submit a calibration task. Each array element points to a parameter value in Host memory (Ascend 950PR/Ascend 950DT only).
    - Use `aclrtLaunchSIMTKernelWithHostArgs` to submit the same calibration task. The contiguous Host buffer stores all parameter values in kernel signature order (Ascend 950PR/Ascend 950DT only).

## Sample Output

When both results pass verification and resource cleanup succeeds, the program returns 0 and prints `Both SIMT launch methods verified 1000 calibrated readings.`. On the first mismatch, it prints the launch API name, reading index, actual value, and expected value, and returns a nonzero status.
