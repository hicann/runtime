# 11-02 主机内存管理

本章节描述主机（Host）内存的分配、释放、注册及指针获取接口。

- [`aclError aclrtMallocHost(void **hostPtr, size_t size)`](#aclrtMallocHost)：申请Host内存（该内存是锁页内存），由系统保证内存首地址64字节对齐。
- [`aclError aclrtMallocHostWithCfg(void **ptr, uint64_t size, aclrtMallocConfig *cfg)`](#aclrtMallocHostWithCfg)：申请Host内存（该内存是锁页内存），由系统保证内存首地址64字节对齐。
- [`aclError aclrtFreeHost(void *hostPtr)`](#aclrtFreeHost)：释放通过[aclrtMallocHost](#aclrtMallocHost)接口或[aclrtMallocHostWithCfg](#aclrtMallocHostWithCfg)接口申请的Host内存。
- [`aclError aclrtFreeHostWithDevSync(void *hostPtr)`](#aclrtFreeHostWithDevSync)：释放通过[aclrtMallocHost](#aclrtMallocHost)接口或[aclrtMallocHostWithCfg](#aclrtMallocHostWithCfg)接口申请的Host内存。
- [`aclError aclrtHostRegister(void *ptr, uint64_t size, aclrtHostRegisterType type, void **devPtr)`](#aclrtHostRegister)：将Host内存映射注册为Device可访问的内存地址，并获取映射后的Device内存地址。映射后的Device内存地址不能用于内存操作，例如内存复制。
- [`aclError aclrtHostRegisterV2(void *ptr, uint64_t size, uint32_t flag)`](#aclrtHostRegisterV2)：注册Host内存地址。
- [`aclError aclrtHostGetDevicePointer(void *pHost, void **pDevice, uint32_t flag)`](#aclrtHostGetDevicePointer)：获取由aclrtHostRegister或aclrtHostRegisterV2接口注册映射的Device内存地址。映射后的Device内存地址不能用于内存操作，例如内存复制。
- [`aclError aclrtHostGetDevicePointerAddrRange(aclrtAddrRange *addrRange, uint32_t *count)`](#aclrtHostGetDevicePointerAddrRange)：获取Host内存映射成的Device内存地址的地址范围。
- [`aclError aclrtHostMemMapCapabilities(uint32_t deviceId, aclrtHacType hacType, aclrtHostMemMapCapability *capabilities)`](#aclrtHostMemMapCapabilities)：查询指定的硬件驱动加速器是否支持访问通过[aclrtHostRegister](#aclrtHostRegister)接口注册的内存。
- [`aclError aclrtHostUnregister(void *ptr)`](#aclrtHostUnregister)：取消注册Host内存。

<a class="method_anchor" id="aclrtMallocHost"></a>

## aclrtMallocHost

```c
aclError aclrtMallocHost(void **hostPtr, size_t size)
```

### 产品支持情况

<!-- npu="960" id84468 -->
- Ascend 960DT系列产品：支持
<!-- end id84468 -->
<!-- npu="950" id1681 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1681 -->
<!-- npu="A3" id1682 -->
- Atlas A3系列产品：支持
<!-- end id1682 -->
<!-- npu="910b" id1683 -->
- Atlas A2系列产品：支持
<!-- end id1683 -->
<!-- npu="310b" id1684 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1684 -->
<!-- npu="310p" id1685 -->
- Atlas推理系列产品：支持
<!-- end id1685 -->
<!-- npu="910" id1686 -->
- Atlas训练系列产品：支持
<!-- end id1686 -->
<!-- npu="IPV350" id1687 -->
- IPV350：不支持
<!-- end id1687 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：不支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id1 -->

### 功能说明

申请Host内存（该内存是锁页内存），由系统保证内存首地址64字节对齐。

通过本接口申请的内存，需要通过[aclrtFreeHost](#aclrtFreeHost)接口或[aclrtFreeHostWithDevSync](#aclrtFreeHostWithDevSync)接口释放内存。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| hostPtr | 输出 | “已分配内存的指针”的指针。 |
| size | 输入 | 申请内存的大小，单位Byte。<br>size不能为0。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

### 约束说明

- 本接口分配的内存不会对内容进行初始化，建议在使用内存前先调用[aclrtMemset](11-03_memory_copy_and_set.md#aclrtMemset)接口初始化内存，清除内存中的随机数。
- 本接口内部不会进行隐式的device同步或流同步。如果申请内存成功或申请内存失败会立刻返回结果。
- 使用aclrtMallocHost接口分配过多的锁页内存，将导致操作系统用于分页的物理内存变少，从而降低系统整体的性能。
- 频繁调用aclrtMallocHost接口申请内存、调用[aclrtFreeHost](#aclrtFreeHost)接口释放内存，会损耗性能，建议用户提前做内存预先分配或二次管理，避免频繁申请/释放内存。
<!-- npu="310p,310b" id8 -->
- 针对Ascend RC形态、Control CPU开放形态，Host与Device是合一的，所以申请Host内存也等同于申请Device内存。此外，申请内存时，按普通页申请。如果需要64字节对齐的首地址，用户需自行处理对齐问题。
<!-- end id8 -->
<!-- npu="310p,310b" id9 -->
- 针对Ascend RC形态、Control CPU开放形态，若用户使用本接口申请大块内存并自行划分、管理内存时，每段内存需同时满足以下需求，其中，len表示某段内存的大小，ALIGN\_UP\[len,k\]表示向上按k字节对齐：\(\(len-1\)/k+1\)\*k：
    - 内存大小向上对齐成32整数倍+32字节（m=ALIGN\_UP\[len,32\]+32字节）；
    - 内存起始地址需满足64字节对齐（ALIGN\_UP\[m,64\]）。
<!-- end id9 -->

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMallocHostWithCfg"></a>

## aclrtMallocHostWithCfg

```c
aclError aclrtMallocHostWithCfg(void **ptr, uint64_t size, aclrtMallocConfig *cfg)
```

### 产品支持情况

<!-- npu="960" id84469 -->
- Ascend 960DT系列产品：支持
<!-- end id84469 -->
<!-- npu="950" id715 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id715 -->
<!-- npu="A3" id716 -->
- Atlas A3系列产品：支持
<!-- end id716 -->
<!-- npu="910b" id717 -->
- Atlas A2系列产品：支持
<!-- end id717 -->
<!-- npu="310b" id718 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id718 -->
<!-- npu="310p" id719 -->
- Atlas推理系列产品：支持
<!-- end id719 -->
<!-- npu="910" id720 -->
- Atlas训练系列产品：支持
<!-- end id720 -->
<!-- npu="IPV350" id721 -->
- IPV350：不支持
<!-- end id721 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：不支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id2 -->

### 功能说明

申请Host内存（该内存是锁页内存），由系统保证内存首地址64字节对齐。与aclrtMallocHost接口相比，本接口在申请内存时，还可以指定内存相关的配置信息。

通过本接口申请的内存，需要通过[aclrtFreeHost](#aclrtFreeHost)接口或[aclrtFreeHostWithDevSync](#aclrtFreeHostWithDevSync)接口释放内存。

<!-- npu="310p,310b" id10 -->
针对Ascend RC形态、Control CPU开放形态，Host与Device是合一的，所以申请Host内存也等同于申请Device内存。此外，申请内存时，按普通页申请。如果需要64字节对齐的首地址，用户需自行处理对齐问题。
<!-- end id10 -->

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| ptr | 输出 | “已分配内存的指针”的指针。 |
| size | 输入 | 申请内存的大小，单位Byte。<br>size不能为0。 |
| cfg | 输入 | 内存配置信息。类型定义请参见[aclrtMallocConfig](25-04_Structs.md#aclrtMallocConfig)。<br>不指定配置时，此处可传NULL。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtFreeHost"></a>

## aclrtFreeHost

```c
aclError aclrtFreeHost(void *hostPtr)
```

### 产品支持情况

<!-- npu="960" id84470 -->
- Ascend 960DT系列产品：支持
<!-- end id84470 -->
<!-- npu="950" id540 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id540 -->
<!-- npu="A3" id541 -->
- Atlas A3系列产品：支持
<!-- end id541 -->
<!-- npu="910b" id542 -->
- Atlas A2系列产品：支持
<!-- end id542 -->
<!-- npu="310b" id543 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id543 -->
<!-- npu="310p" id544 -->
- Atlas推理系列产品：支持
<!-- end id544 -->
<!-- npu="910" id545 -->
- Atlas训练系列产品：支持
<!-- end id545 -->
<!-- npu="IPV350" id546 -->
- IPV350：不支持
<!-- end id546 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：不支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id3 -->

### 功能说明

释放通过[aclrtMallocHost](#aclrtMallocHost)接口或[aclrtMallocHostWithCfg](#aclrtMallocHostWithCfg)接口申请的Host内存。

本接口会立刻释放传入的内存，接口内部不会进行隐式的Device同步或流同步、也不会等待使用该内存的任务完成。用户需确保在调用本接口后不再访问该内存指针。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| hostPtr | 输入 | 待释放内存的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtFreeHostWithDevSync"></a>

## aclrtFreeHostWithDevSync

```c
aclError aclrtFreeHostWithDevSync(void *hostPtr)
```

### 产品支持情况

<!-- npu="960" id84471 -->
- Ascend 960DT系列产品：支持
<!-- end id84471 -->
<!-- npu="950" id778 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id778 -->
<!-- npu="A3" id779 -->
- Atlas A3系列产品：支持
<!-- end id779 -->
<!-- npu="910b" id780 -->
- Atlas A2系列产品：支持
<!-- end id780 -->
<!-- npu="310b" id781 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id781 -->
<!-- npu="310p" id782 -->
- Atlas推理系列产品：支持
<!-- end id782 -->
<!-- npu="910" id783 -->
- Atlas训练系列产品：支持
<!-- end id783 -->
<!-- npu="IPV350" id784 -->
- IPV350：不支持
<!-- end id784 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：不支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id4 -->

### 功能说明

释放通过[aclrtMallocHost](#aclrtMallocHost)接口或[aclrtMallocHostWithCfg](#aclrtMallocHostWithCfg)接口申请的Host内存。

本接口内部会执行隐式Device同步，并等待使用该内存的任务完成。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| hostPtr | 输入 | 待释放内存的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostRegister"></a>

## aclrtHostRegister

```c
aclError aclrtHostRegister(void *ptr, uint64_t size, aclrtHostRegisterType type, void **devPtr)
```

### 产品支持情况

<!-- npu="960" id84472 -->
- Ascend 960DT系列产品：支持
<!-- end id84472 -->
<!-- npu="950" id1576 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1576 -->
<!-- npu="A3" id1577 -->
- Atlas A3系列产品：支持
<!-- end id1577 -->
<!-- npu="910b" id1578 -->
- Atlas A2系列产品：支持
<!-- end id1578 -->
<!-- npu="310b" id1579 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1579 -->
<!-- npu="310p" id1580 -->
- Atlas推理系列产品：不支持
<!-- end id1580 -->
<!-- npu="910" id1581 -->
- Atlas训练系列产品：不支持
<!-- end id1581 -->
<!-- npu="IPV350" id1582 -->
- IPV350：不支持
<!-- end id1582 -->
<!-- npu="5162A" id5005 -->
- Hisilicon5162A：不支持
<!-- end id5005 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id5 -->

### 功能说明

将Host内存映射注册为Device可访问的内存地址，并获取映射后的Device内存地址，该地址仅支持在Device上访问，例如作为核函数的参数，供Device的AI Core访问。若涉及Host侧的内存处理，需使用原始Host内存地址。

取消注册Host内存需调用[aclrtHostUnregister](#aclrtHostUnregister)接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| ptr | 输入 | Host内存地址。<br>支持直接传入通过aclrtMallocHost或aclrtMallocHostWithCfg接口申请的Host内存地址，也支持对该Host内存地址进行地址偏移后传入，但偏移后的内存地址需要满足4KB页对齐要求。<br>当os内核版本为5.10或更低时，使用非锁页内存会导致异常，因此必须调用aclrtMallocHost或aclrtMallocHostWithCfg接口来申请Host锁页内存。<br>当os内核版本为5.10以上时，支持使用非锁页的Host内存，因此既支持调用aclrtMallocHost或aclrtMallocHostWithCfg接口申请Host锁页内存，也支持使用malloc接口申请Host非锁页内存。使用malloc接口申请的Host内存无需4KB页对齐。 |
| size | 输入 | 内存大小，单位Byte。 |
| type | 输入 | 内存注册类型。类型定义请参见[aclrtHostRegisterType](25-02_Enumerations.md#aclrtHostRegisterType)。 |
| devPtr | 输出 | Host内存映射成的Device可访问的内存地址。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostRegisterV2"></a>

## aclrtHostRegisterV2

```c
aclError aclrtHostRegisterV2(void *ptr, uint64_t size, uint32_t flag)
```

### 产品支持情况

<!-- npu="960" id84473 -->
- Ascend 960DT系列产品：支持
<!-- end id84473 -->
<!-- npu="950" id1401 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1401 -->
<!-- npu="A3" id1402 -->
- Atlas A3系列产品：支持
<!-- end id1402 -->
<!-- npu="910b" id1403 -->
- Atlas A2系列产品：支持
<!-- end id1403 -->
<!-- npu="310b" id1404 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1404 -->
<!-- npu="310p" id1405 -->
- Atlas推理系列产品：不支持
<!-- end id1405 -->
<!-- npu="910" id1406 -->
- Atlas训练系列产品：不支持
<!-- end id1406 -->
<!-- npu="IPV350" id1407 -->
- IPV350：不支持
<!-- end id1407 -->
<!-- npu="5162A" id5006 -->
- Hisilicon5162A：不支持
<!-- end id5006 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id6 -->

### 功能说明

注册Host内存地址。

取消注册需调用[aclrtHostUnregister](#aclrtHostUnregister)接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| ptr | 输入 | Host内存地址。<br>支持直接传入通过aclrtMallocHost或aclrtMallocHostWithCfg接口申请的Host内存地址，也支持对该Host内存地址进行地址偏移后传入，但偏移后的内存地址需要满足4KB页对齐要求。<br>当os内核版本为5.10或更低时，使用非锁页内存会导致异常，因此必须调用aclrtMallocHost或aclrtMallocHostWithCfg接口来申请Host锁页内存。<br>当os内核版本为5.10以上时，支持使用非锁页的Host内存，因此既支持调用aclrtMallocHost或aclrtMallocHostWithCfg接口申请Host锁页内存，也支持使用malloc接口申请Host非锁页内存。使用malloc接口申请的Host内存无需4KB页对齐。 |
| size | 输入 | 内存大小，单位Byte。 |
| flag | 输入 | 内存注册类型。<br>取值为如下宏，支持配置单个宏，也支持配置多个宏按位或（例如ACL_HOST_REG_MAPPED \| ACL_HOST_REG_PINNED）：<br><br>  - ACL_HOST_REG_MAPPED：将Host内存映射注册为Device可访问的内存地址，再配合调用[aclrtHostGetDevicePointer](#aclrtHostGetDevicePointer)接口获取映射后的Device内存地址。通过aclrtMallocHost或aclrtMallocHostWithCfg（vaFlag为0）申请的Host内存，注册后不保证Host与Device的虚拟地址一致，如需两端同址，请在调用aclrtMallocHostWithCfg申请内存时将vaFlag设为1。<br>  - ACL_HOST_REG_IOMEMORY：将Host上第三方PCIe设备的IO space(寄存器、缓存)映射注册为Device可访问，包括读写。使用该宏时不支持锁页内存，因此该宏不能与ACL_HOST_REG_PINNED组合使用。预留选项，当前不支持。<br>  - ACL_HOST_REG_READONLY：Host内存映射注册为Device只读。<br>  - ACL_HOST_REG_PINNED：将Host非锁页内存注册为锁页内存。Host非锁页内存可通过C/C++标准库函数（如malloc、calloc、new）或默认的mmap系统调用等方式申请。该宏仅适用于Host非锁页内存；若传入Host锁页内存，接口将返回错误。<br><br>宏定义如下：<br>#define ACL_HOST_REG_MAPPED 0x2UL<br>#define ACL_HOST_REG_IOMEMORY 0x4UL<br>#define ACL_HOST_REG_READONLY 0x8UL<br>#define ACL_HOST_REG_PINNED 0x10000000UL |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostGetDevicePointer"></a>

## aclrtHostGetDevicePointer

```c
aclError aclrtHostGetDevicePointer(void *pHost, void **pDevice, uint32_t flag)
```

### 产品支持情况

<!-- npu="960" id84474 -->
- Ascend 960DT系列产品：支持
<!-- end id84474 -->
<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：不支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：不支持
<!-- end id6 -->
<!-- npu="IPV350" id7 -->
- IPV350：不支持
<!-- end id7 -->
<!-- npu="5162A" id5007 -->
- Hisilicon5162A：不支持
<!-- end id5007 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id7 -->

### 功能说明

获取由aclrtHostRegister或aclrtHostRegisterV2接口注册映射的Device内存地址。映射后的Device内存地址不能用于内存操作，例如内存复制。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| pHost | 输入 | 通过aclrtHostRegister或aclrtHostRegisterV2接口注册映射的Host内存地址。 |
| pDevice | 输出 | Host内存映射成的Device内存地址。 |
| flag | 输入 | 预留参数，当前固定配置为0。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostMemMapCapabilities"></a>

## aclrtHostMemMapCapabilities

```c
aclError aclrtHostMemMapCapabilities(uint32_t deviceId, aclrtHacType hacType, aclrtHostMemMapCapability *capabilities)
```

### 产品支持情况

<!-- npu="960" id84475 -->
- Ascend 960DT系列产品：支持
<!-- end id84475 -->
<!-- npu="950" id561 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id561 -->
<!-- npu="A3" id562 -->
- Atlas A3系列产品：支持
<!-- end id562 -->
<!-- npu="910b" id563 -->
- Atlas A2系列产品：支持
<!-- end id563 -->
<!-- npu="310b" id564 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id564 -->
<!-- npu="310p" id565 -->
- Atlas推理系列产品：支持
<!-- end id565 -->
<!-- npu="910" id566 -->
- Atlas训练系列产品：支持
<!-- end id566 -->
<!-- npu="IPV350" id567 -->
- IPV350：不支持
<!-- end id567 -->
<!-- npu="5162A" id5008 -->
- Hisilicon5162A：不支持
<!-- end id5008 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id8 -->

### 功能说明

查询指定的硬件加速器是否支持访问通过[aclrtHostRegister](#aclrtHostRegister)接口注册的内存。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceId | 输入 | Device ID。<br>用户调用[aclrtGetDeviceCount](04_device_management.md#aclrtGetDeviceCount)接口获取可用的Device数量后，这个Device ID的取值范围：[0, (可用的Device数量-1)] |
| hacType | 输入 | HAC（Hardware Accelerator Controller，硬件加速控制器）类型。类型定义请参见[aclrtHacType](25-02_Enumerations.md#aclrtHacType)。 |
| capabilities | 输出 | 是否支持访问通过aclrtHostRegister接口注册的内存。类型定义请参见[aclrtHostMemMapCapability](25-02_Enumerations.md#aclrtHostMemMapCapability)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostUnregister"></a>

## aclrtHostUnregister

```c
aclError aclrtHostUnregister(void *ptr)
```

### 产品支持情况

<!-- npu="960" id84476 -->
- Ascend 960DT系列产品：支持
<!-- end id84476 -->
<!-- npu="950" id1898 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1898 -->
<!-- npu="A3" id1899 -->
- Atlas A3系列产品：支持
<!-- end id1899 -->
<!-- npu="910b" id1900 -->
- Atlas A2系列产品：支持
<!-- end id1900 -->
<!-- npu="310b" id1901 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1901 -->
<!-- npu="310p" id1902 -->
- Atlas推理系列产品：不支持
<!-- end id1902 -->
<!-- npu="910" id1903 -->
- Atlas训练系列产品：不支持
<!-- end id1903 -->
<!-- npu="IPV350" id1904 -->
- IPV350：不支持
<!-- end id1904 -->
<!-- npu="5162A" id5009 -->
- Hisilicon5162A：不支持
<!-- end id5009 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id9 -->

### 功能说明

取消注册Host内存。

本接口与[aclrtHostRegister](#aclrtHostRegister)或[aclrtHostRegisterV2](#aclrtHostRegisterV2)接口成对使用。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| ptr | 输入 | Host侧内存地址。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtHostGetDevicePointerAddrRange"></a>

## aclrtHostGetDevicePointerAddrRange

```c
aclError aclrtHostGetDevicePointerAddrRange(aclrtAddrRange *addrRange, uint32_t *count)
```

### 产品支持情况

<!-- npu="960" id84477 -->
- Ascend 960DT系列产品：不支持
<!-- end id84477 -->
<!-- npu="950" id974 -->
- Ascend 950PR系列产品：支持
- Ascend 950DT系列产品：不支持
<!-- end id974 -->
<!-- npu="A3" id975 -->
- Atlas A3系列产品：支持
<!-- end id975 -->
<!-- npu="910b" id976 -->
- Atlas A2系列产品：支持
<!-- end id976 -->
<!-- npu="310b" id977 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id977 -->
<!-- npu="310p" id978 -->
- Atlas推理系列产品：不支持
<!-- end id978 -->
<!-- npu="910" id979 -->
- Atlas训练系列产品：不支持
<!-- end id979 -->
<!-- npu="IPV350" id980 -->
- IPV350：不支持
<!-- end id980 -->
<!-- npu="5162A" id5010 -->
- Hisilicon5162A：不支持
<!-- end id5010 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-02_host_memory_management_res.md#id10 -->

### 功能说明

获取Host内存映射成的Device内存地址的地址范围。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| addrRange | 输出 | 地址范围数组，由调用方分配内存。<br>类型定义请参见[aclrtAddrRange](25-04_Structs.md#aclrtAddrRange)。 |
| count | 输入/输出 | addrRange非空时作为输入，表示addrRange数组的长度; addrRange为空时作为输出，表示实际返回的数组长度。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<!-- npu="A3" id5011 -->
### 约束说明

对于Atlas A3系列产品，本接口仅支持PCIe（Peripheral Component Interconnect Express，高速外围组件互连）互连形态的设备。
<!-- end id5011 -->
