# 12_simt_sensor_calibration

## 描述

设备采集的一批传感器读数需要统一减去17以补偿读数偏差。本样例在单个Device上使用同一个SIMT（单指令多线程）核函数，以参数数组和连续Host参数缓冲区两种方式提交校准任务。两次任务都使用同一批1000条输入读数（1200到2199），分别写入独立的输出缓冲区。程序读回两份结果并逐项检查，每份结果都应为1183到2182。

## 产品支持情况

| 产品 | 是否支持 |
| --- | --- |
| Ascend 950PR/Ascend 950DT | √ |
| Atlas A3训练系列产品/Atlas A3推理系列产品 | × |
| Atlas A2训练系列产品/Atlas A2推理系列产品 | × |

## 编译运行

1. 使用Device 0为Ascend 950PR或Ascend 950DT的Linux环境，准备CMake 3.18或更高版本，并安装提供下文两个SIMT启动接口及Ascend C SIMT编译工具链的CANN Toolkit。
2. 加载CANN环境，切换到样例目录并运行。脚本会检测Device 0的型号，并定位Ascend C的CMake模块。

```bash
# 将install_root和git_clone_path替换为CANN安装根目录和Runtime仓库路径
source "${install_root}/cann/set_env.sh"
export ASCEND_INSTALL_PATH="${install_root}/cann"
cd "${git_clone_path}/example/2_advanced_features/kernel/12_simt_sensor_calibration"
bash run.sh
```

## CANN RUNTIME API

在该Sample中，涉及的关键功能点及其关键接口，如下所示：

- 初始化与去初始化
    - 调用`aclInit`进行初始化配置，调用`aclFinalize`实现去初始化。
- Device与Stream管理
    - 调用`aclrtSetDevice`指定Device 0，调用`aclrtResetDeviceForce`复位Device。
    - 调用`aclrtCreateStream`创建Stream，调用`aclrtSynchronizeStream`等待核函数执行，调用`aclrtDestroyStreamForce`销毁Stream。
- 内存管理
    - 调用`aclrtMalloc`申请Device输入和输出内存，调用`aclrtMemset`清零两个输出缓冲区，调用`aclrtFree`释放内存。
    - 调用`aclrtMemcpy`将原始读数复制到Device，并将两份校准结果复制回Host。
- 核函数加载与执行
    - 调用`aclrtBinaryLoadFromFile`加载核函数二进制，调用`aclrtBinaryGetFunction`获取函数句柄，调用`aclrtBinaryUnLoad`卸载二进制。
    - 调用`aclrtLaunchSIMTKernelWithArgsArray`提交校准任务，参数数组中的每个元素指向一个参数值在Host内存中的地址（仅支持Ascend 950PR/Ascend 950DT）。
    - 调用`aclrtLaunchSIMTKernelWithHostArgs`提交相同的校准任务，连续Host缓冲区按核函数参数顺序存放所有参数值（仅支持Ascend 950PR/Ascend 950DT）。

## 示例输出

两种方式的结果均通过校验且资源释放成功时，程序返回0并输出`Both SIMT launch methods verified 1000 calibrated readings.`。首次不匹配时，程序输出启动接口名、读数下标、实际值和预期值，并返回非零值。
