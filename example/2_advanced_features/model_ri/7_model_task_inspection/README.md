# 7_model_task_inspection

简体中文 | [English](./README_en.md)

## 描述

本样例演示如何在执行ACL Graph之前查看模型运行实例的完整任务清单，确认开启备份后确实录入了额外的复制任务。程序在单个Device上捕获两张图。第一张只复制到主结果区，第二张同时写入主结果区和备用结果区。源缓冲区的4096个字节均为`0x5A`。

程序先用`aclmdlRIGetTasks`查询任务数量，再按数量分配数组并读取任务句柄。只有两张图都返回完整清单，且带备份的图包含更多任务时，程序才执行两张图。每次执行前将两个结果区清零，执行后逐字节核对。两张图的主结果区都应为`0x5A`，备用结果区应分别保持`0x00`和变为`0x5A`。

## 产品支持情况

| 产品 | 是否支持 |
| --- | :---: |
| Atlas A2系列产品 | √ |
| Atlas A3系列产品 | √ |
| Ascend 950PR/Ascend 950DT | √ |

## 编译运行

运行前可用`npu-smi info`确认产品型号，程序使用当前可见的逻辑Device 0。将`/path/to/cann`替换为包含`set_env.sh`和`lib64/libacl_rt.so`的CANN安装目录，然后从仓库根目录执行以下命令。环境准备请参见[样例使用指导](../../../README.md)。

```bash
export ASCEND_INSTALL_PATH=/path/to/cann
bash example/2_advanced_features/model_ri/7_model_task_inspection/run.sh
```

如果ACL头文件位于CANN安装目录的`include`之外，可以用`ASCEND_CANN_INCLUDE_PATH`指定同时包含`acl/acl.h`和`acl/acl_rt.h`的目录。例如，使用仓库公开头文件时，应确认其与已安装的Runtime库版本匹配，再从仓库根目录运行以下命令。

```bash
ASCEND_CANN_INCLUDE_PATH="$PWD/include/external" \
    bash example/2_advanced_features/model_ri/7_model_task_inspection/run.sh
```

## CANN RUNTIME API

本样例使用以下CANN Runtime接口完成初始化、任务检查和结果校验。

- 初始化与资源管理
    - `aclInit`和`aclFinalize`进行初始化配置和去初始化。
    - `aclrtSetDevice`指定当前线程用于运算的Device。
    - `aclrtResetDeviceForce`强制复位当前运算的Device，释放Device上的资源。
    - `aclrtMalloc`和`aclrtFree`申请和释放源缓冲区、主结果区和备用结果区。
    - `aclrtCreateStream`和`aclrtDestroyStream`创建和销毁Stream。
- 图捕获与任务清单
    - `aclmdlRICaptureBegin`和`aclmdlRICaptureEnd`开始和结束任务捕获，得到模型运行实例。
    - `aclrtMemcpyAsync`录入从源缓冲区到主结果区或备用结果区的复制任务。
    - `aclmdlRIGetTasks`先通过空的`tasks`指针查询任务数量，再用足够容量的数组获取整个模型运行实例的任务句柄。
- 执行与数据校验
    - `aclrtMemset`填充源缓冲区，并在每次执行前将结果区清零。
    - `aclmdlRIExecuteAsync`和`aclrtSynchronizeStream`执行图并等待完成。
    - `aclrtMemcpy`将结果复制回Host以校验数据。
    - `aclmdlRIDestroy`销毁模型运行实例，随后释放其引用的缓冲区。

## 示例输出

样例运行成功后输出如下结果，任务数量可能随运行环境变化。

```text
[INFO]  Primary-only graph task count = 1
[INFO]  Backup-enabled graph task count = 2
[INFO]  Primary-only graph verified 4096 bytes per buffer (primary=0x5A, backup=0x00)
[INFO]  Backup-enabled graph verified 4096 bytes per buffer (primary=0x5A, backup=0x5A)
[INFO]  Graph task inspection and output verification passed
```
