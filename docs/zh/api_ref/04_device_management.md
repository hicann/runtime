# 4. Device管理

本章节描述 CANN Runtime 的设备管理接口，用于设备的设置、重置、查询、同步、任务执行暂停与恢复及 P2P 访问等操作。

- [`aclError aclrtSetDevice(int32_t deviceId)`](#aclrtSetDevice)：指定当前线程中用于运算的Device。在不同线程中支持调用aclrtSetDevice接口指定同一个Device用于运算。
- [`aclError aclrtResetDevice(int32_t deviceId)`](#aclrtResetDevice)：复位当前运算的Device，释放Device上的资源。
- [`aclError aclrtResetDeviceForce(int32_t deviceId)`](#aclrtResetDeviceForce)：复位当前运算的Device，释放Device上的资源。
- [`aclError aclrtGetDevice(int32_t *deviceId)`](#aclrtGetDevice)：获取当前正在使用的Device的ID。
- [`aclError aclrtGetRunMode(aclrtRunMode *runMode)`](#aclrtGetRunMode)：获取当前AI软件栈的运行模式。
- [`aclError aclrtSetTsDevice(aclrtTsId tsId)`](#aclrtSetTsDevice)：设置本次计算需要使用的Task Schedule。
- [`aclError aclrtGetDeviceCount(uint32_t *count)`](#aclrtGetDeviceCount)：获取可用Device的数量。
- [`aclError aclrtGetDeviceUtilizationRate(int32_t deviceId, aclrtUtilizationInfo *utilizationInfo)`](#aclrtGetDeviceUtilizationRate)：查询Device上Cube、Vector、AI CPU等的利用率。
- [`aclError aclrtQueryDeviceStatus(int32_t deviceId, aclrtDeviceStatus *deviceStatus)`](#aclrtQueryDeviceStatus)：查询Device状态是正常可用、还是异常不可用。
- [`const char *aclrtGetSocName()`](#aclrtGetSocName)：查询当前运行环境的AI处理器版本。
- [`const char *aclrtGetSocSeries()`](#aclrtGetSocSeries)：查询当前运行环境中的AI处理器所属产品系列。
- [`aclError aclrtSetDeviceSatMode(aclrtFloatOverflowMode mode)`](#aclrtSetDeviceSatMode)：设置当前Device的浮点计算结果输出模式。
- [`aclError aclrtGetDeviceSatMode(aclrtFloatOverflowMode *mode)`](#aclrtGetDeviceSatMode)：查询当前Device的浮点计算结果输出模式。
- [`aclError aclrtDeviceCanAccessPeer(int32_t *canAccessPeer, int32_t deviceId, int32_t peerDeviceId)`](#aclrtDeviceCanAccessPeer)：查询Device之间是否支持数据交互。
- [`aclError aclrtDeviceEnablePeerAccess(int32_t peerDeviceId, uint32_t flags)`](#aclrtDeviceEnablePeerAccess)：开启当前Device与指定Device之间的数据交互。开启数据交互是Device级的。
- [`aclError aclrtDeviceDisablePeerAccess(int32_t peerDeviceId)`](#aclrtDeviceDisablePeerAccess)：关闭当前Device与指定Device之间的数据交互功能。关闭数据交互功能是Device级的。
- [`aclError aclrtDevicePeerAccessStatus(int32_t deviceId, int32_t peerDeviceId, int32_t *status)`](#aclrtDevicePeerAccessStatus)：查询两个Device之间的数据交互状态。
- [`aclError aclrtGetOverflowStatus(void *outputAddr, size_t outputSize, aclrtStream stream)`](#aclrtGetOverflowStatus)：获取当前Device下所有Stream上任务的溢出状态，并将状态值拷贝到用户申请的Device内存中。异步接口。
- [`aclError aclrtResetOverflowStatus(aclrtStream stream)`](#aclrtResetOverflowStatus)：清除当前Device下所有Stream上任务的溢出状态。异步接口。
- [`aclError aclrtGetFloatOverflowStatus(void *outputAddr, uint64_t outputSize, aclrtStream stream)`](#aclrtGetFloatOverflowStatus)：获取当前Device下浮点运算的溢出状态，并将状态值写入用户申请的Device内存中。异步接口。
- [`aclError aclrtResetFloatOverflowStatus(aclrtStream stream)`](#aclrtResetFloatOverflowStatus)：清除当前Device下浮点运算的溢出状态。异步接口。
- [`aclError aclrtNpuGetFloatOverFlowStatus(void *outputAddr, uint64_t outputSize, uint32_t checkMode, aclrtStream stream)`](#aclrtNpuGetFloatOverFlowStatus)：下发获取浮点运算溢出状态的任务，并将状态值写入用户申请的Device内存中。异步接口。
- [`aclError aclrtNpuClearFloatOverFlowStatus(uint32_t checkMode, aclrtStream stream)`](#aclrtNpuClearFloatOverFlowStatus)：下发清除浮点运算溢出状态的任务。异步接口。
- [`aclError aclrtSynchronizeDevice(void)`](#aclrtSynchronizeDevice)：阻塞当前线程，直到与当前线程绑定的Context所对应的Device完成运算。
- [`aclError aclrtSynchronizeDeviceWithTimeout(int32_t timeout)`](#aclrtSynchronizeDeviceWithTimeout)：阻塞当前线程，直到与当前线程绑定的Context所对应的Device完成运算。
- [`aclError aclrtGetDeviceInfo(uint32_t deviceId, aclrtDevAttr attr, int64_t *value)`](#aclrtGetDeviceInfo)：获取指定Device的信息。
- [`aclError aclrtDeviceGetStreamPriorityRange(int32_t *leastPriority, int32_t *greatestPriority)`](#aclrtDeviceGetStreamPriorityRange)：查询硬件支持的Stream最低、最高优先级。
- [`aclError aclrtGetDeviceCapability(int32_t deviceId, aclrtDevFeatureType devFeatureType, int32_t *value)`](#aclrtGetDeviceCapability)：查询支持的特性信息。
- [`aclError aclrtGetDevicesTopo(uint32_t deviceId, uint32_t otherDeviceId, uint64_t *value)`](#aclrtGetDevicesTopo)：获取两个Device之间的网络拓扑关系。
- [`aclError aclrtRegDeviceStateCallback(const char *regName, aclrtDeviceStateCallback callback, void *args)`](#aclrtRegDeviceStateCallback)：注册Device状态回调函数，不支持重复注册。
- [`aclError aclrtGetLogicDevIdByUserDevId(const int32_t userDevid, int32_t *const logicDevId)`](#aclrtGetLogicDevIdByUserDevId)：根据用户设备ID获取对应的逻辑设备ID。
- [`aclError aclrtGetUserDevIdByLogicDevId(const int32_t logicDevId, int32_t *const userDevid)`](#aclrtGetUserDevIdByLogicDevId)：根据逻辑设备ID获取对应的用户设备ID。
- [`aclError aclrtGetLogicDevIdByPhyDevId(const int32_t phyDevId, int32_t *const logicDevId)`](#aclrtGetLogicDevIdByPhyDevId)：根据物理设备ID获取对应的逻辑设备ID。
- [`aclError aclrtGetPhyDevIdByLogicDevId(const int32_t logicDevId, int32_t *const phyDevId)`](#aclrtGetPhyDevIdByLogicDevId)：根据逻辑设备ID获取对应的物理设备ID。
- [`aclError aclrtGetUserDevIdByPhyDevId(const int32_t phyDevId, int32_t *const userDevId)`](#aclrtGetUserDevIdByPhyDevId)：根据物理设备ID获取对应的用户设备ID。
- [`aclError aclrtGetPhyDevIdByUserDevId(const int32_t userDevId, int32_t *const phyDevId)`](#aclrtGetPhyDevIdByUserDevId)：根据用户设备ID获取对应的物理设备ID。
- [`aclError aclrtDeviceGetUuid(int32_t deviceId, aclrtUuid *uuid)`](#aclrtDeviceGetUuid)：获取Device的唯一标识UUID（Universally Unique Identifier）。
- [`aclError aclrtDeviceGetPCIBusId(int32_t deviceId, char *pciBusId, int32_t len)`](#aclrtDeviceGetPCIBusId)：根据Device ID获取对应设备的PCI Bus ID字符串。
- [`aclError aclrtDeviceGetByPCIBusId(const char *pciBusId, int32_t *deviceId)`](#aclrtDeviceGetByPCIBusId)：根据PCI Bus ID字符串获取对应的Device ID。
- [`aclError aclrtDeviceGetBareTgid(int32_t *pid)`](#aclrtDeviceGetBareTgid)：获取当前进程的进程ID。
- [`aclError aclrtDeviceGetHostAtomicCapabilities(uint32_t* capabilities, const aclrtAtomicOperation* operations, const uint32_t count, int32_t deviceId)`](#aclrtDeviceGetHostAtomicCapabilities)：查询指定Device与Host之间支持的原子操作详情。
- [`aclError aclrtDeviceGetP2PAtomicCapabilities(uint32_t* capabilities, const aclrtAtomicOperation* operations, const uint32_t count, int32_t srcDeviceId, int32_t dstDeviceId)`](#aclrtDeviceGetP2PAtomicCapabilities)：查询一个AI Server内两个Device之间支持的原子操作详情。AI Server通常是多个Device组成的服务器形态的统称。
- [`aclError aclrtDeviceSetLimit(aclrtDeviceLimit limit, size_t value)`](#aclrtDeviceSetLimit)：设置当前进程的Device资源限制，例如SIMT算子栈空间大小、SIMT Printf维测空间大小等。
- [`aclError aclrtDeviceGetLimit(aclrtDeviceLimit limit, size_t *value)`](#aclrtDeviceGetLimit)：获取当前进程的Device资源限制。
- [`aclError aclrtDeviceL2CacheFlush(void* rsv)`](#aclrtDeviceL2CacheFlush)：清空当前Device的L2 Cache。
- [`aclError aclrtDeviceSetSuspendConfig(int32_t deviceId, const aclrtDeviceSuspendConfig *config)`](#aclrtDeviceSetSuspendConfig)：设置当前进程中指定Device的任务执行暂停、恢复配置。
- [`aclError aclrtDeviceGetSuspendConfig(int32_t deviceId, aclrtDeviceSuspendConfig *config)`](#aclrtDeviceGetSuspendConfig)：获取当前进程中指定Device的任务执行暂停、恢复配置。
- [`aclError aclrtDeviceSuspendExecution(int32_t deviceId, uint32_t flag)`](#aclrtDeviceSuspendExecution)：暂停当前进程中指定Device的任务执行。
- [`aclError aclrtDeviceResumeExecution(int32_t deviceId, uint32_t flag)`](#aclrtDeviceResumeExecution)：恢复当前进程中指定Device的任务执行。
- [`aclError aclrtSetDeviceFlags(uint32_t flags)`](#aclrtSetDeviceFlags)：设置当前Context的同步等待方式。
- [`aclError aclrtGetDeviceFlags(uint32_t *flags)`](#aclrtGetDeviceFlags)：获取当前Context中配置的同步等待方式。

<a class="method_anchor" id="aclrtSetDevice"></a>

## aclrtSetDevice

```c
aclError aclrtSetDevice(int32_t deviceId)
```

### 产品支持情况

<!-- npu="960" id84327 -->
- Ascend 960DT系列产品：支持
<!-- end id84327 -->
<!-- npu="950" id295 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id295 -->
<!-- npu="A3" id296 -->
- Atlas A3系列产品：支持
<!-- end id296 -->
<!-- npu="910b" id297 -->
- Atlas A2系列产品：支持
<!-- end id297 -->
<!-- npu="310b" id298 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id298 -->
<!-- npu="310p" id299 -->
- Atlas推理系列产品：支持
<!-- end id299 -->
<!-- npu="910" id300 -->
- Atlas训练系列产品：支持
<!-- end id300 -->
<!-- npu="IPV350" id301 -->
- IPV350：支持
<!-- end id301 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id1 -->

### 功能说明

指定当前线程中用于运算的Device。在不同线程中支持调用aclrtSetDevice接口指定同一个Device用于运算。

<!-- npu="960,950,A3,910b,910,310p,310b" id1 -->
多Device场景下，可在进程中通过aclrtSetDevice接口切换到其他Device。
<!-- end id1 -->

调用本接口会隐式创建默认Context，该默认Context中包含一个默认Stream。在同一个进程的多个线程中，如果调用aclrtSetDevice接口并指定相同的Device用于计算，那么这些线程将共享同一个默认Context。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

<!-- npu="IPV350" id2 -->
对于IPV350，不支持默认Context和默认Stream。
<!-- end id2 -->

调用aclrtSetDevice接口指定运算的Device后，若不使用Device上的资源时，可调用[aclrtResetDevice](#aclrtResetDevice)或[aclrtResetDeviceForce](#aclrtResetDeviceForce)接口及时释放本进程使用的Device资源（若不调用Reset接口，进程退出时也会释放本进程使用的Device资源）：

- 若调用[aclrtResetDevice](#aclrtResetDevice)接口释放Device资源：

  aclrtResetDevice接口内部涉及引用计数的实现，建议aclrtResetDevice接口与[aclrtSetDevice](#aclrtSetDevice)接口配对使用，aclrtSetDevice接口每被调用一次，则引用计数加一，aclrtResetDevice接口每被调用一次，则该引用计数减一，当引用计数减到0时，才会真正释放Device上的资源。

- 若调用[aclrtResetDeviceForce](#aclrtResetDeviceForce)接口释放Device资源：

  aclrtResetDeviceForce接口可与aclrtSetDevice接口配对使用，也可不与aclrtSetDevice接口配对使用，若不配对使用，一个进程中，针对同一个Device，调用一次或多次aclrtSetDevice接口后，仅需调用一次aclrtResetDeviceForce接口可释放Device上的资源。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtResetDevice"></a>

## aclrtResetDevice

```c
aclError aclrtResetDevice(int32_t deviceId)
```

### 产品支持情况

<!-- npu="960" id84328 -->
- Ascend 960DT系列产品：支持
<!-- end id84328 -->
<!-- npu="950" id288 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id288 -->
<!-- npu="A3" id289 -->
- Atlas A3系列产品：支持
<!-- end id289 -->
<!-- npu="910b" id290 -->
- Atlas A2系列产品：支持
<!-- end id290 -->
<!-- npu="310b" id291 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id291 -->
<!-- npu="310p" id292 -->
- Atlas推理系列产品：支持
<!-- end id292 -->
<!-- npu="910" id293 -->
- Atlas训练系列产品：支持
<!-- end id293 -->
<!-- npu="IPV350" id294 -->
- IPV350：支持
<!-- end id294 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id2 -->

### 功能说明

复位当前运算的Device，释放Device上的资源。释放的资源包括默认Context、默认Stream以及默认Context下创建的所有Stream。若默认Context或默认Stream下的任务还未完成，系统会等待任务完成后再释放。

aclrtResetDevice接口内部涉及引用计数的实现，建议aclrtResetDevice接口与[aclrtSetDevice](#aclrtSetDevice)接口配对使用，aclrtSetDevice接口每被调用一次，则引用计数加一，aclrtResetDevice接口每被调用一次，则该引用计数减一，当引用计数减到0时，才会真正释放Device上的资源。

如果多次调用aclrtSetDevice接口而不调用aclrtResetDevice接口释放本线程使用的Device资源，进程退出时也会释放本进程使用的Device资源。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

<!-- npu="IPV350" id3 -->
对于IPV350，不支持默认Context和默认Stream。
<!-- end id3 -->

若要复位的Device上存在显式创建的Context、Stream、Event，在复位前，建议遵循如下接口调用顺序，否则可能会导致业务异常。

**接口调用顺序**：调用[aclrtDestroyEvent](07_event_management.md#aclrtDestroyEvent)接口释放Event/调用[aclrtDestroyStream](06_stream_management.md#aclrtDestroyStream)接口释放显式创建的Stream**--\>**调用[aclrtDestroyContext](05_context_management.md#aclrtDestroyContext)释放显式创建的Context**--\>**调用aclrtResetDevice接口

<br>
<br>
<br>

<a class="method_anchor" id="aclrtResetDeviceForce"></a>

## aclrtResetDeviceForce

```c
aclError aclrtResetDeviceForce(int32_t deviceId)
```

### 产品支持情况

<!-- npu="960" id84329 -->
- Ascend 960DT系列产品：支持
<!-- end id84329 -->
<!-- npu="950" id1849 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1849 -->
<!-- npu="A3" id1850 -->
- Atlas A3系列产品：支持
<!-- end id1850 -->
<!-- npu="910b" id1851 -->
- Atlas A2系列产品：支持
<!-- end id1851 -->
<!-- npu="310b" id1852 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1852 -->
<!-- npu="310p" id1853 -->
- Atlas推理系列产品：支持
<!-- end id1853 -->
<!-- npu="910" id1854 -->
- Atlas训练系列产品：支持
<!-- end id1854 -->
<!-- npu="IPV350" id1855 -->
- IPV350：支持
<!-- end id1855 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id3 -->

### 功能说明

复位当前运算的Device，释放Device上的资源。释放的资源包括默认Context、默认Stream以及默认Context下创建的所有Stream。若默认Context或默认Stream下的任务还未完成，系统会等待任务完成后再释放。

aclrtResetDeviceForce接口可与aclrtSetDevice接口配对使用，也可不与aclrtSetDevice接口配对使用，若不配对使用，一个进程中，针对同一个Device，调用一次或多次aclrtSetDevice接口后，仅需调用一次aclrtResetDeviceForce接口可释放Device上的资源。

```text
// 与aclrtSetDevice接口配对使用：
aclrtSetDevice(1) -> aclrtResetDeviceForce(1) -> aclrtSetDevice(1) -> aclrtResetDeviceForce(1)

// 与aclrtSetDevice接口不配对使用：
aclrtSetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDeviceForce(1)
```

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

<!-- npu="IPV350" id4 -->
- 对于IPV350，不支持默认Context和默认Stream。
<!-- end id4 -->

- 多线程场景下，针对同一个Device，如果每个线程中都调用[aclrtSetDevice](#aclrtSetDevice)接口、aclrtResetDeviceForce接口，如下所示，线程2中的aclrtResetDeviceForce接口会返回报错，因为线程1中aclrtResetDeviceForce接口已经释放了Device 1的资源：

    ```text
    时间线 ----------------------------------------------------------------------------->
    线程1：aclrtSetDevice(1)           aclrtResetDeviceForce(1)
    线程2：aclrtSetDevice(1)                                   aclrtResetDeviceForce(1)
    ```

    多线程场景下，正确方式是在线程执行的最后，调用一次aclrtResetDeviceForce释放Device资源，如下所示：

    ```text
    时间线 ----------------------------------------------------------------------------->
    线程1：aclrtSetDevice(1)
    线程2：aclrtSetDevice(1)                                   aclrtResetDeviceForce(1)
    ```

- [aclrtResetDevice](#aclrtResetDevice)接口与aclrtResetDeviceForce接口可以混用，但混用时，若两个Reset接口的调用次数、调用顺序不对，接口会返回报错。

    ```text
    # 混用时的正确方式：
    # 两个Reset接口都分别与Set接口配对使用，且aclrtResetDeviceForce接口在aclrtResetDevice接口之后
    aclrtSetDevice(1) -> aclrtResetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDeviceForce(1)
    aclrtSetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDevice(1) -> aclrtResetDeviceForce(1)

    # 混用时的错误方式：
    # aclrtResetDevice接口内部涉及引用计数的实现，当aclrtResetDevice接口每被调用一次，则该引用计数减1，当引用计数减到0时，会真正释放Device上的资源，此时再调用aclrtResetDevice或aclrtResetDeviceForce接口都会报错
    aclrtSetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDevice(1)-->aclrtResetDevice(1)-->aclrtResetDeviceForce(1)
    aclrtSetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDevice(1)-->aclrtResetDeviceForce(1)-->aclrtResetDeviceForce(1)
    # aclrtResetDeviceForce接口在aclrtResetDevice接口之后，否则接口返回报错
    aclrtSetDevice(1) -> aclrtSetDevice(1) -> aclrtResetDeviceForce(1)-->aclrtResetDevice(1)
    ```

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDevice"></a>

## aclrtGetDevice

```c
aclError aclrtGetDevice(int32_t *deviceId)
```

### 产品支持情况

<!-- npu="960" id84330 -->
- Ascend 960DT系列产品：支持
<!-- end id84330 -->
<!-- npu="950" id3242 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3242 -->
<!-- npu="A3" id3243 -->
- Atlas A3系列产品：支持
<!-- end id3243 -->
<!-- npu="910b" id3244 -->
- Atlas A2系列产品：支持
<!-- end id3244 -->
<!-- npu="310b" id3245 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3245 -->
<!-- npu="310p" id3246 -->
- Atlas推理系列产品：支持
<!-- end id3246 -->
<!-- npu="910" id3247 -->
- Atlas训练系列产品：支持
<!-- end id3247 -->
<!-- npu="IPV350" id3248 -->
- IPV350：支持
<!-- end id3248 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id4 -->

### 功能说明

获取当前正在使用的Device的ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输出 | Device ID的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

如果没有提前指定计算设备（例如调用[aclrtSetDevice](#aclrtSetDevice)接口），则调用aclrtGetDevice接口时，返回错误。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetRunMode"></a>

## aclrtGetRunMode

```c
aclError aclrtGetRunMode(aclrtRunMode *runMode)
```

### 产品支持情况

<!-- npu="960" id84331 -->
- Ascend 960DT系列产品：支持
<!-- end id84331 -->
<!-- npu="950" id596 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id596 -->
<!-- npu="A3" id597 -->
- Atlas A3系列产品：支持
<!-- end id597 -->
<!-- npu="910b" id598 -->
- Atlas A2系列产品：支持
<!-- end id598 -->
<!-- npu="310b" id599 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id599 -->
<!-- npu="310p" id600 -->
- Atlas推理系列产品：支持
<!-- end id600 -->
<!-- npu="910" id601 -->
- Atlas训练系列产品：支持
<!-- end id601 -->
<!-- npu="IPV350" id602 -->
- IPV350：支持
<!-- end id602 -->
<!-- npu="5162A" id5005 -->
- Hisilicon5162A：不支持
<!-- end id5005 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id5 -->

### 功能说明

获取当前AI软件栈的运行模式。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| runMode | 输出 | 运行模式的指针。类型定义请参见[aclrtRunMode](25-02_Enumerations.md#aclrtRunMode)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSetTsDevice"></a>

## aclrtSetTsDevice

```c
aclError aclrtSetTsDevice(aclrtTsId tsId)
```

### 产品支持情况

<!-- npu="960" id84332 -->
- Ascend 960DT系列产品：支持
<!-- end id84332 -->
<!-- npu="950" id3046 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3046 -->
<!-- npu="A3" id3047 -->
- Atlas A3系列产品：支持
<!-- end id3047 -->
<!-- npu="910b" id3048 -->
- Atlas A2系列产品：支持
<!-- end id3048 -->
<!-- npu="310b" id3049 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3049 -->
<!-- npu="310p" id3050 -->
- Atlas推理系列产品：支持
<!-- end id3050 -->
<!-- npu="910" id3051 -->
- Atlas训练系列产品：支持
<!-- end id3051 -->
<!-- npu="IPV350" id3052 -->
- IPV350：不支持
<!-- end id3052 -->
<!-- npu="5162A" id5006 -->
- Hisilicon5162A：不支持
<!-- end id5006 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id6 -->

### 功能说明

设置本次计算需要使用的Task Schedule。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| tsId | 输入 | 指定本次计算需要使用的Task Schedule。如果AI处理器中只有AI CORE Task Schedule，没有VECTOR Core Task Schedule，则设置该参数无效，默认使用AI CORE Task Schedule。 |

aclrtTsId的定义如下：

```c
typedef enum aclrtTsId {
    ACL_TS_ID_AICORE  = 0,  // 使用AI CORE Task Schedule
    ACL_TS_ID_AIVECTOR = 1, // 使用VECTOR Core Task Schedule
    ACL_TS_ID_RESERVED = 2,
} aclrtTsId;
```

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceCount"></a>

## aclrtGetDeviceCount

```c
aclError aclrtGetDeviceCount(uint32_t *count)
```

### 产品支持情况

<!-- npu="960" id84333 -->
- Ascend 960DT系列产品：支持
<!-- end id84333 -->
<!-- npu="950" id1653 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1653 -->
<!-- npu="A3" id1654 -->
- Atlas A3系列产品：支持
<!-- end id1654 -->
<!-- npu="910b" id1655 -->
- Atlas A2系列产品：支持
<!-- end id1655 -->
<!-- npu="310b" id1656 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1656 -->
<!-- npu="310p" id1657 -->
- Atlas推理系列产品：支持
<!-- end id1657 -->
<!-- npu="910" id1658 -->
- Atlas训练系列产品：支持
<!-- end id1658 -->
<!-- npu="IPV350" id1659 -->
- IPV350：支持
<!-- end id1659 -->
<!-- npu="5162A" id5007 -->
- Hisilicon5162A：不支持
<!-- end id5007 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id7 -->

### 功能说明

获取可用Device的数量。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| count | 输出 | Device数量的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceUtilizationRate"></a>

## aclrtGetDeviceUtilizationRate

```c
aclError aclrtGetDeviceUtilizationRate(int32_t deviceId, aclrtUtilizationInfo *utilizationInfo)
```

### 产品支持情况

<!-- npu="960" id84334 -->
- Ascend 960DT系列产品：支持
<!-- end id84334 -->
<!-- npu="950" id393 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id393 -->
<!-- npu="A3" id394 -->
- Atlas A3系列产品：支持
<!-- end id394 -->
<!-- npu="910b" id395 -->
- Atlas A2系列产品：支持
<!-- end id395 -->
<!-- npu="310b" id396 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id396 -->
<!-- npu="310p" id397 -->
- Atlas推理系列产品：支持
<!-- end id397 -->
<!-- npu="910" id398 -->
- Atlas训练系列产品：支持
<!-- end id398 -->
<!-- npu="IPV350" id399 -->
- IPV350：不支持
<!-- end id399 -->
<!-- npu="5162A" id5008 -->
- Hisilicon5162A：支持
<!-- end id5008 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id8 -->

### 功能说明

查询Device上Cube、Vector、AI CPU等的利用率。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| utilizationInfo | 输出 | 利用率信息结构体指针。类型定义请参见[aclrtUtilizationInfo](25-04_Structs.md#aclrtUtilizationInfo)。其中 `utilizationExtend` 为保留参数，必须设置为 NULL。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- `utilizationInfo->utilizationExtend` 为保留参数，必须为 NULL；传入非 NULL 指针时返回 `ACL_ERROR_INVALID_PARAM`。
- 当使用本接口查询Vector利用率时，如果查询结果为-1，则表示Vector不存在。
- 当前版本不支持查询Device内存利用率，若通过本接口查询内存利用率，返回的利用率为-1。
- 开启Profiling功能时，不支持调用本接口查询利用率，接口返回值无实际意义。
<!-- npu="910b,910,310p" id5 -->
- 昇腾虚拟化实例场景下，不支持调用本接口查询利用率，接口返回值无实际意义。
<!-- end id5 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtQueryDeviceStatus"></a>

## aclrtQueryDeviceStatus

```c
aclError aclrtQueryDeviceStatus(int32_t deviceId, aclrtDeviceStatus *deviceStatus)
```

### 产品支持情况

<!-- npu="960" id84335 -->
- Ascend 960DT系列产品：支持
<!-- end id84335 -->
<!-- npu="950" id1737 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1737 -->
<!-- npu="A3" id1738 -->
- Atlas A3系列产品：支持
<!-- end id1738 -->
<!-- npu="910b" id1739 -->
- Atlas A2系列产品：支持
<!-- end id1739 -->
<!-- npu="310b" id1740 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1740 -->
<!-- npu="310p" id1741 -->
- Atlas推理系列产品：支持
<!-- end id1741 -->
<!-- npu="910" id1742 -->
- Atlas训练系列产品：支持
<!-- end id1742 -->
<!-- npu="IPV350" id1743 -->
- IPV350：不支持
<!-- end id1743 -->
<!-- npu="5162A" id5009 -->
- Hisilicon5162A：不支持
<!-- end id5009 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id9 -->

### 功能说明

查询Device状态是正常可用、还是异常不可用。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| deviceStatus | 输出 | Device状态。类型定义请参见[aclrtDeviceStatus](25-02_Enumerations.md#aclrtDeviceStatus)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetSocName"></a>

## aclrtGetSocName

```c
const char *aclrtGetSocName()
```

### 产品支持情况

<!-- npu="960" id84336 -->
- Ascend 960DT系列产品：支持
<!-- end id84336 -->
<!-- npu="950" id2640 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2640 -->
<!-- npu="A3" id2641 -->
- Atlas A3系列产品：支持
<!-- end id2641 -->
<!-- npu="910b" id2642 -->
- Atlas A2系列产品：支持
<!-- end id2642 -->
<!-- npu="310b" id2643 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2643 -->
<!-- npu="310p" id2644 -->
- Atlas推理系列产品：支持
<!-- end id2644 -->
<!-- npu="910" id2645 -->
- Atlas训练系列产品：支持
<!-- end id2645 -->
<!-- npu="IPV350" id2646 -->
- IPV350：不支持
<!-- end id2646 -->
<!-- npu="5162A" id5010 -->
- Hisilicon5162A：支持
<!-- end id5010 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id10 -->

### 功能说明

查询当前运行环境的AI处理器版本。

### 参数说明

无

### 返回值说明

返回AI处理器版本字符串的指针。

如果通过该接口获取芯片版本失败，则返回空指针；如果运行环境上Device数量大于1，则固定返回Device 0的AI处理器版本名称。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetSocSeries"></a>

## aclrtGetSocSeries

```c
const char *aclrtGetSocSeries()
```

### 产品支持情况

<!-- npu="960" id84337 -->
- Ascend 960DT系列产品：支持
<!-- end id84337 -->
<!-- npu="950" id4129 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id4129 -->
<!-- npu="A3" id4130 -->
- Atlas A3系列产品：支持
<!-- end id4130 -->
<!-- npu="910b" id4131 -->
- Atlas A2系列产品：支持
<!-- end id4131 -->
<!-- npu="310b" id4132 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id4132 -->
<!-- npu="310p" id4133 -->
- Atlas推理系列产品：支持
<!-- end id4133 -->
<!-- npu="910" id4134 -->
- Atlas训练系列产品：支持
<!-- end id4134 -->
<!-- npu="IPV350" id4135 -->
- IPV350：不支持
<!-- end id4135 -->
<!-- npu="5162A" id4136 -->
- Hisilicon5162A：不支持
<!-- end id4136 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id50 -->

### 功能说明

查询当前运行环境中的AI处理器所属产品系列。

### 参数说明

无

### 返回值说明

返回AI处理器所属产品系列字符串的指针。

如果通过该接口获取产品系列失败或查询结果为空字符串，则返回空指针；

首次成功结果按进程缓存，后续调用返回相同的系列名，不随Device或Context切换重新查询。查询失败或查询结果为空不写入缓存，后续调用可以重试。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSetDeviceSatMode"></a>

## aclrtSetDeviceSatMode

```c
aclError aclrtSetDeviceSatMode(aclrtFloatOverflowMode mode)
```

### 产品支持情况

<!-- npu="960" id84338 -->
- Ascend 960DT系列产品：支持
<!-- end id84338 -->
<!-- npu="950" id3004 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3004 -->
<!-- npu="A3" id3005 -->
- Atlas A3系列产品：支持
<!-- end id3005 -->
<!-- npu="910b" id3006 -->
- Atlas A2系列产品：支持
<!-- end id3006 -->
<!-- npu="310b" id3007 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3007 -->
<!-- npu="310p" id3008 -->
- Atlas推理系列产品：支持
<!-- end id3008 -->
<!-- npu="910" id3009 -->
- Atlas训练系列产品：支持
<!-- end id3009 -->
<!-- npu="IPV350" id3010 -->
- IPV350：不支持
<!-- end id3010 -->
<!-- npu="5162A" id5011 -->
- Hisilicon5162A：不支持
<!-- end id5011 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id11 -->

### 功能说明

设置当前Device的浮点计算结果输出模式。

调用该接口成功后，后续在该Device上新创建的Stream按设置的模式生效，对之前已创建的Stream不生效。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| mode | 输入 | 设置浮点计算结果输出模式。类型定义请参见[aclrtFloatOverflowMode](25-02_Enumerations.md#aclrtFloatOverflowMode)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceSatMode"></a>

## aclrtGetDeviceSatMode

```c
aclError aclrtGetDeviceSatMode(aclrtFloatOverflowMode *mode)
```

### 产品支持情况

<!-- npu="960" id84339 -->
- Ascend 960DT系列产品：支持
<!-- end id84339 -->
<!-- npu="950" id1051 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1051 -->
<!-- npu="A3" id1052 -->
- Atlas A3系列产品：支持
<!-- end id1052 -->
<!-- npu="910b" id1053 -->
- Atlas A2系列产品：支持
<!-- end id1053 -->
<!-- npu="310b" id1054 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1054 -->
<!-- npu="310p" id1055 -->
- Atlas推理系列产品：支持
<!-- end id1055 -->
<!-- npu="910" id1056 -->
- Atlas训练系列产品：支持
<!-- end id1056 -->
<!-- npu="IPV350" id1057 -->
- IPV350：不支持
<!-- end id1057 -->
<!-- npu="5162A" id5012 -->
- Hisilicon5162A：不支持
<!-- end id5012 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id12 -->

### 功能说明

查询当前Device的浮点计算结果输出模式。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| mode | 输出 | 获取浮点计算结果输出模式。类型定义请参见[aclrtFloatOverflowMode](25-02_Enumerations.md#aclrtFloatOverflowMode)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceCanAccessPeer"></a>

## aclrtDeviceCanAccessPeer

```c
aclError aclrtDeviceCanAccessPeer(int32_t *canAccessPeer, int32_t deviceId, int32_t peerDeviceId)
```

### 产品支持情况

<!-- npu="960" id84340 -->
- Ascend 960DT系列产品：支持
<!-- end id84340 -->
<!-- npu="950" id2493 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2493 -->
<!-- npu="A3" id2494 -->
- Atlas A3系列产品：支持
<!-- end id2494 -->
<!-- npu="910b" id2495 -->
- Atlas A2系列产品：支持
<!-- end id2495 -->
<!-- npu="310b" id2496 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2496 -->
<!-- npu="310p" id2497 -->
- Atlas推理系列产品：支持
<!-- end id2497 -->
<!-- npu="910" id2498 -->
- Atlas训练系列产品：支持
<!-- end id2498 -->
<!-- npu="IPV350" id2499 -->
- IPV350：不支持
<!-- end id2499 -->
<!-- npu="5162A" id5013 -->
- Hisilicon5162A：不支持
<!-- end id5013 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id13 -->

### 功能说明

查询Device之间是否支持数据交互。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| canAccessPeer | 输出 | 是否支持数据交互，1表示支持，0表示不支持。 |
| deviceId | 输入 | 指定Device的ID，不能与peerDeviceId参数值相同。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| peerDeviceId | 输入 | 指定Device的ID，不能与deviceId参数值相同。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 仅支持物理机和容器场景；
- 仅支持同一个PCIe Switch内Device之间的数据交互。AI Server场景下，虽然是跨PCIe Switch，但也支持Device之间的数据交互。
- 仅支持同一个物理机或容器内的Device之间的数据交互操作。
- 仅支持同一个进程内、线程间的Device之间的数据交互，不支持不同进程间Device之间的数据交互。
<!-- npu="310p" id6 -->
- Atlas推理系列产品，Control CPU开放形态下，应用程序运行在Device的Control CPU上时，该接口不支持Device之间的数据交互。
<!-- end id6 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceEnablePeerAccess"></a>

## aclrtDeviceEnablePeerAccess

```c
aclError aclrtDeviceEnablePeerAccess(int32_t peerDeviceId, uint32_t flags)
```

### 产品支持情况

<!-- npu="960" id84341 -->
- Ascend 960DT系列产品：支持
<!-- end id84341 -->
<!-- npu="950" id2269 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2269 -->
<!-- npu="A3" id2270 -->
- Atlas A3系列产品：支持
<!-- end id2270 -->
<!-- npu="910b" id2271 -->
- Atlas A2系列产品：支持
<!-- end id2271 -->
<!-- npu="310b" id2272 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2272 -->
<!-- npu="310p" id2273 -->
- Atlas推理系列产品：支持
<!-- end id2273 -->
<!-- npu="910" id2274 -->
- Atlas训练系列产品：支持
<!-- end id2274 -->
<!-- npu="IPV350" id2275 -->
- IPV350：不支持
<!-- end id2275 -->
<!-- npu="5162A" id5014 -->
- Hisilicon5162A：不支持
<!-- end id5014 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id14 -->

### 功能说明

开启当前Device与指定Device之间的数据交互。开启数据交互是Device级的。

调用本接口开启Device之间的数据交互是单向的。例如，当前Device ID为0，调用aclrtDeviceEnablePeerAccess接口指定Device ID为1后，仅Device 0到Device 1方向的数据交互是可行的。若要启用Device 1到Device 0方向的数据交互，则需将当前Device切换至Device 1，并再次调用aclrtDeviceEnablePeerAccess接口指定Device ID 0，此时Device 1到Device 0方向的数据交互才能实现。

可提前调用[aclrtDeviceCanAccessPeer](#aclrtDeviceCanAccessPeer)接口查询当前Device与指定Device之间能否进行数据交互。开启Device间的数据交互功能后，若想关闭该功能，可调用[aclrtDeviceDisablePeerAccess](#aclrtDeviceDisablePeerAccess)接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| peerDeviceId | 输入 | 指定Device ID，该ID不能与当前Device的ID相同。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| flags | 输入 | 保留参数，当前必须设置为0。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="310p" id7 -->
### 约束说明

Atlas推理系列产品，Control CPU开放形态下，应用程序运行在Device的Control CPU上时，该接口不支持Device之间的数据交互。
<!-- end id7 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceDisablePeerAccess"></a>

## aclrtDeviceDisablePeerAccess

```c
aclError aclrtDeviceDisablePeerAccess(int32_t peerDeviceId)
```

### 产品支持情况

<!-- npu="960" id84342 -->
- Ascend 960DT系列产品：支持
<!-- end id84342 -->
<!-- npu="950" id2962 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2962 -->
<!-- npu="A3" id2963 -->
- Atlas A3系列产品：支持
<!-- end id2963 -->
<!-- npu="910b" id2964 -->
- Atlas A2系列产品：支持
<!-- end id2964 -->
<!-- npu="310b" id2965 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2965 -->
<!-- npu="310p" id2966 -->
- Atlas推理系列产品：支持
<!-- end id2966 -->
<!-- npu="910" id2967 -->
- Atlas训练系列产品：支持
<!-- end id2967 -->
<!-- npu="IPV350" id2968 -->
- IPV350：不支持
<!-- end id2968 -->
<!-- npu="5162A" id5015 -->
- Hisilicon5162A：不支持
<!-- end id5015 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id15 -->

### 功能说明

关闭当前Device与指定Device之间的数据交互功能。关闭数据交互功能是Device级的。

调用[aclrtDeviceEnablePeerAccess](#aclrtDeviceEnablePeerAccess)接口开启当前Device与指定Device之间的数据交互后，可调用aclrtDeviceDisablePeerAccess接口关闭数据交互功能。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| peerDeviceId | 输入 | Device ID，该ID不能与当前Device的ID相同。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="310p" id8 -->
### 约束说明

Atlas推理系列产品，Control CPU开放形态下，应用程序运行在Device的Control CPU上时，该接口不支持Device之间的数据交互。
<!-- end id8 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDevicePeerAccessStatus"></a>

## aclrtDevicePeerAccessStatus

```c
aclError aclrtDevicePeerAccessStatus(int32_t deviceId, int32_t peerDeviceId, int32_t *status)
```

### 产品支持情况

<!-- npu="960" id84343 -->
- Ascend 960DT系列产品：支持
<!-- end id84343 -->
<!-- npu="950" id2955 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2955 -->
<!-- npu="A3" id2956 -->
- Atlas A3系列产品：支持
<!-- end id2956 -->
<!-- npu="910b" id2957 -->
- Atlas A2系列产品：支持
<!-- end id2957 -->
<!-- npu="310b" id2958 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2958 -->
<!-- npu="310p" id2959 -->
- Atlas推理系列产品：支持
<!-- end id2959 -->
<!-- npu="910" id2960 -->
- Atlas训练系列产品：支持
<!-- end id2960 -->
<!-- npu="IPV350" id2961 -->
- IPV350：不支持
<!-- end id2961 -->
<!-- npu="5162A" id5016 -->
- Hisilicon5162A：不支持
<!-- end id5016 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id16 -->

### 功能说明

查询两个Device之间的数据交互状态。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | 指定Device的ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| peerDeviceId | 输入 | 指定Device的ID，取值为有效的物理设备ID。<br>用户可调用[aclrtGetPhyDevIdByUserDevId](#aclrtGetPhyDevIdByUserDevId)接口将该Device的用户设备ID转换为物理设备ID后传入。用户设备ID的取值范围为[0, (可用的Device数量-1)]，其中可用的Device数量可通过[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取。 |
| status | 输出 | 设备状态。0表示未开启数据交互；1表示已开启数据交互。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

该接口用于查询两个有效Device ID对应设备的数据交互状态。若传入的Device ID超出取值区间，接口查询结果为0或直接返回错误码。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetOverflowStatus"></a>

## aclrtGetOverflowStatus

```c
aclError aclrtGetOverflowStatus(void *outputAddr, size_t outputSize, aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84344 -->
- Ascend 960DT系列产品：支持
<!-- end id84344 -->
<!-- npu="950" id1135 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1135 -->
<!-- npu="A3" id1136 -->
- Atlas A3系列产品：支持
<!-- end id1136 -->
<!-- npu="910b" id1137 -->
- Atlas A2系列产品：支持
<!-- end id1137 -->
<!-- npu="310b" id1138 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1138 -->
<!-- npu="310p" id1139 -->
- Atlas推理系列产品：支持
<!-- end id1139 -->
<!-- npu="910" id1140 -->
- Atlas训练系列产品：支持
<!-- end id1140 -->
<!-- npu="IPV350" id1141 -->
- IPV350：不支持
<!-- end id1141 -->
<!-- npu="5162A" id5017 -->
- Hisilicon5162A：不支持
<!-- end id5017 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id17 -->

### 功能说明

获取当前Device下所有Stream上任务的溢出状态，并将状态值拷贝到用户申请的Device内存中。异步接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| outputAddr | 输入&输出 | 用户申请的Device内存，例如通过aclrtMalloc接口申请。 |
| outputSize | 输入 | 需申请的Device内存大小，单位Byte，固定大小为64Byte。 |
| stream | 输入 | 指定Stream，用于下发溢出状态查询任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="960,950,A3,910b" id9 -->
### 约束说明

对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，调用本接口查询出来的溢出状态是进程级别的。
<!-- end id9 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtResetOverflowStatus"></a>

## aclrtResetOverflowStatus

```c
aclError aclrtResetOverflowStatus(aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84345 -->
- Ascend 960DT系列产品：支持
<!-- end id84345 -->
<!-- npu="950" id2276 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2276 -->
<!-- npu="A3" id2277 -->
- Atlas A3系列产品：支持
<!-- end id2277 -->
<!-- npu="910b" id2278 -->
- Atlas A2系列产品：支持
<!-- end id2278 -->
<!-- npu="310b" id2279 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2279 -->
<!-- npu="310p" id2280 -->
- Atlas推理系列产品：支持
<!-- end id2280 -->
<!-- npu="910" id2281 -->
- Atlas训练系列产品：支持
<!-- end id2281 -->
<!-- npu="IPV350" id2282 -->
- IPV350：不支持
<!-- end id2282 -->
<!-- npu="5162A" id5018 -->
- Hisilicon5162A：不支持
<!-- end id5018 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id18 -->

### 功能说明

清除当前Device下所有Stream上任务的溢出状态。异步接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| stream | 输入 | 指定Stream，用于下发溢出状态复位任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="960,950,A3,910b" id10 -->
### 约束说明

对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，调用本接口清除的溢出状态是进程级别的。
<!-- end id10 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetFloatOverflowStatus"></a>

## aclrtGetFloatOverflowStatus

```c
aclError aclrtGetFloatOverflowStatus(void *outputAddr, uint64_t outputSize, aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84346 -->
- Ascend 960DT系列产品：支持
<!-- end id84346 -->
<!-- npu="950" id4101 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id4101 -->
<!-- npu="A3" id4102 -->
- Atlas A3系列产品：支持
<!-- end id4102 -->
<!-- npu="910b" id4103 -->
- Atlas A2系列产品：支持
<!-- end id4103 -->
<!-- npu="310b" id4104 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id4104 -->
<!-- npu="310p" id4105 -->
- Atlas推理系列产品：支持
<!-- end id4105 -->
<!-- npu="910" id4106 -->
- Atlas训练系列产品：支持
<!-- end id4106 -->
<!-- npu="IPV350" id4107 -->
- IPV350：不支持
<!-- end id4107 -->
<!-- npu="5162A" id5019 -->
- Hisilicon5162A：不支持
<!-- end id5019 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id41 -->

### 功能说明

获取当前Device下浮点运算的溢出状态，并将状态值写入用户申请的Device内存中。

本接口是异步接口，调用接口成功仅表示任务下发成功，不表示任务执行成功。调用本接口后，需调用同步等待接口（例如，[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream)）确保任务已执行完成。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| outputAddr | 输入&输出 | 作为输入时，outputAddr为一级地址，由用户传入用于保存溢出状态的Device内存地址，地址不能为空，且内存大小不能小于outputSize。<br>作为输出时，该内存中保存当前Device下浮点运算的溢出状态数据。 |
| outputSize | 输入 | outputAddr指向的Device内存大小，单位Byte，固定为64Byte。 |
| stream | 输入 | 指定Stream，用于下发溢出状态查询任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 不支持在Stream捕获阶段调用本接口。
- 本接口仅支持与[aclrtResetFloatOverflowStatus](#aclrtResetFloatOverflowStatus)接口配对使用。
<!-- npu="960,950,A3,910b" id15 -->
- 对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，调用本接口查询出来的溢出状态是进程级别的。
<!-- end id15 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtResetFloatOverflowStatus"></a>

## aclrtResetFloatOverflowStatus

```c
aclError aclrtResetFloatOverflowStatus(aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84347 -->
- Ascend 960DT系列产品：支持
<!-- end id84347 -->
<!-- npu="950" id4108 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id4108 -->
<!-- npu="A3" id4109 -->
- Atlas A3系列产品：支持
<!-- end id4109 -->
<!-- npu="910b" id4110 -->
- Atlas A2系列产品：支持
<!-- end id4110 -->
<!-- npu="310b" id4111 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id4111 -->
<!-- npu="310p" id4112 -->
- Atlas推理系列产品：支持
<!-- end id4112 -->
<!-- npu="910" id4113 -->
- Atlas训练系列产品：支持
<!-- end id4113 -->
<!-- npu="IPV350" id4114 -->
- IPV350：不支持
<!-- end id4114 -->
<!-- npu="5162A" id5020 -->
- Hisilicon5162A：不支持
<!-- end id5020 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id42 -->

### 功能说明

清除当前Device下浮点运算的溢出状态。

本接口是异步接口，调用接口成功仅表示任务下发成功，不表示任务执行成功。调用本接口后，需调用同步等待接口（例如，[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream)）确保任务已执行完成。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| stream | 输入 | 指定Stream，用于下发溢出状态清除任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 不支持在Stream捕获阶段调用本接口。
<!-- npu="960,950,A3,910b" id16 -->
- 对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，调用本接口清除的溢出状态是进程级别的。
<!-- end id16 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNpuGetFloatOverFlowStatus"></a>

## aclrtNpuGetFloatOverFlowStatus

```c
aclError aclrtNpuGetFloatOverFlowStatus(
    void *outputAddr, uint64_t outputSize, uint32_t checkMode, aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84348 -->
- Ascend 960DT系列产品：支持
<!-- end id84348 -->
<!-- npu="950" id4115 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id4115 -->
<!-- npu="A3" id4116 -->
- Atlas A3系列产品：支持
<!-- end id4116 -->
<!-- npu="910b" id4117 -->
- Atlas A2系列产品：支持
<!-- end id4117 -->
<!-- npu="310b" id4118 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4118 -->
<!-- npu="310p" id4119 -->
- Atlas推理系列产品：不支持
<!-- end id4119 -->
<!-- npu="910" id4120 -->
- Atlas训练系列产品：不支持
<!-- end id4120 -->
<!-- npu="IPV350" id4121 -->
- IPV350：不支持
<!-- end id4121 -->
<!-- npu="5162A" id5021 -->
- Hisilicon5162A：不支持
<!-- end id5021 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id43 -->

### 功能说明

获取当前Device下浮点运算的溢出状态，并将状态值写入用户申请的Device内存中。

本接口与[aclrtGetFloatOverflowStatus](#aclrtGetFloatOverflowStatus)接口的差别在于，outputAddr参数含义不同：aclrtGetFloatOverflowStatus的outputAddr为一级地址，直接指向实际输出内存；本接口的outputAddr为二级地址，其指向的Device内存中保存实际输出内存的地址。

本接口是异步接口，调用接口成功仅表示任务下发成功，不表示任务执行成功。调用本接口后，需调用同步等待接口（例如，[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream)）确保任务已执行完成。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| outputAddr | 输入&输出 | 作为输入时，outputAddr为二级地址，其指向的Device内存中需保存实际输出内存的地址，且实际输出内存大小不能小于outputSize。outputAddr不能为空。<br>作为输出时，实际输出内存中保存查询到的浮点运算溢出状态数据。 |
| outputSize | 输入 | 实际输出内存的大小，单位Byte，固定为64Byte。 |
| checkMode | 输入 | 预留参数，当前固定配置为0。 |
| stream | 输入 | 指定Stream，用于下发浮点运算溢出状态查询任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 不支持在Stream捕获阶段调用本接口。
- 本接口仅支持与[aclrtNpuClearFloatOverFlowStatus](#aclrtNpuClearFloatOverFlowStatus)接口配对使用。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtNpuClearFloatOverFlowStatus"></a>

## aclrtNpuClearFloatOverFlowStatus

```c
aclError aclrtNpuClearFloatOverFlowStatus(uint32_t checkMode, aclrtStream stream)
```

### 产品支持情况

<!-- npu="960" id84349 -->
- Ascend 960DT系列产品：支持
<!-- end id84349 -->
<!-- npu="950" id4122 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id4122 -->
<!-- npu="A3" id4123 -->
- Atlas A3系列产品：支持
<!-- end id4123 -->
<!-- npu="910b" id4124 -->
- Atlas A2系列产品：支持
<!-- end id4124 -->
<!-- npu="310b" id4125 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4125 -->
<!-- npu="310p" id4126 -->
- Atlas推理系列产品：不支持
<!-- end id4126 -->
<!-- npu="910" id4127 -->
- Atlas训练系列产品：不支持
<!-- end id4127 -->
<!-- npu="IPV350" id4128 -->
- IPV350：不支持
<!-- end id4128 -->
<!-- npu="5162A" id5022 -->
- Hisilicon5162A：不支持
<!-- end id5022 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id44 -->

### 功能说明

在指定Stream上下发清除浮点运算溢出状态的任务。

本接口是异步接口，调用接口成功仅表示任务下发成功，不表示任务执行成功。调用本接口后，需调用同步等待接口（例如，[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream)）确保任务已执行完成。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| checkMode | 输入 | 预留参数，当前固定配置为0。 |
| stream | 输入 | 指定Stream，用于下发浮点运算溢出状态清除任务。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

不支持在Stream捕获阶段调用本接口。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSynchronizeDevice"></a>

## aclrtSynchronizeDevice

```c
aclError aclrtSynchronizeDevice(void)
```

### 产品支持情况

<!-- npu="960" id84350 -->
- Ascend 960DT系列产品：支持
<!-- end id84350 -->
<!-- npu="950" id1268 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1268 -->
<!-- npu="A3" id1269 -->
- Atlas A3系列产品：支持
<!-- end id1269 -->
<!-- npu="910b" id1270 -->
- Atlas A2系列产品：支持
<!-- end id1270 -->
<!-- npu="310b" id1271 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1271 -->
<!-- npu="310p" id1272 -->
- Atlas推理系列产品：支持
<!-- end id1272 -->
<!-- npu="910" id1273 -->
- Atlas训练系列产品：支持
<!-- end id1273 -->
<!-- npu="IPV350" id1274 -->
- IPV350：不支持
<!-- end id1274 -->
<!-- npu="5162A" id5023 -->
- Hisilicon5162A：不支持
<!-- end id5023 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id19 -->

### 功能说明

阻塞当前线程，直到与当前线程绑定的Context所对应的Device完成运算。

### 参数说明

无

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSynchronizeDeviceWithTimeout"></a>

## aclrtSynchronizeDeviceWithTimeout

```c
aclError aclrtSynchronizeDeviceWithTimeout(int32_t timeout)
```

### 产品支持情况

<!-- npu="960" id84351 -->
- Ascend 960DT系列产品：支持
<!-- end id84351 -->
<!-- npu="950" id2367 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2367 -->
<!-- npu="A3" id2368 -->
- Atlas A3系列产品：支持
<!-- end id2368 -->
<!-- npu="910b" id2369 -->
- Atlas A2系列产品：支持
<!-- end id2369 -->
<!-- npu="310b" id2370 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2370 -->
<!-- npu="310p" id2371 -->
- Atlas推理系列产品：支持
<!-- end id2371 -->
<!-- npu="910" id2372 -->
- Atlas训练系列产品：支持
<!-- end id2372 -->
<!-- npu="IPV350" id2373 -->
- IPV350：不支持
<!-- end id2373 -->
<!-- npu="5162A" id5024 -->
- Hisilicon5162A：不支持
<!-- end id5024 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id20 -->

### 功能说明

阻塞当前线程，直到与当前线程绑定的Context所对应的Device完成运算。该接口是在[aclrtSynchronizeDevice](#aclrtSynchronizeDevice)接口基础上进行了增强，支持用户设置超时时间，当应用程序异常时可根据所设置的超时时间自行退出，超时退出时本接口返回ACL\_ERROR\_RT\_STREAM\_SYNC\_TIMEOUT。

多Device场景下，调用该接口等待的是当前Context对应的Device。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| timeout | 输入 | 接口的超时时间。<br>取值说明如下：<br><br>  - -1：表示永久等待，和接口[aclrtSynchronizeDevice](#aclrtSynchronizeDevice)功能一样；<br>  - >0：配置具体的超时时间，单位是毫秒。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceInfo"></a>

## aclrtGetDeviceInfo

```c
aclError aclrtGetDeviceInfo(uint32_t deviceId, aclrtDevAttr attr, int64_t *value)
```

### 产品支持情况

<!-- npu="960" id84352 -->
- Ascend 960DT系列产品：支持
<!-- end id84352 -->
<!-- npu="950" id3032 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3032 -->
<!-- npu="A3" id3033 -->
- Atlas A3系列产品：支持
<!-- end id3033 -->
<!-- npu="910b" id3034 -->
- Atlas A2系列产品：支持
<!-- end id3034 -->
<!-- npu="310b" id3035 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3035 -->
<!-- npu="310p" id3036 -->
- Atlas推理系列产品：支持
<!-- end id3036 -->
<!-- npu="910" id3037 -->
- Atlas训练系列产品：支持
<!-- end id3037 -->
<!-- npu="IPV350" id3038 -->
- IPV350：不支持
<!-- end id3038 -->
<!-- npu="5162A" id5025 -->
- Hisilicon5162A：不支持
<!-- end id5025 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id21 -->

### 功能说明

获取指定Device的信息。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)]。 |
| attr | 输入 | 属性。类型定义请参见[aclrtDevAttr](25-02_Enumerations.md#aclrtDevAttr)。 |
| value | 输出 | 属性值。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetStreamPriorityRange"></a>

## aclrtDeviceGetStreamPriorityRange

```c
aclError aclrtDeviceGetStreamPriorityRange(int32_t *leastPriority, int32_t *greatestPriority)
```

### 产品支持情况

<!-- npu="960" id84353 -->
- Ascend 960DT系列产品：支持
<!-- end id84353 -->
<!-- npu="950" id1989 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1989 -->
<!-- npu="A3" id1990 -->
- Atlas A3系列产品：支持
<!-- end id1990 -->
<!-- npu="910b" id1991 -->
- Atlas A2系列产品：支持
<!-- end id1991 -->
<!-- npu="310b" id1992 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1992 -->
<!-- npu="310p" id1993 -->
- Atlas推理系列产品：支持
<!-- end id1993 -->
<!-- npu="910" id1994 -->
- Atlas训练系列产品：支持
<!-- end id1994 -->
<!-- npu="IPV350" id1995 -->
- IPV350：不支持
<!-- end id1995 -->
<!-- npu="5162A" id5026 -->
- Hisilicon5162A：支持
<!-- end id5026 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id22 -->

### 功能说明

查询硬件支持的Stream最低、最高优先级。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| leastPriority | 输出 | 最低优先级。 |
| greatestPriority | 输出 | 最高优先级。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceCapability"></a>

## aclrtGetDeviceCapability

```c
aclError aclrtGetDeviceCapability(int32_t deviceId, aclrtDevFeatureType devFeatureType, int32_t *value)
```

### 产品支持情况

<!-- npu="960" id84354 -->
- Ascend 960DT系列产品：支持
<!-- end id84354 -->
<!-- npu="950" id1079 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1079 -->
<!-- npu="A3" id1080 -->
- Atlas A3系列产品：支持
<!-- end id1080 -->
<!-- npu="910b" id1081 -->
- Atlas A2系列产品：支持
<!-- end id1081 -->
<!-- npu="310b" id1082 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1082 -->
<!-- npu="310p" id1083 -->
- Atlas推理系列产品：支持
<!-- end id1083 -->
<!-- npu="910" id1084 -->
- Atlas训练系列产品：支持
<!-- end id1084 -->
<!-- npu="IPV350" id1085 -->
- IPV350：支持
<!-- end id1085 -->
<!-- npu="5162A" id5027 -->
- Hisilicon5162A：不支持
<!-- end id5027 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id23 -->

### 功能说明

查询支持的特性信息。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)]。 |
| devFeatureType | 输入 | 特性类型。类型定义请参见[aclrtDevFeatureType](25-02_Enumerations.md#aclrtDevFeatureType)。 |
| value | 输出 | 特性是否支持。<br><br>  - ACL_DEV_FEATURE_NOT_SUPPORT(0)：不支持<br>  - ACL_DEV_FEATURE_SUPPORT(1)：支持<br><br><br>相关宏定义如下：<br>#define ACL_DEV_FEATURE_SUPPORT  0x00000001<br>#define ACL_DEV_FEATURE_NOT_SUPPORT 0x00000000 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDevicesTopo"></a>

## aclrtGetDevicesTopo

```c
aclError aclrtGetDevicesTopo(uint32_t deviceId, uint32_t otherDeviceId, uint64_t *value)
```

### 产品支持情况

<!-- npu="960" id84355 -->
- Ascend 960DT系列产品：支持
<!-- end id84355 -->
<!-- npu="950" id813 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id813 -->
<!-- npu="A3" id814 -->
- Atlas A3系列产品：支持
<!-- end id814 -->
<!-- npu="910b" id815 -->
- Atlas A2系列产品：支持
<!-- end id815 -->
<!-- npu="310b" id816 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id816 -->
<!-- npu="310p" id817 -->
- Atlas推理系列产品：支持
<!-- end id817 -->
<!-- npu="910" id818 -->
- Atlas训练系列产品：支持
<!-- end id818 -->
<!-- npu="IPV350" id819 -->
- IPV350：不支持
<!-- end id819 -->
<!-- npu="5162A" id5028 -->
- Hisilicon5162A：不支持
<!-- end id5028 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id24 -->

### 功能说明

获取两个Device之间的网络拓扑关系。

<!-- npu="310b" id11 -->
本接口不支持在Atlas 200I/500 A2推理产品的Ascend RC形态下调用。
<!-- end id11 -->

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | 指定Device的ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| otherDeviceId | 输入 | 指定Device的ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| value | 输出 | 两个Device之间互联的拓扑关系。<br><br>  - ACL_RT_DEVS_TOPOLOGY_HCCS：通过HCCS连接。HCCS是Huawei Cache Coherence System（华为缓存一致性系统），用于CPU/NPU之间的高速互联。<br>  - ACL_RT_DEVS_TOPOLOGY_PIX：通过同一个PCIe Switch连接。<br>  - ACL_RT_DEVS_TOPOLOGY_PHB：通过PCIe Host Bridge连接。<br>  - ACL_RT_DEVS_TOPOLOGY_SYS：通过SMP（Symmetric Multiprocessing）连接，NUMA节点之间通过SMP互连。<br>  - ACL_RT_DEVS_TOPOLOGY_SIO：片内连接方式，两个DIE之间通过该方式连接。<br>  - ACL_RT_DEVS_TOPOLOGY_HCCS_SW：通过HCCS Switch连接。<br>  - ACL_RT_DEVS_TOPOLOGY_PIB：预留值，暂不支持。<br><br>宏定义如下：<br>#define ACL_RT_DEVS_TOPOLOGY_HCCS  0x01ULL<br>#define ACL_RT_DEVS_TOPOLOGY_PIX  0x02ULL<br>#define ACL_RT_DEVS_TOPOLOGY_PHB  0x08ULL<br>#define ACL_RT_DEVS_TOPOLOGY_SYS  0x10ULL<br>#define ACL_RT_DEVS_TOPOLOGY_SIO  0x20ULL<br>#define ACL_RT_DEVS_TOPOLOGY_HCCS_SW  0x40ULL<br>#define ACL_RT_DEVS_TOPOLOGY_PIB  0x04ULL |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtRegDeviceStateCallback"></a>

## aclrtRegDeviceStateCallback

```c
aclError aclrtRegDeviceStateCallback(const char *regName, aclrtDeviceStateCallback callback, void *args)
```

### 产品支持情况

<!-- npu="960" id84356 -->
- Ascend 960DT系列产品：支持
<!-- end id84356 -->
<!-- npu="950" id2633 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2633 -->
<!-- npu="A3" id2634 -->
- Atlas A3系列产品：支持
<!-- end id2634 -->
<!-- npu="910b" id2635 -->
- Atlas A2系列产品：支持
<!-- end id2635 -->
<!-- npu="310b" id2636 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2636 -->
<!-- npu="310p" id2637 -->
- Atlas推理系列产品：支持
<!-- end id2637 -->
<!-- npu="910" id2638 -->
- Atlas训练系列产品：支持
<!-- end id2638 -->
<!-- npu="IPV350" id2639 -->
- IPV350：不支持
<!-- end id2639 -->
<!-- npu="5162A" id5029 -->
- Hisilicon5162A：不支持
<!-- end id5029 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id25 -->

### 功能说明

注册Device状态回调函数，不支持重复注册。

当Device状态发生变化时（例如调用[aclrtSetDevice](#aclrtSetDevice)、[aclrtResetDevice](#aclrtResetDevice)等接口），Runtime模块会触发该回调函数的调用。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| regName | 输入 | 注册名称，保持唯一，不能为空，输入保证字符串以\0结尾。 |
| callback | 输入 | 回调函数。若callback不为NULL，则表示注册回调函数；若为NULL，则表示取消注册回调函数。<br>回调函数的函数原型为：<br>typedef enum {<br>   ACL_RT_DEVICE_STATE_SET_PRE = 0, // 调用set接口（例如aclrtSetDevice）之前<br>   ACL_RT_DEVICE_STATE_SET_POST,  // 调用set接口（例如aclrtSetDevice）之后<br>   ACL_RT_DEVICE_STATE_RESET_PRE,  // 调用reset接口（例如aclrtResetDevice）之前<br>   ACL_RT_DEVICE_STATE_RESET_POST, // 调用reset接口（例如aclrtResetDevice）之后<br>} aclrtDeviceState;<br>typedef void (*aclrtDeviceStateCallback)(int32_t deviceId, aclrtDeviceState state, void* args); |
| args | 输入 | 待传递给回调函数的用户数据的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetLogicDevIdByUserDevId"></a>

## aclrtGetLogicDevIdByUserDevId

```c
aclError aclrtGetLogicDevIdByUserDevId(const int32_t userDevid, int32_t *const logicDevId)
```

### 产品支持情况

<!-- npu="960" id84357 -->
- Ascend 960DT系列产品：支持
<!-- end id84357 -->
<!-- npu="950" id456 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id456 -->
<!-- npu="A3" id457 -->
- Atlas A3系列产品：支持
<!-- end id457 -->
<!-- npu="910b" id458 -->
- Atlas A2系列产品：支持
<!-- end id458 -->
<!-- npu="310b" id459 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id459 -->
<!-- npu="310p" id460 -->
- Atlas推理系列产品：支持
<!-- end id460 -->
<!-- npu="910" id461 -->
- Atlas训练系列产品：支持
<!-- end id461 -->
<!-- npu="IPV350" id462 -->
- IPV350：不支持
<!-- end id462 -->
<!-- npu="5162A" id5030 -->
- Hisilicon5162A：不支持
<!-- end id5030 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id26 -->

### 功能说明

根据用户设备ID获取对应的逻辑设备ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| userDevid | 输入 | 用户设备ID。 |
| logicDevId | 输出 | 逻辑设备ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetUserDevIdByLogicDevId"></a>

## aclrtGetUserDevIdByLogicDevId

```c
aclError aclrtGetUserDevIdByLogicDevId(const int32_t logicDevId, int32_t *const userDevid)
```

### 产品支持情况

<!-- npu="960" id84358 -->
- Ascend 960DT系列产品：支持
<!-- end id84358 -->
<!-- npu="950" id1702 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1702 -->
<!-- npu="A3" id1703 -->
- Atlas A3系列产品：支持
<!-- end id1703 -->
<!-- npu="910b" id1704 -->
- Atlas A2系列产品：支持
<!-- end id1704 -->
<!-- npu="310b" id1705 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1705 -->
<!-- npu="310p" id1706 -->
- Atlas推理系列产品：支持
<!-- end id1706 -->
<!-- npu="910" id1707 -->
- Atlas训练系列产品：支持
<!-- end id1707 -->
<!-- npu="IPV350" id1708 -->
- IPV350：不支持
<!-- end id1708 -->
<!-- npu="5162A" id5031 -->
- Hisilicon5162A：不支持
<!-- end id5031 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id27 -->

### 功能说明

根据逻辑设备ID获取对应的用户设备ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| logicDevId | 输入 | 逻辑设备ID。 |
| userDevid | 输出 | 用户设备ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetLogicDevIdByPhyDevId"></a>

## aclrtGetLogicDevIdByPhyDevId

```c
aclError aclrtGetLogicDevIdByPhyDevId(const int32_t phyDevId, int32_t *const logicDevId)
```

### 产品支持情况

<!-- npu="960" id84359 -->
- Ascend 960DT系列产品：支持
<!-- end id84359 -->
<!-- npu="950" id1296 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1296 -->
<!-- npu="A3" id1297 -->
- Atlas A3系列产品：支持
<!-- end id1297 -->
<!-- npu="910b" id1298 -->
- Atlas A2系列产品：支持
<!-- end id1298 -->
<!-- npu="310b" id1299 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1299 -->
<!-- npu="310p" id1300 -->
- Atlas推理系列产品：支持
<!-- end id1300 -->
<!-- npu="910" id1301 -->
- Atlas训练系列产品：支持
<!-- end id1301 -->
<!-- npu="IPV350" id1302 -->
- IPV350：不支持
<!-- end id1302 -->
<!-- npu="5162A" id5032 -->
- Hisilicon5162A：不支持
<!-- end id5032 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id28 -->

### 功能说明

根据物理设备ID获取对应的逻辑设备ID。

**注意：本接口中逻辑设备ID的语义描述不正确，实际对应用户设备ID。为修复此问题，Runtime提供了[aclrtGetUserDevIdByPhyDevId](#aclrtGetUserDevIdByPhyDevId)接口作为替代。**

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| phyDevId | 输入 | 物理设备ID。 |
| logicDevId | 输出 | 逻辑设备ID（参数实际为userDevId）。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetPhyDevIdByLogicDevId"></a>

## aclrtGetPhyDevIdByLogicDevId

```c
aclError aclrtGetPhyDevIdByLogicDevId(const int32_t logicDevId, int32_t *const phyDevId)
```

### 产品支持情况

<!-- npu="960" id84360 -->
- Ascend 960DT系列产品：支持
<!-- end id84360 -->
<!-- npu="950" id2255 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2255 -->
<!-- npu="A3" id2256 -->
- Atlas A3系列产品：支持
<!-- end id2256 -->
<!-- npu="910b" id2257 -->
- Atlas A2系列产品：支持
<!-- end id2257 -->
<!-- npu="310b" id2258 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2258 -->
<!-- npu="310p" id2259 -->
- Atlas推理系列产品：支持
<!-- end id2259 -->
<!-- npu="910" id2260 -->
- Atlas训练系列产品：支持
<!-- end id2260 -->
<!-- npu="IPV350" id2261 -->
- IPV350：不支持
<!-- end id2261 -->
<!-- npu="5162A" id5033 -->
- Hisilicon5162A：不支持
<!-- end id5033 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id29 -->

### 功能说明

根据逻辑设备ID获取对应的物理设备ID。

**注意：本接口中逻辑设备ID的语义描述不正确，实际对应用户设备ID。为修复此问题，Runtime提供了[aclrtGetPhyDevIdByUserDevId](#aclrtGetPhyDevIdByUserDevId)接口作为替代。**

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| logicDevId | 输入 | 逻辑设备ID（参数实际为userDevId）。 |
| phyDevId | 输出 | 物理设备ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetUserDevIdByPhyDevId"></a>

## aclrtGetUserDevIdByPhyDevId

```c
aclError aclrtGetUserDevIdByPhyDevId(const int32_t phyDevId, int32_t *const userDevId)
```

### 产品支持情况

<!-- npu="960" id84361 -->
- Ascend 960DT系列产品：支持
<!-- end id84361 -->
<!-- npu="950" id3326 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3326 -->
<!-- npu="A3" id3327 -->
- Atlas A3系列产品：支持
<!-- end id3327 -->
<!-- npu="910b" id3328 -->
- Atlas A2系列产品：支持
<!-- end id3328 -->
<!-- npu="310b" id3329 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3329 -->
<!-- npu="310p" id3330 -->
- Atlas推理系列产品：支持
<!-- end id3330 -->
<!-- npu="910" id3331 -->
- Atlas训练系列产品：支持
<!-- end id3331 -->
<!-- npu="IPV350" id3332 -->
- IPV350：不支持
<!-- end id3332 -->
<!-- npu="5162A" id5034 -->
- Hisilicon5162A：不支持
<!-- end id5034 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id30 -->

### 功能说明

根据物理设备ID获取对应的用户设备ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| phyDevId | 输入 | 物理设备ID。 |
| userDevId | 输出 | 用户设备ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetPhyDevIdByUserDevId"></a>

## aclrtGetPhyDevIdByUserDevId

```c
aclError aclrtGetPhyDevIdByUserDevId(const int32_t userDevId, int32_t *const phyDevId)
```

### 产品支持情况

<!-- npu="960" id84362 -->
- Ascend 960DT系列产品：支持
<!-- end id84362 -->
<!-- npu="950" id575 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id575 -->
<!-- npu="A3" id576 -->
- Atlas A3系列产品：支持
<!-- end id576 -->
<!-- npu="910b" id577 -->
- Atlas A2系列产品：支持
<!-- end id577 -->
<!-- npu="310b" id578 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id578 -->
<!-- npu="310p" id579 -->
- Atlas推理系列产品：支持
<!-- end id579 -->
<!-- npu="910" id580 -->
- Atlas训练系列产品：支持
<!-- end id580 -->
<!-- npu="IPV350" id581 -->
- IPV350：不支持
<!-- end id581 -->
<!-- npu="5162A" id5035 -->
- Hisilicon5162A：不支持
<!-- end id5035 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id31 -->

### 功能说明

根据用户设备ID获取对应的物理设备ID。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| userDevId | 输入 | 用户设备ID。 |
| phyDevId | 输出 | 物理设备ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 用户设备ID、逻辑设备ID、物理设备ID之间的关系

若未设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量，逻辑设备ID与用户设备ID相同；若在非容器场景下，物理设备ID与逻辑设备ID相同。

下图以容器场景且设置ASCEND\_RT\_VISIBLE\_DEVICES环境变量为例说明三者之间的关系：通过ASCEND\_RT\_VISIBLE\_DEVICES环境变量设置的Device ID依次为**1**、2，对应的Device索引值依次为**0**、1，通过[aclrtSetDevice](#aclrtSetDevice)接口设置的用户设备ID为**0**，即对应的Device索引值为**0**，因此用户设备ID=**0**对应逻辑设备ID=**1**，容器中的逻辑设备ID=**1**又映射到物理设备ID=**6**，因此最终是使用ID为6的物理设备进行计算。

![](figures/UserDevId_LogicDevId_PhyDevId.png)

关于ASCEND\_RT\_VISIBLE\_DEVICES环境的详细介绍请参见《[环境变量参考](../env_vars/ASCEND_RT_VISIBLE_DEVICES.md)》。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetUuid"></a>

## aclrtDeviceGetUuid

```c
aclError aclrtDeviceGetUuid(int32_t deviceId, aclrtUuid *uuid)
```

### 产品支持情况

<!-- npu="960" id84363 -->
- Ascend 960DT系列产品：支持
<!-- end id84363 -->
<!-- npu="950" id2654 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2654 -->
<!-- npu="A3" id2655 -->
- Atlas A3系列产品：支持
<!-- end id2655 -->
<!-- npu="910b" id2656 -->
- Atlas A2系列产品：支持
<!-- end id2656 -->
<!-- npu="310b" id2657 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2657 -->
<!-- npu="310p" id2658 -->
- Atlas推理系列产品：不支持
<!-- end id2658 -->
<!-- npu="910" id2659 -->
- Atlas训练系列产品：不支持
<!-- end id2659 -->
<!-- npu="IPV350" id2660 -->
- IPV350：不支持
<!-- end id2660 -->
<!-- npu="5162A" id5036 -->
- Hisilicon5162A：不支持
<!-- end id5036 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id32 -->

### 功能说明

获取Device的唯一标识UUID（Universally Unique Identifier）。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID，与[aclrtSetDevice](#aclrtSetDevice)接口中的Device ID保持一致。 |
| uuid | 输出 | Device的唯一标识。类型定义请参见[aclrtUuid](25-04_Structs.md#aclrtUuid)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetPCIBusId"></a>

## aclrtDeviceGetPCIBusId

```c
aclError aclrtDeviceGetPCIBusId(int32_t deviceId, char *pciBusId, int32_t len)
```

### 产品支持情况

<!-- npu="960" id84364 -->
- Ascend 960DT系列产品：支持
<!-- end id84364 -->
<!-- npu="950" id3333 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3333 -->
<!-- npu="A3" id3334 -->
- Atlas A3系列产品：支持
<!-- end id3334 -->
<!-- npu="910b" id3335 -->
- Atlas A2系列产品：支持
<!-- end id3335 -->
<!-- npu="310b" id3336 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3336 -->
<!-- npu="310p" id3337 -->
- Atlas推理系列产品：不支持
<!-- end id3337 -->
<!-- npu="910" id3338 -->
- Atlas训练系列产品：不支持
<!-- end id3338 -->
<!-- npu="IPV350" id3339 -->
- IPV350：不支持
<!-- end id3339 -->
<!-- npu="5162A" id5037 -->
- Hisilicon5162A：不支持
<!-- end id5037 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id36 -->

### 功能说明

根据Device ID获取对应设备的PCI Bus ID字符串。PCI Bus ID字符串格式为`domain:bus:device.function`，例如`0000:3d:00.0`。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID，与[aclrtSetDevice](#aclrtSetDevice)接口中的Device ID保持一致。 |
| pciBusId | 输出 | 指向用于存储PCI Bus ID字符串的缓冲区。 |
| len | 输入 | 缓冲区长度，必须大于等于13。PCI Bus ID字符串为12个字符加上结尾的`\0`，共13字节。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 虚拟机或容器场景下，返回的是虚拟化层分配的虚拟PCI Bus ID，仅保证在当前虚拟机或容器内格式合法且唯一，不保证与物理机一致或跨虚拟机唯一。
- 非PCIe互连形态（如Huawei Cache Coherence System、Unified Bus）的设备，该接口返回`ACL_ERROR_RT_FEATURE_NOT_SUPPORT`。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetByPCIBusId"></a>

## aclrtDeviceGetByPCIBusId

```c
aclError aclrtDeviceGetByPCIBusId(const char *pciBusId, int32_t *deviceId)
```

### 产品支持情况

<!-- npu="960" id84365 -->
- Ascend 960DT系列产品：支持
<!-- end id84365 -->
<!-- npu="950" id3340 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3340 -->
<!-- npu="A3" id3341 -->
- Atlas A3系列产品：支持
<!-- end id3341 -->
<!-- npu="910b" id3342 -->
- Atlas A2系列产品：支持
<!-- end id3342 -->
<!-- npu="310b" id3343 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3343 -->
<!-- npu="310p" id3344 -->
- Atlas推理系列产品：不支持
<!-- end id3344 -->
<!-- npu="910" id3345 -->
- Atlas训练系列产品：不支持
<!-- end id3345 -->
<!-- npu="IPV350" id3346 -->
- IPV350：不支持
<!-- end id3346 -->
<!-- npu="5162A" id5038 -->
- Hisilicon5162A：不支持
<!-- end id5038 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id37 -->

### 功能说明

根据PCI Bus ID字符串获取对应的Device ID。PCI Bus ID字符串格式为`domain:bus:device.function`，例如`0000:3d:00.0`。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| pciBusId | 输入 | PCI Bus ID字符串，格式为`domain:bus:device.function`。 |
| deviceId | 输出 | Device ID，与[aclrtSetDevice](#aclrtSetDevice)接口中的Device ID保持一致。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 非PCIe互连形态（如Huawei Cache Coherence System、Unified Bus）的设备，该接口返回`ACL_ERROR_RT_FEATURE_NOT_SUPPORT`。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetBareTgid"></a>

## aclrtDeviceGetBareTgid

```c
aclError aclrtDeviceGetBareTgid(int32_t *pid)
```

### 产品支持情况

<!-- npu="960" id84366 -->
- Ascend 960DT系列产品：支持
<!-- end id84366 -->
<!-- npu="950" id855 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id855 -->
<!-- npu="A3" id856 -->
- Atlas A3系列产品：支持
<!-- end id856 -->
<!-- npu="910b" id857 -->
- Atlas A2系列产品：支持
<!-- end id857 -->
<!-- npu="310b" id858 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id858 -->
<!-- npu="310p" id859 -->
- Atlas推理系列产品：支持
<!-- end id859 -->
<!-- npu="910" id860 -->
- Atlas训练系列产品：支持
<!-- end id860 -->
<!-- npu="IPV350" id861 -->
- IPV350：不支持
<!-- end id861 -->
<!-- npu="5162A" id5039 -->
- Hisilicon5162A：不支持
<!-- end id5039 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id33 -->

### 功能说明

获取当前进程的进程ID。

本接口内部在获取进程ID时已适配物理机、虚拟机场景，用户只需调用本接口获取进程ID，再配置其他接口使用（配合流程请参见[aclrtMemExportToShareableHandle](11-04_virtual_memory_management.md#aclrtMemExportToShareableHandle)），达到物理内存共享的目的。若用户不调用本接口、自行获取进程ID，可能会导致后续使用进程ID异常。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| pid | 输出 | 进程ID。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetHostAtomicCapabilities"></a>

## aclrtDeviceGetHostAtomicCapabilities

```c
aclError aclrtDeviceGetHostAtomicCapabilities(uint32_t* capabilities, const aclrtAtomicOperation* operations, const uint32_t count, int32_t deviceId)
```

### 产品支持情况

<!-- npu="960" id84367 -->
- Ascend 960DT系列产品：支持
<!-- end id84367 -->
<!-- npu="950" id2262 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2262 -->
<!-- npu="A3" id2263 -->
- Atlas A3系列产品：支持
<!-- end id2263 -->
<!-- npu="910b" id2264 -->
- Atlas A2系列产品：支持
<!-- end id2264 -->
<!-- npu="310b" id2265 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2265 -->
<!-- npu="310p" id2266 -->
- Atlas推理系列产品：支持
<!-- end id2266 -->
<!-- npu="910" id2267 -->
- Atlas训练系列产品：支持
<!-- end id2267 -->
<!-- npu="IPV350" id2268 -->
- IPV350：不支持
<!-- end id2268 -->
<!-- npu="5162A" id5040 -->
- Hisilicon5162A：不支持
<!-- end id5040 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id34 -->

### 功能说明

查询指定Device与Host之间支持的原子操作详情。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| capabilities | 输出 | 原子操作支持能力数组，数组长度与count参数值一致。数组中的每个元素是一个位掩码，位掩码的每一位代表对不同数据类型原子操作的支持情况，1表示支持，0表示不支持。类型定义请参见[aclrtAtomicOperationCapability](25-02_Enumerations.md#aclrtAtomicOperationCapability)。 |
| operations | 输入 | 待查询的原子操作数组，数组长度与count参数值一致。类型定义请参见[aclrtAtomicOperation](25-02_Enumerations.md#aclrtAtomicOperation)。 |
| count | 输入 | 待查询的原子操作数量，其大小必须与capabilities以及operations参数数组的长度一致，否则可能会导致未定义的行为。 |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetP2PAtomicCapabilities"></a>

## aclrtDeviceGetP2PAtomicCapabilities

```c
aclError aclrtDeviceGetP2PAtomicCapabilities(uint32_t* capabilities, const aclrtAtomicOperation* operations, const uint32_t count, int32_t srcDeviceId, int32_t dstDeviceId)
```

### 产品支持情况

<!-- npu="960" id84368 -->
- Ascend 960DT系列产品：支持
<!-- end id84368 -->
<!-- npu="950" id1968 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1968 -->
<!-- npu="A3" id1969 -->
- Atlas A3系列产品：支持
<!-- end id1969 -->
<!-- npu="910b" id1970 -->
- Atlas A2系列产品：支持
<!-- end id1970 -->
<!-- npu="310b" id1971 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1971 -->
<!-- npu="310p" id1972 -->
- Atlas推理系列产品：支持
<!-- end id1972 -->
<!-- npu="910" id1973 -->
- Atlas训练系列产品：支持
<!-- end id1973 -->
<!-- npu="IPV350" id1974 -->
- IPV350：不支持
<!-- end id1974 -->
<!-- npu="5162A" id5041 -->
- Hisilicon5162A：不支持
<!-- end id5041 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id35 -->

### 功能说明

查询一个AI Server内两个Device之间支持的原子操作详情。AI Server通常是多个Device组成的服务器形态的统称。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| capabilities | 输出 | 原子操作支持能力数组，数组长度与count参数值一致。数组中的每个元素是一个位掩码，位掩码的每一位代表对不同数据类型原子操作的支持情况，1表示支持，0表示不支持。类型定义请参见[aclrtAtomicOperationCapability](25-02_Enumerations.md#aclrtAtomicOperationCapability)。 |
| operations | 输入 | 待查询的原子操作数组，数组长度与count参数值一致。类型定义请参见[aclrtAtomicOperation](25-02_Enumerations.md#aclrtAtomicOperation)。 |
| count | 输入 | 待查询的原子操作数量，其大小必须与capabilities以及operations参数数组的长度一致，否则可能会导致未定义的行为。 |
| srcDeviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| dstDeviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<a class="method_anchor" id="aclrtDeviceSetLimit"></a>

## aclrtDeviceSetLimit

```c
aclError aclrtDeviceSetLimit(aclrtDeviceLimit limit, size_t value)
```

### 产品支持情况

<!-- npu="960" id84369 -->
- Ascend 960DT系列产品：支持
<!-- end id84369 -->
<!-- npu="950" id3260 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3260 -->
<!-- npu="A3" id3261 -->
- Atlas A3系列产品：支持
<!-- end id3261 -->
<!-- npu="910b" id3262 -->
- Atlas A2系列产品：支持
<!-- end id3262 -->
<!-- npu="310b" id3266 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3266 -->
<!-- npu="310p" id3267 -->
- Atlas推理系列产品：不支持
<!-- end id3267 -->
<!-- npu="910" id3268 -->
- Atlas训练系列产品：不支持
<!-- end id3268 -->
<!-- npu="IPV350" id3269 -->
- IPV350：不支持
<!-- end id3269 -->
<!-- npu="5162A" id5042 -->
- Hisilicon5162A：不支持
<!-- end id5042 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id38 -->

### 功能说明

设置当前Device资源限制，例如SIMT（Single Instruction Multiple Thread）算子栈空间大小、SIMT Printf维测空间大小等。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| limit | 输入 | 资源类型，取值见[aclrtDeviceLimit](25-02_Enumerations.md#aclrtDeviceLimit)枚举。 |
| value | 输入 | 资源限制的大小，单位Byte。该参数的取值与limit类型有关，详见[aclrtDeviceLimit](25-02_Enumerations.md#aclrtDeviceLimit)枚举。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 各产品型号对limit资源类型的支持情况不同，对于不支持的资源类型，接口返回`ACL_ERROR_RT_FEATURE_NOT_SUPPORT`。
- 通过本接口配置SIMD相关选项（例如limit为ACL_RT_DEV_LIMIT_SIMD_STACK_SIZE）及SIMT相关选项（例如limit为ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE）的资源限制时，建议在调用[aclInit](02_initialization_and_deinitialization.md#aclInit)接口之后、[aclrtSetDevice](#aclrtSetDevice)接口之前调用本接口，确保资源限制配置生效。

  若涉及多次调用[aclrtSetDevice](#aclrtSetDevice)接口，由于[aclrtSetDevice](#aclrtSetDevice)、[aclrtResetDevice](#aclrtResetDevice)接口内部涉及引用计数，两者配对使用，引用计数减到0之后，调用本接口配置资源限制值之后，再调用[aclrtSetDevice](#aclrtSetDevice)接口，配置才可以生效。调用顺序如下所示：

  [aclInit](02_initialization_and_deinitialization.md#aclInit)-->[aclrtDeviceSetLimit](#aclrtDeviceSetLimit)（第一次调用接口设置）-->[aclrtSetDevice](#aclrtSetDevice)（这时资源限制的配置生效）-->业务处理-->[aclrtResetDevice](#aclrtResetDevice)（重置Device资源）-->[aclrtDeviceSetLimit](#aclrtDeviceSetLimit)（第二次调用接口设置）-->[aclrtSetDevice](#aclrtSetDevice)（这时资源限制的配置生效）

  通过本接口或[aclInit](02_initialization_and_deinitialization.md#aclInit)接口均可配置资源限制值，例如SIMT算子栈空间大小、SIMT Printf维测空间大小等。其中，通过本接口配置更为灵活，便于调整资源限制值。若通过两种方式配置资源限制值，则后配置的覆盖先配置的。
- 通过本接口配置SIMD相关选项（例如limit为ACL_RT_DEV_LIMIT_SIMD_STACK_SIZE）及SIMT相关选项（例如limit为     ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE）的资源限制时，这些配置作用于当前进程，所有Device共用同一套配置，无法为不同的Device设置不同的资源限制值。

  本接口内部固定使用Device0进行设置。若设置了`ASCEND_RT_VISIBLE_DEVICES`环境变量且该变量中不包含Device0，则通过本接口或[aclInit](02_initialization_and_deinitialization.md#aclInit)接口配置资源限制值均会失败。因此，若使用`ASCEND_RT_VISIBLE_DEVICES`环境变量，需确保其值中包含Device0。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetLimit"></a>

## aclrtDeviceGetLimit

```c
aclError aclrtDeviceGetLimit(aclrtDeviceLimit limit, size_t *value)
```

### 产品支持情况

<!-- npu="960" id84370 -->
- Ascend 960DT系列产品：支持
<!-- end id84370 -->
<!-- npu="950" id3263 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3263 -->
<!-- npu="A3" id3264 -->
- Atlas A3系列产品：支持
<!-- end id3264 -->
<!-- npu="910b" id3265 -->
- Atlas A2系列产品：支持
<!-- end id3265 -->
<!-- npu="310b" id3272 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3272 -->
<!-- npu="310p" id3273 -->
- Atlas推理系列产品：不支持
<!-- end id3273 -->
<!-- npu="910" id3274 -->
- Atlas训练系列产品：不支持
<!-- end id3274 -->
<!-- npu="IPV350" id3275 -->
- IPV350：不支持
<!-- end id3275 -->
<!-- npu="5162A" id5043 -->
- Hisilicon5162A：不支持
<!-- end id5043 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id39 -->

### 功能说明

获取当前Device资源限制。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| limit | 输入 | 资源类型，取值见[aclrtDeviceLimit](25-02_Enumerations.md#aclrtDeviceLimit)枚举。 |
| value | 输出 | 资源限制的大小，单位Byte。不能为nullptr。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 通过[aclrtDeviceSetLimit](#aclrtDeviceSetLimit)接口配置的SIMD相关选项及SIMT相关选项的资源限制，这些配置作用于当前进程，所有Device共用同一套配置，任意Device上查询返回相同值。
- 当查询SIMD相关选项及SIMT相关选项的资源限制，通过本接口获取的是当前进程的瞬时值，不保证多线程并发安全。

  例如：首先调用[aclrtDeviceSetLimit](#aclrtDeviceSetLimit)将栈大小设置为A，随后调用[aclrtSetDevice](#aclrtSetDevice)使其生效。此时，调用[aclrtDeviceGetLimit](#aclrtDeviceGetLimit)接口查询得到的值为A，且资源限制的大小亦为A。随后再次调用[aclrtDeviceSetLimit](#aclrtDeviceSetLimit)将其修改为B，但未重新调用[aclrtSetDevice](#aclrtSetDevice)。此时，调用[aclrtDeviceGetLimit](#aclrtDeviceGetLimit)接口查询得到的值为B，而实际资源限制的大小仍为A。

<!-- npu="A3,910b" id3276 -->
- 对于Atlas A3系列产品、Atlas A2系列产品，查询`ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE`、`ACL_RT_DEV_LIMIT_SIMT_DVG_WARP_STACK_SIZE`、`ACL_RT_DEV_LIMIT_SIMT_PRINTF_FIFO_SIZE`时返回`ACL_ERROR_RT_FEATURE_NOT_SUPPORT`。
<!-- end id3276 -->

<!-- npu="960,950" id3277 -->
- 对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品，查询`ACL_RT_DEV_LIMIT_SIMT_STACK_SIZE`返回对齐后×32的值（每warp线程数），如设置256则查询返回8192；查询`ACL_RT_DEV_LIMIT_SIMT_DVG_WARP_STACK_SIZE`返回对齐后的值（不乘线程数），如设置512则查询返回512。
<!-- end id3277 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceL2CacheFlush"></a>

## aclrtDeviceL2CacheFlush

```c
aclError aclrtDeviceL2CacheFlush(void* rsv)
```

### 产品支持情况

<!-- npu="960" id84371 -->
- Ascend 960DT系列产品：支持
<!-- end id84371 -->
<!-- npu="950" id3300 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3300 -->
<!-- npu="A3" id3301 -->
- Atlas A3系列产品：不支持
<!-- end id3301 -->
<!-- npu="910b" id3302 -->
- Atlas A2系列产品：不支持
<!-- end id3302 -->
<!-- npu="310b" id3303 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3303 -->
<!-- npu="310p" id3304 -->
- Atlas推理系列产品：不支持
<!-- end id3304 -->
<!-- npu="910" id3305 -->
- Atlas训练系列产品：不支持
<!-- end id3305 -->
<!-- npu="IPV350" id3306 -->
- IPV350：不支持
<!-- end id3306 -->
<!-- npu="5162A" id5044 -->
- Hisilicon5162A：不支持
<!-- end id5044 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id40 -->

### 功能说明

清空当前Device的L2 Cache，接口返回即表示 L2 cache 清空完成。

当前Device通过[aclrtSetDevice](#aclrtSetDevice)接口指定。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| rsv | 输入 | 预留参数，当前必须传入nullptr。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

<!-- npu="910b,910,310p" id14 -->
- 昇腾虚拟化实例场景下不支持调用本接口。
<!-- end id14 -->
- 不建议高频调用本接口，频繁调用会对业务性能产生影响。
- 若清空期间该Device上存在并发业务在执行，L2 Cache可能会被再次占用，导致本次清空操作无效。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceSetSuspendConfig"></a>

## aclrtDeviceSetSuspendConfig

```c
aclError aclrtDeviceSetSuspendConfig(int32_t deviceId, const aclrtDeviceSuspendConfig *config)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84372 -->
- Ascend 960DT系列产品：支持
<!-- end id84372 -->
<!-- npu="950" id5045 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5045 -->
<!-- npu="A3" id5046 -->
- Atlas A3系列产品：不支持
<!-- end id5046 -->
<!-- npu="910b" id5047 -->
- Atlas A2系列产品：不支持
<!-- end id5047 -->
<!-- npu="310b" id5048 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5048 -->
<!-- npu="310p" id5049 -->
- Atlas推理系列产品：不支持
<!-- end id5049 -->
<!-- npu="910" id5050 -->
- Atlas训练系列产品：不支持
<!-- end id5050 -->
<!-- npu="IPV350" id5051 -->
- IPV350：不支持
<!-- end id5051 -->
<!-- npu="5162A" id5052 -->
- Hisilicon5162A：不支持
<!-- end id5052 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id51 -->

### 功能说明

设置当前进程中指定Device的任务执行暂停/恢复配置。默认关闭该功能，不同Device可分别配置。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| config | 输入 | 任务执行暂停/恢复配置，不能为空指针。类型定义请参见[aclrtDeviceSuspendConfig](25-04_Structs.md#aclrtDeviceSuspendConfig)。<br>将config中的mode设置为ACL_RT_DEVICE_SUSPEND_MODE_DEVICE后，系统按taskInterval指定的计算类任务间隔在Stream上设置等待点。后续可通过[aclrtDeviceSuspendExecution](#aclrtDeviceSuspendExecution)接口使任务在等待点暂停，通过[aclrtDeviceResumeExecution](#aclrtDeviceResumeExecution)接口恢复任务执行。开启该功能不会立即暂停任务。<br>将config中的mode设置为ACL_RT_DEVICE_SUSPEND_MODE_DISABLE可关闭该功能。在调用[aclrtSetDevice](#aclrtSetDevice)接口之后，关闭时会先解除已有等待点的阻塞。若关闭操作失败，配置保持不变。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 需在调用[aclInit](02_initialization_and_deinitialization.md#aclInit)接口之后、调用[aclrtSetDevice](#aclrtSetDevice)接口之前调用本接口开启Device级别的任务暂停/恢复功能。调用[aclrtSetDevice](#aclrtSetDevice)接口前可重复配置，以最后一次配置为准。

  本接口需配合其他接口一起使用，典型调用顺序如下所示：

  [aclInit](02_initialization_and_deinitialization.md#aclInit)-->[aclrtDeviceSetSuspendConfig](#aclrtDeviceSetSuspendConfig)（mode设置为ACL_RT_DEVICE_SUSPEND_MODE_DEVICE）-->[aclrtDeviceGetSuspendConfig](#aclrtDeviceGetSuspendConfig)-->[aclrtSetDevice](#aclrtSetDevice)-->[aclrtDeviceGetSuspendConfig](#aclrtDeviceGetSuspendConfig)-->下发业务任务-->[aclrtDeviceSuspendExecution](#aclrtDeviceSuspendExecution)-->[aclrtDeviceResumeExecution](#aclrtDeviceResumeExecution)-->同步等待业务任务完成-->[aclrtResetDevice](#aclrtResetDevice)-->[aclFinalize](02_initialization_and_deinitialization.md#aclFinalize)

  调用[aclrtDeviceSuspendExecution](#aclrtDeviceSuspendExecution)接口时，不会中断已开始执行的算子。

- 调用[aclrtSetDevice](#aclrtSetDevice)接口之后、调用[aclrtResetDevice](#aclrtResetDevice)接口之前，仅允许将mode从ACL_RT_DEVICE_SUSPEND_MODE_DEVICE改为ACL_RT_DEVICE_SUSPEND_MODE_DISABLE。关闭该功能后，若需重新开启，还需依次调用本接口、[aclrtSetDevice](#aclrtSetDevice)接口。
- 对于通过[aclrtCreateStreamWithConfig](06_stream_management.md#aclrtCreateStreamWithConfig)接口创建的Stream，若flag中包含ACL_STREAM_CPU_SCHEDULE或ACL_STREAM_DEVICE_USE_ONLY，则该功能不会在该Stream上插入等待任务。
- 该功能不支持与[快照管理功能](21_snapshot_management.md)、[故障恢复功能](13_exception_handling.md#aclrtRepairError)同时使用。
- 图编译场景下，若开启该功能，可能导致未定义行为，不建议开启该功能。
- ACL Graph场景下，插入等待任务会限制SuperKernel（SK）的算子融合范围。例如，taskInterval设置为8时，单个SK最多可融合8个算子。
- 在通算融合算子、分布式业务中，若多个Kernel之间存在同步依赖，不同节点插入的等待任务位置不一致，可能导致Kernel持续等待，无法完成执行。
- 任务执行暂停后，若持续下发任务，可能导致任务队列满，引发报错。用户需合理调整任务下发时机，或暂停下发，待任务执行恢复后再继续下发。
- 若已设置流同步接口等待超时或算子执行超时时间，又设置任务执行暂停，可能会导致超时报错。用户需在暂停任务执行前，合理调整相关超时时间。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceGetSuspendConfig"></a>

## aclrtDeviceGetSuspendConfig

```c
aclError aclrtDeviceGetSuspendConfig(int32_t deviceId, aclrtDeviceSuspendConfig *config)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84373 -->
- Ascend 960DT系列产品：支持
<!-- end id84373 -->
<!-- npu="950" id5053 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5053 -->
<!-- npu="A3" id5054 -->
- Atlas A3系列产品：不支持
<!-- end id5054 -->
<!-- npu="910b" id5055 -->
- Atlas A2系列产品：不支持
<!-- end id5055 -->
<!-- npu="310b" id5056 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5056 -->
<!-- npu="310p" id5057 -->
- Atlas推理系列产品：不支持
<!-- end id5057 -->
<!-- npu="910" id5058 -->
- Atlas训练系列产品：不支持
<!-- end id5058 -->
<!-- npu="IPV350" id5059 -->
- IPV350：不支持
<!-- end id5059 -->
<!-- npu="5162A" id5060 -->
- Hisilicon5162A：不支持
<!-- end id5060 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id52 -->

### 功能说明

获取当前进程中指定Device的任务执行暂停/恢复配置。在调用[aclrtSetDevice](#aclrtSetDevice)接口前后均可查询。

本接口仅查询配置，不用于判断Device上的任务是否已暂停。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| config | 输出 | 任务执行暂停/恢复配置，不能为空指针。由调用者申请结构体内存，并将地址传入本接口。类型定义请参见[aclrtDeviceSuspendConfig](25-04_Structs.md#aclrtDeviceSuspendConfig)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

接口约束与[aclrtDeviceSetSuspendConfig](#aclrtDeviceSetSuspendConfig)保持一致。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceSuspendExecution"></a>

## aclrtDeviceSuspendExecution

```c
aclError aclrtDeviceSuspendExecution(int32_t deviceId, uint32_t flag)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84374 -->
- Ascend 960DT系列产品：支持
<!-- end id84374 -->
<!-- npu="950" id5061 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5061 -->
<!-- npu="A3" id5062 -->
- Atlas A3系列产品：不支持
<!-- end id5062 -->
<!-- npu="910b" id5063 -->
- Atlas A2系列产品：不支持
<!-- end id5063 -->
<!-- npu="310b" id5064 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5064 -->
<!-- npu="310p" id5065 -->
- Atlas推理系列产品：不支持
<!-- end id5065 -->
<!-- npu="910" id5066 -->
- Atlas训练系列产品：不支持
<!-- end id5066 -->
<!-- npu="IPV350" id5067 -->
- IPV350：不支持
<!-- end id5067 -->
<!-- npu="5162A" id5068 -->
- Hisilicon5162A：不支持
<!-- end id5068 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id53 -->

### 功能说明

暂停当前进程中指定Device的任务执行。本接口与[aclrtDeviceResumeExecution](#aclrtDeviceResumeExecution)接口配合使用。

Runtime按照[aclrtDeviceSetSuspendConfig](#aclrtDeviceSetSuspendConfig)接口配置的计算类任务间隔在Stream上设置等待点。调用本接口后，任务执行到等待点时暂停，直到调用[aclrtDeviceResumeExecution](#aclrtDeviceResumeExecution)接口恢复执行。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| flag | 输入 | 预留参数，当前必须设置为0。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

接口返回成功不表示所有任务均已停止，已通过等待点的任务仍可继续执行。

### 约束说明

接口约束与[aclrtDeviceSetSuspendConfig](#aclrtDeviceSetSuspendConfig)保持一致。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtDeviceResumeExecution"></a>

## aclrtDeviceResumeExecution

```c
aclError aclrtDeviceResumeExecution(int32_t deviceId, uint32_t flag)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84375 -->
- Ascend 960DT系列产品：支持
<!-- end id84375 -->
<!-- npu="950" id5069 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5069 -->
<!-- npu="A3" id5070 -->
- Atlas A3系列产品：不支持
<!-- end id5070 -->
<!-- npu="910b" id5071 -->
- Atlas A2系列产品：不支持
<!-- end id5071 -->
<!-- npu="310b" id5072 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5072 -->
<!-- npu="310p" id5073 -->
- Atlas推理系列产品：不支持
<!-- end id5073 -->
<!-- npu="910" id5074 -->
- Atlas训练系列产品：不支持
<!-- end id5074 -->
<!-- npu="IPV350" id5075 -->
- IPV350：不支持
<!-- end id5075 -->
<!-- npu="5162A" id5076 -->
- Hisilicon5162A：不支持
<!-- end id5076 -->
<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id54 -->

### 功能说明

恢复当前进程中指定Device的任务执行，使通过[aclrtDeviceSuspendExecution](#aclrtDeviceSuspendExecution)接口暂停在等待点的任务继续执行。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| flag | 输入 | 预留参数，当前必须设置为0。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

接口返回成功不表示任务已执行完成。若需要等待任务完成，需在恢复执行后调用同步等待接口(例如[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream))。

### 约束说明

接口约束与[aclrtDeviceSetSuspendConfig](#aclrtDeviceSetSuspendConfig)保持一致。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSetDeviceFlags"></a>

## aclrtSetDeviceFlags

```c
aclError aclrtSetDeviceFlags(uint32_t flags)
```

### 产品支持情况

<!-- npu="960" id84376 -->
- Ascend 960DT系列产品：支持
<!-- end id84376 -->
<!-- npu="950" id5077 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5077 -->
<!-- npu="A3" id5078 -->
- Atlas A3系列产品：支持
<!-- end id5078 -->
<!-- npu="910b" id5079 -->
- Atlas A2系列产品：支持
<!-- end id5079 -->
<!-- npu="310b" id5080 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id5080 -->
<!-- npu="310p" id5081 -->
- Atlas推理系列产品：不支持
<!-- end id5081 -->
<!-- npu="910" id5082 -->
- Atlas训练系列产品：不支持
<!-- end id5082 -->
<!-- npu="IPV350" id5083 -->
- IPV350：不支持
<!-- end id5083 -->
<!-- npu="5162A" id5084 -->
- Hisilicon5162A：不支持
<!-- end id5084 -->

<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id55 -->

### 功能说明

设置当前Context中Stream同步时Host线程的等待方式。

调用本接口设置等待方式后，若需获取配置值，需调用[aclrtGetDeviceFlags](#aclrtGetDeviceFlags)接口。未调用本接口时，默认使用ACL_DEVICE_SCHEDULE_AUTO模式。

配置作用于当前Context，对该Context中已创建及后续创建的Stream均有效。同一Device上不同Context的配置相互独立。

配置用于[aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream)、[aclrtSynchronizeStreamWithTimeout](06_stream_management.md#aclrtSynchronizeStreamWithTimeout)、[aclrtSynchronizeDevice](#aclrtSynchronizeDevice)、[aclrtSynchronizeDeviceWithTimeout](#aclrtSynchronizeDeviceWithTimeout)及[aclmdlRIExecute](15_model_running_instance_management.md#aclmdlRIExecute)接口中的Stream同步等待过程，具体生效条件请参见“约束说明”。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| flags | 输入 | 同步等待方式。仅支持配置单个宏，不支持多个宏按位或；配置其他值时返回ACL_ERROR_RT_PARAM_INVALID。<br>取值说明如下：<br><br>  - ACL_DEVICE_SCHEDULE_AUTO（0x00U）：默认模式，系统根据任务完成进度采用自适应等待方式；<br>  - ACL_DEVICE_SCHEDULE_SPIN（0x01U）：自旋等待，Host线程持续查询任务的执行状态，不主动让出CPU调度机会，直到任务执行完成。该模式可能增加Host CPU占用；<br>  - ACL_DEVICE_SCHEDULE_YIELD（0x02U）：Host线程循环查询任务的执行状态，每轮查询时主动让出CPU调度机会，直到任务执行完成；<br>  - ACL_DEVICE_SCHEDULE_BLOCKING_SYNC（0x04U）：阻塞Host同步线程，等待系统内部回调通知任务完成。回调处理线程由系统创建，无需用户创建。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 需在指定当前线程的Context后、同步等待前调用本接口。指定Context的方法请参见[aclrtSetCurrentContext](05_context_management.md#aclrtSetCurrentContext)接口。
- 配置适用于未绑定模型且使用回收线程回收任务的Stream；不满足条件的Stream使用原有同步等待方式。
- 设置为ACL_DEVICE_SCHEDULE_BLOCKING_SYNC时，如需通过[aclrtLaunchCallback](12_execution_control.md#aclrtLaunchCallback)接口下发回调任务，应在同步等待前调用[aclrtSubscribeReport](12_execution_control.md#aclrtSubscribeReport)接口注册处理该Stream上回调函数的线程。已通过该接口注册线程的Stream使用ACL_DEVICE_SCHEDULE_AUTO模式，Context中的配置值不变。
- Stream上已注册系统内部创建的线程时，调用aclrtSubscribeReport接口会返回ACL_ERROR_RT_STREAM_SUBSCRIBE。切换等待模式不会取消该线程的注册。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtGetDeviceFlags"></a>

## aclrtGetDeviceFlags

```c
aclError aclrtGetDeviceFlags(uint32_t *flags)
```

### 产品支持情况

<!-- npu="960" id84377 -->
- Ascend 960DT系列产品：支持
<!-- end id84377 -->
<!-- npu="950" id5085 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id5085 -->
<!-- npu="A3" id5086 -->
- Atlas A3系列产品：支持
<!-- end id5086 -->
<!-- npu="910b" id5087 -->
- Atlas A2系列产品：支持
<!-- end id5087 -->
<!-- npu="310b" id5088 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id5088 -->
<!-- npu="310p" id5089 -->
- Atlas推理系列产品：不支持
<!-- end id5089 -->
<!-- npu="910" id5090 -->
- Atlas训练系列产品：不支持
<!-- end id5090 -->
<!-- npu="IPV350" id5091 -->
- IPV350：不支持
<!-- end id5091 -->
<!-- npu="5162A" id5092 -->
- Hisilicon5162A：不支持
<!-- end id5092 -->

<!-- @ref: runtime/res/docs/zh/api_ref/04_device_management_res.md#id56 -->

### 功能说明

获取当前Context中配置的同步等待方式。实际同步等待方式可能与配置值不同，具体生效规则请参见[aclrtSetDeviceFlags](#aclrtSetDeviceFlags)接口的“约束说明”。

如果不调用[aclrtSetDeviceFlags](#aclrtSetDeviceFlags)接口设置等待方式，直接调用本接口可获取默认值ACL_DEVICE_SCHEDULE_AUTO；调用aclrtSetDeviceFlags接口设置等待方式后，调用本接口可获取设置的配置值。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| flags | 输出 | 同步等待方式。不能为nullptr。取值及含义请参见[aclrtSetDeviceFlags](#aclrtSetDeviceFlags)接口中的flags参数说明。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 调用本接口前，需先指定当前线程的Context。关于指定当前线程的Context，请参见[aclrtSetCurrentContext](05_context_management.md#aclrtSetCurrentContext)接口中的描述。
