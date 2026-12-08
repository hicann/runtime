# 1_registered_batch_add

## 描述

连续处理多批数据时，Host可预先注册输入和输出缓冲区，供同一Device直接读写。本样例在一条Stream上执行两批输入不同的向量加法。每批同步后，Host通过原始地址逐项校验16,384个FP16结果。两批结束后，程序取消注册并释放缓冲区。

## 产品支持情况

| 产品 | 是否支持 |
| --- | --- |
| Atlas A2系列产品 | √ |
| Atlas A3系列产品 | √ |
| Ascend 950PR/Ascend 950DT | √ |

## 编译运行

1. 安装CANN和Ascend C编译工具，按[样例使用指导](../../../README.md#运行样例)配置`ASCEND_INSTALL_PATH`。
2. 在本目录执行`bash run.sh`。脚本自动识别设备型号并编译[共享向量加法核函数](../../../kernel_func/add_custom.cpp)。程序使用逻辑设备0。

## CANN RUNTIME API

在该Sample中，涉及的关键功能点及其关键接口，如下所示：

- 初始化与Device管理
    - `aclInit`、`aclFinalize`：进行初始化配置和去初始化。
    - `aclrtSetDevice`：指定当前线程用于运算的Device。
    - `aclrtResetDevice`：复位当前运算的Device，释放Device上的资源。
- Host内存注册与释放
    - `aclrtMallocHost`、`aclrtFreeHost`：申请和释放Host锁页缓冲区。
    - [`aclrtHostRegister`](../../../../docs/zh/api_ref/11-02_host_memory_management.md#aclrtHostRegister)：一次注册并取得Device映射地址，供两批核函数调用复用。
    - `aclrtHostUnregister`：两批计算结束后取消注册。
- Kernel执行与结果校验
    - `aclrtBinaryLoadFromFile`、`aclrtBinaryGetFunction`、`aclrtBinaryUnLoad`：加载二进制、取得向量加法函数并卸载二进制。
    - `aclrtLaunchKernelWithHostArgs`：将映射地址作为核函数参数下发计算任务。
    - `aclrtCreateStream`、`aclrtSynchronizeStream`、`aclrtDestroyStream`：创建Stream、等待每批计算完成并销毁Stream。
    - `aclFloatToFloat16`：生成FP16输入和预期结果。

## 示例输出

程序打印两批数据的校验结果。接口调用、结果校验或资源清理失败时，程序返回非零退出码。

以下输出来自Atlas A2（910B4）上的CANN 9.3.0实测。程序退出码为`0`。

```text
[INFO]  Batch 1: verified 16384 FP16 results (1.0 + 2.0 = 3.0).
[INFO]  Batch 2: verified 16384 FP16 results (2.0 + 3.0 = 5.0).
[INFO]  Both batches verified. Host buffers unregistered and released.
```
