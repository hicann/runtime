# 8. Notify管理

本章节描述 CANN Runtime 的 Notify 管理接口，用于 Notify 的创建、记录、等待/重置及跨进程共享。

- [`aclError aclrtCreateNotify(aclrtNotify *notify, uint64_t flag)`](#aclrtCreateNotify)：创建Notify。
- [`aclError aclrtDestroyNotify(aclrtNotify notify)`](#aclrtDestroyNotify)：销毁Notify。
- [`aclError aclrtRecordNotify(aclrtNotify notify, aclrtStream stream)`](#aclrtRecordNotify)：在指定Stream上记录一个Notify。异步接口。
- [`aclError aclrtWaitAndResetNotify(aclrtNotify notify, aclrtStream stream, uint32_t timeout)`](#aclrtWaitAndResetNotify)：阻塞指定Stream的运行，直到指定的Notify完成，再复位Notify。异步接口。
- [`aclError aclrtGetNotifyId(aclrtNotify notify, uint32_t *notifyId)`](#aclrtGetNotifyId)：获取指定Notify的ID。
- [`aclError aclrtNotifyBatchReset(aclrtNotify *notifies, size_t num)`](#aclrtNotifyBatchReset)：批量复位Notify。
- [`aclError aclrtNotifyGetExportKey(aclrtNotify notify, char *key, size_t len, uint64_t flags)`](#aclrtNotifyGetExportKey)：将本进程中的指定Notify设置为IPC（Inter-Process Communication） Notify，并返回key（即Notify共享名称），用于在多Device上不同进程间实现任务同步。
- [`aclError aclrtNotifySetImportPid(aclrtNotify notify, int32_t *pid, size_t num)`](#aclrtNotifySetImportPid)：设置共享Notify的进程白名单。
- [`aclError aclrtNotifySetImportPidInterServer(aclrtNotify notify, aclrtServerPid *serverPids, size_t num)`](#aclrtNotifySetImportPidInterServer)：设置共享Notify的进程白名单。
- [`aclError aclrtNotifyImportByKey(aclrtNotify *notify, const char *key, uint64_t flags)`](#aclrtNotifyImportByKey)：在本进程中获取key的信息，并返回本进程可以使用的Notify指针。

<a class="method_anchor" id="aclrtCreateNotify"></a>

## aclrtCreateNotify

```c
aclError aclrtCreateNotify(aclrtNotify *notify, uint64_t flag)
```

### 产品支持情况

<!-- npu="960" id84433 -->
- Ascend 960DT系列产品：支持
<!-- end id84433 -->
<!-- npu="950" id2549 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2549 -->
<!-- npu="A3" id2550 -->
- Atlas A3系列产品：支持
<!-- end id2550 -->
<!-- npu="910b" id2551 -->
- Atlas A2系列产品：支持
<!-- end id2551 -->
<!-- npu="310b" id2552 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2552 -->
<!-- npu="310p" id2553 -->
- Atlas推理系列产品：支持
<!-- end id2553 -->
<!-- npu="910" id2554 -->
- Atlas训练系列产品：支持
<!-- end id2554 -->
<!-- npu="IPV350" id2555 -->
- IPV350：不支持
<!-- end id2555 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id1 -->

### 功能说明

创建Notify。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输出 | Notify的指针。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| flag | 输入 | Notify指针的flag。<br>当前支持将flag设置为如下宏：<br><br>  - ACL_NOTIFY_DEFAULT：使能该bit表示创建的Notify默认在Host上调用。<br><br><br>  - ACL_NOTIFY_DEVICE_USE_ONLY：使能该bit表示创建的Notify仅在Device上调用。<br><br><br>宏的定义如下：<br>#define ACL_NOTIFY_DEFAULT 0x00000000U<br>#define ACL_NOTIFY_DEVICE_USE_ONLY 0x00000001U |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id11 -->
不同型号的硬件支持的Notify数量不同。
<!-- npu="960" id84444 -->
- 对于Ascend 960DT系列产品，单个Device支持的Notify最大数为77824。
<!-- end id84444 -->
<!-- npu="950" id1 -->
- 对于Ascend 950PR&950DT系列产品，单个Device支持的Notify最大数为65535。
<!-- end id1 -->
<!-- npu="A3,910b" id2 -->
- 对于Atlas A3系列产品、Atlas A2系列产品，单个Device支持的Notify最大数为8192。
<!-- end id2 -->
<!-- npu="310b" id3 -->
- 对于Atlas 200I/500 A2推理产品，单个Device支持的Notify最大数为2048。
<!-- end id3 -->
<!-- npu="910,310p" id4 -->
- 对于Atlas推理系列产品、Atlas训练系列产品，单个Device支持的Notify最大数为1024。
<!-- end id4 -->
<!-- npu="5162A" id8 -->
- 对于Hisilicon5162A，flag仅支持ACL\_NOTIFY\_DEFAULT。
<!-- end id8 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id12 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDestroyNotify"></a>

## aclrtDestroyNotify

```c
aclError aclrtDestroyNotify(aclrtNotify notify)
```

### 产品支持情况

<!-- npu="960" id84434 -->
- Ascend 960DT系列产品：支持
<!-- end id84434 -->
<!-- npu="950" id1660 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1660 -->
<!-- npu="A3" id1661 -->
- Atlas A3系列产品：支持
<!-- end id1661 -->
<!-- npu="910b" id1662 -->
- Atlas A2系列产品：支持
<!-- end id1662 -->
<!-- npu="310b" id1663 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1663 -->
<!-- npu="310p" id1664 -->
- Atlas推理系列产品：支持
<!-- end id1664 -->
<!-- npu="910" id1665 -->
- Atlas训练系列产品：支持
<!-- end id1665 -->
<!-- npu="IPV350" id1666 -->
- IPV350：不支持
<!-- end id1666 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id2 -->

### 功能说明

销毁Notify。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 待销毁的Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtRecordNotify"></a>

## aclrtRecordNotify

```c
aclError aclrtRecordNotify(aclrtNotify notify, aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84435 -->
- Ascend 960DT系列产品：支持
<!-- end id84435 -->
<!-- npu="950" id2577 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2577 -->
<!-- npu="A3" id2578 -->
- Atlas A3系列产品：支持
<!-- end id2578 -->
<!-- npu="910b" id2579 -->
- Atlas A2系列产品：支持
<!-- end id2579 -->
<!-- npu="310b" id2580 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2580 -->
<!-- npu="310p" id2581 -->
- Atlas推理系列产品：支持
<!-- end id2581 -->
<!-- npu="910" id2582 -->
- Atlas训练系列产品：支持
<!-- end id2582 -->
<!-- npu="IPV350" id2583 -->
- IPV350：不支持
<!-- end id2583 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id3 -->

### 功能说明

在指定Stream上记录一个Notify。异步接口。

aclrtRecordNotify接口与aclrtWaitAndResetNotify接口配合使用时，主要用于多Stream之间同步等待的场景。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 待记录的Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| stream | 输入 | 指定Stream。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。<br>多Stream同步等待场景下，例如，Stream2等Stream1的场景，此处配置为Stream1。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtWaitAndResetNotify"></a>

## aclrtWaitAndResetNotify

```c
aclError aclrtWaitAndResetNotify(aclrtNotify notify, aclrtStream stream, uint32_t timeout)
```

### 产品支持情况

<!-- npu="960" id84436 -->
- Ascend 960DT系列产品：支持
<!-- end id84436 -->
<!-- npu="950" id1002 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1002 -->
<!-- npu="A3" id1003 -->
- Atlas A3系列产品：支持
<!-- end id1003 -->
<!-- npu="910b" id1004 -->
- Atlas A2系列产品：支持
<!-- end id1004 -->
<!-- npu="310b" id1005 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1005 -->
<!-- npu="310p" id1006 -->
- Atlas推理系列产品：支持
<!-- end id1006 -->
<!-- npu="910" id1007 -->
- Atlas训练系列产品：支持
<!-- end id1007 -->
<!-- npu="IPV350" id1008 -->
- IPV350：不支持
<!-- end id1008 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id4 -->

### 功能说明

阻塞指定Stream的运行，直到指定的Notify完成，再复位Notify。异步接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 需等待的Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| stream | 输入 | 指定Stream。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。<br>多Stream同步等待场景下，例如，Stream2等Stream1的场景，此处配置为Stream2。 |
| timeout | 输入 | 等待的超时时间。<br>取值说明如下：<br><br>  - 0：表示永久等待；<br>  - >0：配置具体的超时时间，单位是毫秒。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetNotifyId"></a>

## aclrtGetNotifyId

```c
aclError aclrtGetNotifyId(aclrtNotify notify, uint32_t *notifyId)
```

### 产品支持情况

<!-- npu="960" id84437 -->
- Ascend 960DT系列产品：支持
<!-- end id84437 -->
<!-- npu="950" id3501 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3501 -->
<!-- npu="A3" id3502 -->
- Atlas A3系列产品：支持
<!-- end id3502 -->
<!-- npu="910b" id3503 -->
- Atlas A2系列产品：支持
<!-- end id3503 -->
<!-- npu="310b" id3504 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3504 -->
<!-- npu="310p" id3505 -->
- Atlas推理系列产品：支持
<!-- end id3505 -->
<!-- npu="910" id3506 -->
- Atlas训练系列产品：支持
<!-- end id3506 -->
<!-- npu="IPV350" id3507 -->
- IPV350：不支持
<!-- end id3507 -->
<!-- npu="5162A" id5005 -->
- Hisilicon5162A：支持
<!-- end id5005 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id5 -->

### 功能说明

获取指定Notify的ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 指定要查询的Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| notifyId | 输出 | Notify ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNotifyBatchReset"></a>

## aclrtNotifyBatchReset

```c
aclError aclrtNotifyBatchReset(aclrtNotify *notifies, size_t num)
```

### 产品支持情况

<!-- npu="960" id84438 -->
- Ascend 960DT系列产品：支持
<!-- end id84438 -->
<!-- npu="950" id442 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id442 -->
<!-- npu="A3" id443 -->
- Atlas A3系列产品：支持
<!-- end id443 -->
<!-- npu="910b" id444 -->
- Atlas A2系列产品：支持
<!-- end id444 -->
<!-- npu="310b" id445 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id445 -->
<!-- npu="310p" id446 -->
- Atlas推理系列产品：不支持
<!-- end id446 -->
<!-- npu="910" id447 -->
- Atlas训练系列产品：不支持
<!-- end id447 -->
<!-- npu="IPV350" id448 -->
- IPV350：不支持
<!-- end id448 -->
<!-- npu="5162A" id5006 -->
- Hisilicon5162A：不支持
<!-- end id5006 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id6 -->

### 功能说明

批量复位Notify。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notifies | 输入 | Notify数组。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| num | 输入 | Notify数组的长度。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="910b,910,310p" id9 -->
### 约束说明

昇腾虚拟化实例场景不支持该操作。
<!-- end id9 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNotifyGetExportKey"></a>

## aclrtNotifyGetExportKey

```c
aclError aclrtNotifyGetExportKey(aclrtNotify notify, char *key, size_t len, uint64_t flags)
```

### 产品支持情况

<!-- npu="960" id84439 -->
- Ascend 960DT系列产品：不支持
<!-- end id84439 -->
<!-- npu="950" id3165 -->
- Ascend 950PR系列产品：支持
- Ascend 950DT系列产品：不支持
<!-- end id3165 -->
<!-- npu="A3" id3166 -->
- Atlas A3系列产品：支持
<!-- end id3166 -->
<!-- npu="910b" id3167 -->
- Atlas A2系列产品：支持
<!-- end id3167 -->
<!-- npu="310b" id3168 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3168 -->
<!-- npu="310p" id3169 -->
- Atlas推理系列产品：支持
<!-- end id3169 -->
<!-- npu="910" id3170 -->
- Atlas训练系列产品：支持
<!-- end id3170 -->
<!-- npu="IPV350" id3171 -->
- IPV350：不支持
<!-- end id3171 -->
<!-- npu="5162A" id5007 -->
- Hisilicon5162A：不支持
<!-- end id5007 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id7 -->

### 功能说明

将本进程中的指定Notify设置为IPC（Inter-Process Communication） Notify，并返回key（即Notify共享名称），用于在多Device上不同进程间实现任务同步。

**本接口需与以下其它关键接口配合使用**，以便实现多Device上不同进程间的任务同步，此处以Device 0上的A进程、Device 1上的B进程为例，说明两个进程间的任务同步接口调用流程:

1. 在A进程中：
    1. 调用[aclrtCreateNotify](#aclrtCreateNotify)接口创建Notify。
    2. 调用[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口导出key（即Notify共享名称）。

        调用[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口时，可指定是否启用进程白名单校验，若启用，则需单独调用[aclrtNotifySetImportPid](#aclrtNotifySetImportPid)接口将B进程的进程ID设置为白名单；反之，则无需调用[aclrtNotifySetImportPid](#aclrtNotifySetImportPid)接口。

    3. 调用[aclrtWaitAndResetNotify](#aclrtWaitAndResetNotify)接口下发等待任务。
    4. 调用[aclrtDestroyNotify](#aclrtDestroyNotify)接口销毁Notify。

        涉及IPC Notify的进程都需要释放Notify，所有涉及IPC Notify的进程都完成释放操作，Notify才真正释放。

2. 在B进程中：
    1. 调用[aclrtDeviceGetBareTgid](04_device_management.md#aclrtDeviceGetBareTgid)接口，获取B进程的进程ID。

        本接口内部在获取进程ID时已适配物理机、虚拟机场景，用户只需调用本接口获取进程ID，再配合其它接口使用，达到内存共享的目的。若用户不调用本接口、自行获取进程ID，可能会导致后续使用进程ID异常。

    2. 调用[aclrtNotifyImportByKey](#aclrtNotifyImportByKey)获取key的信息，并返回本进程可以使用的Notify指针。建议flag使用ACL\_RT\_NOTIFY\_IMPORT\_FLAG\_ENABLE\_PEER\_ACCESS开启两个Device之间的数据交互。

        调用[aclrtNotifyImportByKey](#aclrtNotifyImportByKey)接口前，需确保IPC Notify未提前释放。

    3. 调用[aclrtRecordNotify](#aclrtRecordNotify)接口下发Record任务。
    4. 调用[aclrtDestroyNotify](#aclrtDestroyNotify)接口销毁Notify。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 指定Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| key | 输出 | Notify共享名称。 |
| len | 输入 | Notify共享名称的长度，最小长度为65。 |
| flags | 输入 | 是否启用进程白名单校验。<br>取值为如下宏：<br><br>  - ACL_RT_NOTIFY_EXPORT_FLAG_DEFAULT：默认值，启用进程白名单校验。配置为该值时，需单独调用[aclrtNotifySetImportPid](#aclrtNotifySetImportPid)接口将使用Notify共享名称的进程ID设置为白名单。<br>  - ACL_RT_NOTIFY_EXPORT_FLAG_DISABLE_PID_VALIDATION：关闭进程白名单校验。配置为该值时，则无需调用[aclrtNotifySetImportPid](#aclrtNotifySetImportPid)接口。<br><br><br>宏的定义如下：<br>#define ACL_RT_NOTIFY_EXPORT_FLAG_DEFAULT  0x0UL<br>#define ACL_RT_NOTIFY_EXPORT_FLAG_DISABLE_PID_VALIDATION 0x02UL |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="950,910b,910,310p" id12 -->
### 约束说明

<!-- npu="950" id10 -->
- 对于Ascend 950PR系列产品，仅当Device之间采用PCIe互连时支持调用本接口。
<!-- end id10 -->
<!-- npu="910b,910,310p" id11 -->
- 昇腾虚拟化实例场景不支持该操作。
<!-- end id11 -->
<!-- end id12 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNotifySetImportPid"></a>

## aclrtNotifySetImportPid

```c
aclError aclrtNotifySetImportPid(aclrtNotify notify, int32_t *pid, size_t num)
```

### 产品支持情况

<!-- npu="960" id84440 -->
- Ascend 960DT系列产品：不支持
<!-- end id84440 -->
<!-- npu="950" id1807 -->
- Ascend 950PR系列产品：支持
- Ascend 950DT系列产品：不支持
<!-- end id1807 -->
<!-- npu="A3" id1808 -->
- Atlas A3系列产品：支持
<!-- end id1808 -->
<!-- npu="910b" id1809 -->
- Atlas A2系列产品：支持
<!-- end id1809 -->
<!-- npu="310b" id1810 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1810 -->
<!-- npu="310p" id1811 -->
- Atlas推理系列产品：支持
<!-- end id1811 -->
<!-- npu="910" id1812 -->
- Atlas训练系列产品：支持
<!-- end id1812 -->
<!-- npu="IPV350" id1813 -->
- IPV350：不支持
<!-- end id1813 -->
<!-- npu="5162A" id5008 -->
- Hisilicon5162A：不支持
<!-- end id5008 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id8 -->

### 功能说明

设置共享Notify的进程白名单。

本接口需与其它接口配合使用，以便实现多Device上不同进程间的任务同步，请参见[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口处的说明。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 指定Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。<br>与[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口中的Notify保持一致。 |
| pid | 输入 | 用于存放白名单进程ID的数组。<br>进程ID可调用[aclrtDeviceGetBareTgid](04_device_management.md#aclrtDeviceGetBareTgid)接口获取，Docker场景下获取到的是物理机上的进程ID，非Docker场景下获取到的是进程ID。 |
| num | 输入 | 白名单进程数量，与pid参数数组的大小保持一致。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="950,910b,910,310p" id14 -->
### 约束说明

<!-- npu="950" id5 -->
- 对于Ascend 950PR系列产品，仅当Device之间采用PCIe互连时支持调用本接口。
<!-- end id5 -->
<!-- npu="910b,910,310p" id13 -->
- 昇腾虚拟化实例场景不支持该操作。
<!-- end id13 -->
<!-- end id14 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNotifySetImportPidInterServer"></a>

## aclrtNotifySetImportPidInterServer

```c
aclError aclrtNotifySetImportPidInterServer(aclrtNotify notify, aclrtServerPid *serverPids, size_t num)
```

### 产品支持情况

<!-- npu="960" id84441 -->
- Ascend 960DT系列产品：不支持
<!-- end id84441 -->
<!-- npu="950" id3270 -->
- Ascend 950PR&950DT系列产品：不支持
<!-- end id3270 -->
<!-- npu="A3" id3271 -->
- Atlas A3系列产品：支持
<!-- end id3271 -->
<!-- npu="910b" id3272 -->
- Atlas A2系列产品：不支持
<!-- end id3272 -->
<!-- npu="310b" id3273 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3273 -->
<!-- npu="310p" id3274 -->
- Atlas推理系列产品：不支持
<!-- end id3274 -->
<!-- npu="910" id3275 -->
- Atlas训练系列产品：不支持
<!-- end id3275 -->
<!-- npu="IPV350" id3276 -->
- IPV350：不支持
<!-- end id3276 -->
<!-- npu="5162A" id5009 -->
- Hisilicon5162A：不支持
<!-- end id5009 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id9 -->

### 功能说明

设置共享Notify的进程白名单。

<!-- npu="A3" id6 -->
该接口仅针对Atlas A3系列产品中的超节点产品。
<!-- end id6 -->

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输入 | 指定Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。<br>必须先调用[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口获取指定Notify的共享名称，再作为入参传入。 |
| serverPids | 输入 | 白名单信息数组。类型定义请参见[aclrtServerPid](25-04_Structs.md#aclrtServerPid)。数组中的每个元素仅支持设置一个PID，因此serverPids[i].num值必须为1。 |
| num | 输入 | serverPids数组的大小。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNotifyImportByKey"></a>

## aclrtNotifyImportByKey

```c
aclError aclrtNotifyImportByKey(aclrtNotify *notify, const char *key, uint64_t flags)
```

### 产品支持情况

<!-- npu="960" id84442 -->
- Ascend 960DT系列产品：不支持
<!-- end id84442 -->
<!-- npu="950" id2101 -->
- Ascend 950PR系列产品：支持
- Ascend 950DT系列产品：不支持
<!-- end id2101 -->
<!-- npu="A3" id2102 -->
- Atlas A3系列产品：支持
<!-- end id2102 -->
<!-- npu="910b" id2103 -->
- Atlas A2系列产品：支持
<!-- end id2103 -->
<!-- npu="310b" id2104 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2104 -->
<!-- npu="310p" id2105 -->
- Atlas推理系列产品：支持
<!-- end id2105 -->
<!-- npu="910" id2106 -->
- Atlas训练系列产品：支持
<!-- end id2106 -->
<!-- npu="IPV350" id2107 -->
- IPV350：不支持
<!-- end id2107 -->
<!-- npu="5162A" id5010 -->
- Hisilicon5162A：不支持
<!-- end id5010 -->
<!-- @ref: runtime/res/docs/zh/api_ref/08_notify_management_res.md#id10 -->

### 功能说明

在本进程中获取key的信息，并返回本进程可以使用的Notify指针。

本接口需与其它接口配合使用，以便实现多Device上不同进程间的任务同步，请参见[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口处的说明。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| notify | 输出 | Notify指针。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| key | 输入 | Notify共享名称。<br>必须先调用[aclrtNotifyGetExportKey](#aclrtNotifyGetExportKey)接口获取指定Notify的共享名称，再作为入参传入。 |
| flags | 输入 | 是否开启两个Device之间的数据交互。<br>取值为如下宏：<br><br>  - ACL_RT_NOTIFY_IMPORT_FLAG_DEFAULT：默认值，关闭两个Device之间的数据交互。配置为该值时，需单独调用[aclrtDeviceEnablePeerAccess](04_device_management.md#aclrtDeviceEnablePeerAccess)接口开启两个Device之间的数据交互。<br>  - ACL_RT_NOTIFY_IMPORT_FLAG_ENABLE_PEER_ACCESS：开启两个Device之间的数据交互。配置为该值时，则无需调用[aclrtDeviceEnablePeerAccess](04_device_management.md#aclrtDeviceEnablePeerAccess)接口。<br><br><br>宏的定义如下：<br>#define ACL_RT_NOTIFY_IMPORT_FLAG_DEFAULT  0x0UL<br>#define ACL_RT_NOTIFY_IMPORT_FLAG_ENABLE_PEER_ACCESS 0x02UL |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="950,910b,910,310p" id16 -->
### 约束说明

<!-- npu="950" id7 -->
- 对于Ascend 950PR系列产品，仅当Device之间采用PCIe互连时支持调用本接口。
<!-- end id7 -->
<!-- npu="910b,910,310p" id15 -->
- 昇腾虚拟化实例场景不支持该操作。
<!-- end id15 -->
<!-- end id16 -->
