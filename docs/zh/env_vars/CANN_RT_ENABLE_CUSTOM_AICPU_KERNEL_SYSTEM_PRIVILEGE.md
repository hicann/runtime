# CANN\_RT\_ENABLE\_CUSTOM\_AICPU\_KERNEL\_SYSTEM\_PRIVILEGE

## 功能描述

控制是否开启自定义AI CPU算子的系统权限。

取值为：

- 0：关闭，不开启自定义AI CPU算子的系统权限。
- 1：开启，满足使用约束时，自定义AI CPU算子可使用系统权限运行。
- 其他值：与配置为0时相同。

该环境变量默认关闭。未配置或配置为空时，与配置为0时相同。

## 配置示例

```bash
export CANN_RT_ENABLE_CUSTOM_AICPU_KERNEL_SYSTEM_PRIVILEGE=1
```

## 使用约束

- 该环境变量在Runtime初始化时读取。调用任意Runtime接口前需完成配置，Runtime初始化后修改不会动态更新已读取的配置。
- 使用本功能前，必须关闭AI CPU算子验签功能。

    AI CPU算子包会在业务启动时加载至Device，加载过程中驱动默认会执行安全验签，以确保包的可信性。但用户自行编译生成的AI CPU算子包不包含签名头，因此需要手工关闭驱动的验签机制，才可以正常加载。

    参考如下命令，使用root用户在物理机上执行，以Device 0为例：

    ```bash
    npu-smi set -t custom-op-secverify-enable -i 0 -d 1    # 开启验签配置
    npu-smi set -t custom-op-secverify-mode -i 0 -d 0      # 关闭自定义验签
    ```

    >**说明：**
    >
    >- 关闭驱动安全验签机制存在一定的安全风险，需要用户自行确保自定义AI CPU算子的安全可靠，防止恶意攻击行为。
    >- 更多命令可参考Ascend HDK配套版本的《[npu-smi 命令参考](https://support.huawei.com/enterprise/zh/ascend-computing/ascend-hdk-pid-252764743?category=reference-guides&subcategory=command-reference)》中“AI CPU算子验签”相关章节。

- 开启该环境变量后，若日志提示底层驱动不支持自定义AI CPU算子系统权限配置功能，需要升级至支持该功能的驱动包。

<!-- npu="960,950" id1 -->
## 支持的型号

<!-- npu="960" id3 -->
Ascend 960DT系列产品
<!-- end id3 -->

<!-- npu="950" id2 -->
Ascend 950PR&950DT系列产品
<!-- end id2 -->
<!-- end id1 -->
