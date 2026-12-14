# Operations

包含 create、set、get、destroy 等操作接口的数据类型。

<br>

- [aclDataBuffer](#aclDataBuffer)
    - [aclCreateDataBuffer](#aclCreateDataBuffer)
    - [aclDestroyDataBuffer](#aclDestroyDataBuffer)
    - [aclGetDataBufferAddr](#aclGetDataBufferAddr)
    - [aclGetDataBufferSize（废弃）](#aclGetDataBufferSize)
    - [aclGetDataBufferSizeV2](#aclGetDataBufferSizeV2)
    - [aclUpdateDataBuffer](#aclUpdateDataBuffer)
- [aclprofConfig](#aclprofConfig)
    - [aclprofCreateConfig](#aclprofCreateConfig)
    - [aclprofDestroyConfig](#aclprofDestroyConfig)
- [aclprofStepInfo](#aclprofStepInfo)
    - [aclprofCreateStepInfo](#aclprofCreateStepInfo)
    - [aclprofDestroyStepInfo](#aclprofDestroyStepInfo)
- [aclprofSubscribeConfig](#aclprofSubscribeConfig)
    - [aclprofCreateSubscribeConfig](#aclprofCreateSubscribeConfig)
    - [aclprofDestroySubscribeConfig](#aclprofDestroySubscribeConfig)
- [aclrtAllocatorDesc](#aclrtAllocatorDesc)
    - [aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)
    - [aclrtAllocatorDestroyDesc](#aclrtAllocatorDestroyDesc)
    - [aclrtAllocatorSetObjToDesc](#aclrtAllocatorSetObjToDesc)
    - [aclrtAllocatorSetAllocFuncToDesc](#aclrtAllocatorSetAllocFuncToDesc)
    - [aclrtAllocatorSetAllocAdviseFuncToDesc](#aclrtAllocatorSetAllocAdviseFuncToDesc)
    - [aclrtAllocatorSetFreeFuncToDesc](#aclrtAllocatorSetFreeFuncToDesc)
    - [aclrtAllocatorSetGetAddrFromBlockFuncToDesc](#aclrtAllocatorSetGetAddrFromBlockFuncToDesc)
- [aclrtStreamConfigHandle](#aclrtStreamConfigHandle)
    - [aclrtCreateStreamConfigHandle](#aclrtCreateStreamConfigHandle)
    - [aclrtDestroyStreamConfigHandle](#aclrtDestroyStreamConfigHandle)
- [acltdtDataItem](#acltdtDataItem)
    - [acltdtCreateDataItem](#acltdtCreateDataItem)
    - [acltdtDestroyDataItem](#acltdtDestroyDataItem)
    - [acltdtGetTensorTypeFromItem](#acltdtGetTensorTypeFromItem)
    - [acltdtGetDataTypeFromItem](#acltdtGetDataTypeFromItem)
    - [acltdtGetDataAddrFromItem](#acltdtGetDataAddrFromItem)
    - [acltdtGetDataSizeFromItem](#acltdtGetDataSizeFromItem)
    - [acltdtGetDimNumFromItem](#acltdtGetDimNumFromItem)
    - [acltdtGetDimsFromItem](#acltdtGetDimsFromItem)
- [acltdtDataset](#acltdtDataset)
    - [acltdtCreateDataset](#acltdtCreateDataset)
    - [acltdtDestroyDataset](#acltdtDestroyDataset)
    - [acltdtGetDataItem](#acltdtGetDataItem)
    - [acltdtAddDataItem](#acltdtAddDataItem)
    - [acltdtGetDatasetSize](#acltdtGetDatasetSize)
    - [acltdtGetDatasetName](#acltdtGetDatasetName)
- [acltdtQueueAttr](#acltdtQueueAttr)
    - [acltdtCreateQueueAttr](#acltdtCreateQueueAttr)
    - [acltdtDestroyQueueAttr](#acltdtDestroyQueueAttr)
    - [acltdtSetQueueAttr](#acltdtSetQueueAttr)
    - [acltdtGetQueueAttr](#acltdtGetQueueAttr)
- [acltdtQueueRoute](#acltdtQueueRoute)
    - [acltdtCreateQueueRoute](#acltdtCreateQueueRoute)
    - [acltdtDestroyQueueRoute](#acltdtDestroyQueueRoute)
    - [acltdtGetQueueRouteParam](#acltdtGetQueueRouteParam)
- [acltdtQueueRouteList](#acltdtQueueRouteList)
    - [acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)
    - [acltdtDestroyQueueRouteList](#acltdtDestroyQueueRouteList)
    - [acltdtAddQueueRoute](#acltdtAddQueueRoute)
    - [acltdtGetQueueRoute](#acltdtGetQueueRoute)
    - [acltdtGetQueueRouteNum](#acltdtGetQueueRouteNum)
- [acltdtQueueRouteQueryInfo](#acltdtQueueRouteQueryInfo)
    - [acltdtCreateQueueRouteQueryInfo](#acltdtCreateQueueRouteQueryInfo)
    - [acltdtDestroyQueueRouteQueryInfo](#acltdtDestroyQueueRouteQueryInfo)
    - [acltdtSetQueueRouteQueryInfo](#acltdtSetQueueRouteQueryInfo)

<br>

<a class="method_anchor" id="aclDataBuffer"></a>

## aclDataBuffer

- **[aclCreateDataBuffer](#aclCreateDataBuffer)**

- **[aclDestroyDataBuffer](#aclDestroyDataBuffer)**

- **[aclGetDataBufferAddr](#aclGetDataBufferAddr)**

- **[aclGetDataBufferSize（废弃）](#aclGetDataBufferSize)**

- **[aclGetDataBufferSizeV2](#aclGetDataBufferSizeV2)**

- **[aclUpdateDataBuffer](#aclUpdateDataBuffer)**

<br>

<a class="method_anchor" id="aclCreateDataBuffer"></a>

## aclCreateDataBuffer

```c
aclDataBuffer *aclCreateDataBuffer(void *data, size_t size)
```

### 产品支持情况

<!-- npu="960" id5051 -->
- Ascend 960DT系列产品：支持
<!-- end id5051 -->
<!-- npu="950" id3459 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3459 -->
<!-- npu="A3" id3460 -->
- Atlas A3系列产品：支持
<!-- end id3460 -->
<!-- npu="910b" id3461 -->
- Atlas A2系列产品：支持
<!-- end id3461 -->
<!-- npu="310b" id3462 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3462 -->
<!-- npu="310p" id3463 -->
- Atlas推理系列产品：支持
<!-- end id3463 -->
<!-- npu="910" id3464 -->
- Atlas训练系列产品：支持
<!-- end id3464 -->
<!-- npu="IPV350" id3465 -->
- IPV350：支持
<!-- end id3465 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：不支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id1 -->

### 功能说明

创建aclDataBuffer类型的数据，该数据类型用于描述内存地址、大小等内存信息。

如需销毁aclDataBuffer类型的数据，请参见[aclDestroyDataBuffer](#aclDestroyDataBuffer)。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| data | 输入 | 存放数据内存地址的指针。data参数支持传入nullptr，表示创建一个空的数据类型，此时size参数值必须设置为0。<br>该内存需由用户自行管理，调用[aclrtMalloc](11-01_device_memory_malloc_and_free.md#aclrtMalloc)接口/[aclrtFree](11-01_device_memory_malloc_and_free.md#aclrtFree)接口申请/释放内存，或调用[aclrtMallocHost](11-02_host_memory_management.md#aclrtMallocHost)接口/[aclrtFreeHost](11-02_host_memory_management.md#aclrtFreeHost)接口申请/释放内存。 |
| size | 输入 | 内存大小，单位Byte。<br>如果用户需要使用空tensor，则在申请内存时，内存大小最小为1Byte，以保障后续业务正常运行。 |

### 返回值说明

返回aclDataBuffer类型的指针。

<br>

<a class="method_anchor" id="aclDestroyDataBuffer"></a>

## aclDestroyDataBuffer

```c
aclError aclDestroyDataBuffer(const aclDataBuffer *dataBuffer)
```

### 产品支持情况

<!-- npu="960" id5052 -->
- Ascend 960DT系列产品：支持
<!-- end id5052 -->
<!-- npu="950" id2003 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2003 -->
<!-- npu="A3" id2004 -->
- Atlas A3系列产品：支持
<!-- end id2004 -->
<!-- npu="910b" id2005 -->
- Atlas A2系列产品：支持
<!-- end id2005 -->
<!-- npu="310b" id2006 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2006 -->
<!-- npu="310p" id2007 -->
- Atlas推理系列产品：支持
<!-- end id2007 -->
<!-- npu="910" id2008 -->
- Atlas训练系列产品：支持
<!-- end id2008 -->
<!-- npu="IPV350" id2009 -->
- IPV350：支持
<!-- end id2009 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：不支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id2 -->

### 功能说明

销毁通过[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建的aclDataBuffer类型的数据。

此处仅销毁aclDataBuffer类型的数据，调用[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建aclDataBuffer类型数据时传入的data的内存需由用户自行释放。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataBuffer | 输入 | 待销毁的aclDataBuffer类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclGetDataBufferAddr"></a>

## aclGetDataBufferAddr

```c
void *aclGetDataBufferAddr(const aclDataBuffer *dataBuffer)
```

### 产品支持情况

<!-- npu="960" id5053 -->
- Ascend 960DT系列产品：支持
<!-- end id5053 -->
<!-- npu="950" id3319 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3319 -->
<!-- npu="A3" id3320 -->
- Atlas A3系列产品：支持
<!-- end id3320 -->
<!-- npu="910b" id3321 -->
- Atlas A2系列产品：支持
<!-- end id3321 -->
<!-- npu="310b" id3322 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3322 -->
<!-- npu="310p" id3323 -->
- Atlas推理系列产品：支持
<!-- end id3323 -->
<!-- npu="910" id3324 -->
- Atlas训练系列产品：支持
<!-- end id3324 -->
<!-- npu="IPV350" id3325 -->
- IPV350：支持
<!-- end id3325 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：不支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id3 -->

### 功能说明

获取aclDataBuffer类型中的数据的内存地址。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataBuffer | 输入 | aclDataBuffer类型的指针。<br>需提前调用[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建aclDataBuffer类型的数据。 |

### 返回值说明

返回aclDataBuffer类型中的数据的内存地址。

<br>

<a class="method_anchor" id="aclGetDataBufferSize"></a>

## aclGetDataBufferSize（废弃）

```c
uint32_t aclGetDataBufferSize(const aclDataBuffer *dataBuffer)
```

**须知：aclGetDataBufferSize接口在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[aclGetDataBufferSizeV2](#aclGetDataBufferSizeV2)接口。**

### 产品支持情况

<!-- npu="960" id5054 -->
- Ascend 960DT系列产品：支持
<!-- end id5054 -->
<!-- npu="950" id3158 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3158 -->
<!-- npu="A3" id3159 -->
- Atlas A3系列产品：支持
<!-- end id3159 -->
<!-- npu="910b" id3160 -->
- Atlas A2系列产品：支持
<!-- end id3160 -->
<!-- npu="310b" id3161 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3161 -->
<!-- npu="310p" id3162 -->
- Atlas推理系列产品：支持
<!-- end id3162 -->
<!-- npu="910" id3163 -->
- Atlas训练系列产品：支持
<!-- end id3163 -->
<!-- npu="IPV350" id3164 -->
- IPV350：支持
<!-- end id3164 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：不支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id4 -->

### 功能说明

获取aclDataBuffer类型中数据的内存大小，单位Byte。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataBuffer | 输入 | aclDataBuffer类型的指针。<br>需提前调用[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建aclDataBuffer类型的数据。 |

### 返回值说明

aclDataBuffer类型中数据的内存大小。

<br>

<a class="method_anchor" id="aclGetDataBufferSizeV2"></a>

## aclGetDataBufferSizeV2

```c
size_t aclGetDataBufferSizeV2(const aclDataBuffer *dataBuffer)
```

### 产品支持情况

<!-- npu="960" id5055 -->
- Ascend 960DT系列产品：支持
<!-- end id5055 -->
<!-- npu="950" id1597 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1597 -->
<!-- npu="A3" id1598 -->
- Atlas A3系列产品：支持
<!-- end id1598 -->
<!-- npu="910b" id1599 -->
- Atlas A2系列产品：支持
<!-- end id1599 -->
<!-- npu="310b" id1600 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1600 -->
<!-- npu="310p" id1601 -->
- Atlas推理系列产品：支持
<!-- end id1601 -->
<!-- npu="910" id1602 -->
- Atlas训练系列产品：支持
<!-- end id1602 -->
<!-- npu="IPV350" id1603 -->
- IPV350：支持
<!-- end id1603 -->
<!-- npu="5162A" id5005 -->
- Hisilicon5162A：不支持
<!-- end id5005 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id5 -->

### 功能说明

获取aclDataBuffer类型中数据的内存大小，单位Byte。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataBuffer | 输入 | aclDataBuffer类型的指针。<br>需提前调用[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建aclDataBuffer类型的数据。 |

### 返回值说明

aclDataBuffer类型中数据的内存大小。

<br>

<a class="method_anchor" id="aclUpdateDataBuffer"></a>

## aclUpdateDataBuffer

```c
aclError aclUpdateDataBuffer(aclDataBuffer *dataBuffer, void *data, size_t size)
```

### 产品支持情况

<!-- npu="960" id5056 -->
- Ascend 960DT系列产品：支持
<!-- end id5056 -->
<!-- npu="950" id2535 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2535 -->
<!-- npu="A3" id2536 -->
- Atlas A3系列产品：支持
<!-- end id2536 -->
<!-- npu="910b" id2537 -->
- Atlas A2系列产品：支持
<!-- end id2537 -->
<!-- npu="310b" id2538 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2538 -->
<!-- npu="310p" id2539 -->
- Atlas推理系列产品：支持
<!-- end id2539 -->
<!-- npu="910" id2540 -->
- Atlas训练系列产品：支持
<!-- end id2540 -->
<!-- npu="IPV350" id2541 -->
- IPV350：不支持
<!-- end id2541 -->
<!-- npu="5162A" id5006 -->
- Hisilicon5162A：不支持
<!-- end id5006 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id6 -->

### 功能说明

更新aclDataBuffer中数据的内存及大小。

更新aclDataBuffer后，之前aclDataBuffer中存放数据的内存如果不使用，需及时释放，否则可能会导致内存泄漏。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataBuffer | 输入 | aclDataBuffer类型的指针。<br>需提前调用[aclCreateDataBuffer](#aclCreateDataBuffer)接口创建aclDataBuffer类型的数据。<br>该内存需由用户自行管理，调用[aclrtMalloc](11-01_device_memory_malloc_and_free.md#aclrtMalloc)接口/[aclrtFree](11-01_device_memory_malloc_and_free.md#aclrtFree)接口申请/释放内存，或调用[aclrtMallocHost](11-02_host_memory_management.md#aclrtMallocHost)接口/[aclrtFreeHost](11-02_host_memory_management.md#aclrtFreeHost)接口申请/释放内存。 |
| data | 输入 | 存放数据内存地址的指针。 |
| size | 输入 | 内存大小，单位Byte。<br>如果用户需要使用空tensor，则在申请内存时，内存大小最小为1Byte，以保障后续业务正常运行。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclprofConfig"></a>

## aclprofConfig

- **[aclprofCreateConfig](#aclprofCreateConfig)**

- **[aclprofDestroyConfig](#aclprofDestroyConfig)**

<br>

<a class="method_anchor" id="aclprofCreateConfig"></a>

## aclprofCreateConfig

```c
aclprofConfig *aclprofCreateConfig(uint32_t *deviceIdList, uint32_t deviceNums, aclprofAicoreMetrics aicoreMetrics, const aclprofAicoreEvents *aicoreEvents, uint64_t dataTypeConfig)
```

### 产品支持情况

<!-- npu="960" id6001 -->
- Ascend 960DT系列产品：支持
<!-- end id6001 -->
<!-- npu="950" id2724 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2724 -->
<!-- npu="A3" id2725 -->
- Atlas A3系列产品：支持
<!-- end id2725 -->
<!-- npu="910b" id2726 -->
- Atlas A2系列产品：支持
<!-- end id2726 -->
<!-- npu="310b" id2727 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2727 -->
<!-- npu="310p" id2728 -->
- Atlas推理系列产品：支持
<!-- end id2728 -->
<!-- npu="910" id2729 -->
- Atlas训练系列产品：支持
<!-- end id2729 -->
<!-- npu="IPV350" id2730 -->
- IPV350：不支持
<!-- end id2730 -->
<!-- npu="5162A" id5007 -->
- Hisilicon5162A：不支持
<!-- end id5007 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id44 -->

### 功能说明

创建aclprofConfig类型的数据，表示创建Profiling配置数据。

aclprofConfig类型数据可以只创建一次、多处使用，用户需要保证数据的一致性和准确性。

如需销毁aclprofConfig类型的数据，请参见[aclprofDestroyConfig](#aclprofDestroyConfig)。

### 约束说明

- 使用aclprofDestroyConfig接口销毁aclprofConfig类型的数据，如不销毁会导致内存未被释放。

- 与[aclprofDestroyConfig](#aclprofDestroyConfig)接口配对使用，先调用aclprofCreateConfig接口再调用aclprofDestroyConfig接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| deviceIdList | 输入 | Device ID列表。须根据实际环境的Device ID配置。|
| deviceNums | 输入 | Device的个数。需由用户保证deviceIdList中的Device个数与deviceNums参数值一致，否则可能会导致后续业务异常。 |
| aicoreMetrics | 输入 | 表示AI Core性能指标采集项。请参见[aclprofAicoreMetrics](25-02_Enumerations.md#aclprofAicoreMetrics)。 |
| aicoreEvents | 输入 | 表示AI Core事件，目前配置为NULL。 |
| dataTypeConfig | 输入 | 用户选择如下多个宏进行逻辑或（例如：ACL_PROF_ACL_API \| ACL_PROF_AICORE_METRICS），作为dataTypeConfig参数值。每个宏表示某一类性能数据，详细说明如下：<br><br>  - ACL_PROF_ACL_API：表示采集接口的性能数据，包括Host与Device之间、Device间的同步异步内存复制时延等。<br>  - ACL_PROF_TASK_TIME：采集算子下发耗时、算子执行耗时数据以及算子基本信息数据，提供更全面的性能分析数据。<br>  - ACL_PROF_TASK_TIME_L0：采集算子下发耗时、算子执行耗时数据。与ACL_PROF_TASK_TIME和ACL_PROF_TASK_TIME_L2相比，由于不采集算子基本信息数据，采集时性能开销较小，可更精准统计相关耗时数据。<br>  - ACL_PROF_TASK_TIME_L2：采集算子下发耗时、算子执行耗时数据、算子基本信息数据（包括attr），提供更全面的性能分析数据。<br>  - ACL_PROF_GE_API_L0：采集动态Shape算子在Host调度主要阶段的耗时数据，可更精准统计相关耗时数据。<br>  - ACL_PROF_GE_API_L1：采集动态Shape算子在Host调度阶段更细粒度的耗时数据，提供更全面的性能分析数据。<br>  - ACL_PROF_OP_ATTR：控制采集算子的属性信息，当前仅支持aclnn算子。<br>  - ACL_PROF_AICORE_METRICS：表示采集AI Core性能指标数据，逻辑或时必须包括该宏，aicoreMetrics入参处配置的性能指标采集项才有效。<br>  - ACL_PROF_TASK_MEMORY：控制CANN算子的内存占用情况采集开关，用于优化内存使用。单算子场景下，按照GE组件维度和算子维度采集算子内存大小及生命周期信息（单算子API执行方式不采集GE组件内存）；静态图和静态子图场景下，在算子编译阶段按照算子维度采集算子内存大小及生命周期信息。<br>  - ACL_PROF_AICPU：表示采集AI CPU任务的开始、结束数据。<br>  - ACL_PROF_L2CACHE：表示采集L2 Cache数据和TLB页表缓存命中率。<br>  - ACL_PROF_HCCL_TRACE：控制通信数据采集开关。<br>  - ACL_PROF_MSPROFTX：获取用户和上层框架程序输出的性能数据。可在采集进程内（aclprofStart接口、aclprofStop接口之间）调用msproftx扩展接口或mstx接口开启记录应用程序执行期间特定事件发生的时间跨度，并写入性能数据文件，再使用msprof工具解析该文件，并导出展示性能分析数据。<br>  - ACL_PROF_TRAINING_TRACE：控制迭代轨迹数据采集开关；打开ACL_PROF_TASK_TIME开关时工具默认同时打开该开关。<br>  - ACL_PROF_RUNTIME_API：控制runtime api性能数据采集开关。<br>  - ACL_PROF_API_STATS：控制acl api的统计开关，打开此开关后，profiling会启用在线分析模式，统计acl api的性能数据。该模式下，其他开关无效。<br/>  - ACL_PROF_AICORE_SHAPE：CANN层算子的Shape数据采集开关，须配置ACL_PROF_TASK_TIME_L0。 |

<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id51 -->

### 返回值说明

- 返回aclprofConfig类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="aclprofDestroyConfig"></a>

## aclprofDestroyConfig

```c
aclError aclprofDestroyConfig(const aclprofConfig *profilerConfig)
```

### 产品支持情况

<!-- npu="960" id5101 -->
- Ascend 960DT系列产品：支持
<!-- end id5101 -->
<!-- npu="950" id211 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id211 -->
<!-- npu="A3" id212 -->
- Atlas A3系列产品：支持
<!-- end id212 -->
<!-- npu="910b" id213 -->
- Atlas A2系列产品：支持
<!-- end id213 -->
<!-- npu="310b" id214 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id214 -->
<!-- npu="310p" id215 -->
- Atlas推理系列产品：支持
<!-- end id215 -->
<!-- npu="910" id216 -->
- Atlas训练系列产品：支持
<!-- end id216 -->
<!-- npu="IPV350" id217 -->
- IPV350：不支持
<!-- end id217 -->
<!-- npu="5162A" id5008 -->
- Hisilicon5162A：不支持
<!-- end id5008 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id45 -->

### 功能说明

销毁通过[aclprofCreateConfig](#aclprofCreateConfig)接口创建的aclprofConfig类型的数据。

### 约束说明

- 与[aclprofCreateConfig](#aclprofCreateConfig)接口配对使用，先调用aclprofCreateConfig接口再调用aclprofDestroyConfig接口。
- 同一aclprofConfig指针重复调用aclprofDestroyConfig接口，会出现重复释放内存的报错。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| profilerConfig | 输入 | 待销毁的aclprofConfig类型的指针。类型定义请参见[aclprofConfig](#aclprofConfig)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclprofStepInfo"></a>

## aclprofStepInfo

- **[aclprofCreateStepInfo](#aclprofCreateStepInfo)**

- **[aclprofDestroyStepInfo](#aclprofDestroyStepInfo)**

<br>

<a class="method_anchor" id="aclprofCreateStepInfo"></a>

## aclprofCreateStepInfo

```c
aclprofStepInfo* aclprofCreateStepInfo()
```

### 产品支持情况

<!-- npu="960" id5102 -->
- Ascend 960DT系列产品：支持
<!-- end id5102 -->
<!-- npu="950" id1863 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1863 -->
<!-- npu="A3" id1864 -->
- Atlas A3系列产品：支持
<!-- end id1864 -->
<!-- npu="910b" id1865 -->
- Atlas A2系列产品：支持
<!-- end id1865 -->
<!-- npu="310b" id1866 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1866 -->
<!-- npu="310p" id1867 -->
- Atlas推理系列产品：支持
<!-- end id1867 -->
<!-- npu="910" id1868 -->
- Atlas训练系列产品：支持
<!-- end id1868 -->
<!-- npu="IPV350" id1869 -->
- IPV350：不支持
<!-- end id1869 -->
<!-- npu="5162A" id5009 -->
- Hisilicon5162A：不支持
<!-- end id5009 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id46 -->

### 功能说明

创建aclprofStepInfo对象，用于描述迭代信息。

### 约束说明

- 使用aclprofDestroyStepInfo接口销毁aclprofStepInfo类型的数据，如不销毁会导致内存未被释放。
- 与[aclprofDestroyStepInfo](#aclprofDestroyStepInfo)接口配对使用，先调用aclprofCreateStepInfo接口再调用aclprofDestroyStepInfo接口。

### 返回值说明

- 返回aclprofStepInfo类型的指针，表示成功。
- 返回nullptr，表示失败。

> **说明：**
>同一个aclprofStepInfo对象、同一个tag只能设置一次，否则Profiling解析会出错。

<br>

<a class="method_anchor" id="aclprofDestroyStepInfo"></a>

## aclprofDestroyStepInfo

```c
void aclprofDestroyStepInfo(aclprofStepInfo* stepInfo)
```

### 产品支持情况

<!-- npu="960" id5103 -->
- Ascend 960DT系列产品：支持
<!-- end id5103 -->
<!-- npu="950" id351 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id351 -->
<!-- npu="A3" id352 -->
- Atlas A3系列产品：支持
<!-- end id352 -->
<!-- npu="910b" id353 -->
- Atlas A2系列产品：支持
<!-- end id353 -->
<!-- npu="310b" id354 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id354 -->
<!-- npu="310p" id355 -->
- Atlas推理系列产品：支持
<!-- end id355 -->
<!-- npu="910" id356 -->
- Atlas训练系列产品：支持
<!-- end id356 -->
<!-- npu="IPV350" id357 -->
- IPV350：不支持
<!-- end id357 -->
<!-- npu="5162A" id5010 -->
- Hisilicon5162A：不支持
<!-- end id5010 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id47 -->

### 功能说明

销毁通过[aclprofCreateStepInfo](#aclprofCreateStepInfo)接口创建的aclprofStepInfo类型的数据。

### 约束说明

- 与[aclprofCreateStepInfo](#aclprofCreateStepInfo)接口配对使用，先调用aclprofCreateStepInfo接口再调用aclprofDestroyStepInfo接口。
- 同一aclprofStepInfo数据重复调用aclprofDestroyStepInfo接口，会出现重复释放内存的报错。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| stepInfo | 输入 | 指定迭代信息。需提前调用[aclprofCreateStepInfo](#aclprofCreateStepInfo)接口创建[aclprofStepInfo](#aclprofStepInfo)类型的数据。 |

<br>

<a class="method_anchor" id="aclprofSubscribeConfig"></a>

## aclprofSubscribeConfig

- **[aclprofCreateSubscribeConfig](#aclprofCreateSubscribeConfig)**

- **[aclprofDestroySubscribeConfig](#aclprofDestroySubscribeConfig)**

<br>

<a class="method_anchor" id="aclprofCreateSubscribeConfig"></a>

## aclprofCreateSubscribeConfig

```c
aclprofSubscribeConfig *aclprofCreateSubscribeConfig(int8_t timeInfoSwitch, aclprofAicoreMetrics aicoreMetrics, void *fd)
```

### 产品支持情况

<!-- npu="960" id5104 -->
- Ascend 960DT系列产品：支持
<!-- end id5104 -->
<!-- npu="950" id43 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id43 -->
<!-- npu="A3" id44 -->
- Atlas A3系列产品：支持
<!-- end id44 -->
<!-- npu="910b" id45 -->
- Atlas A2系列产品：支持
<!-- end id45 -->
<!-- npu="310b" id46 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id46 -->
<!-- npu="310p" id47 -->
- Atlas推理系列产品：支持
<!-- end id47 -->
<!-- npu="910" id48 -->
- Atlas训练系列产品：支持
<!-- end id48 -->
<!-- npu="IPV350" id49 -->
- IPV350：不支持
<!-- end id49 -->
<!-- npu="5162A" id5011 -->
- Hisilicon5162A：不支持
<!-- end id5011 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id48 -->
### 功能说明

创建aclprofSubscribeConfig类型的数据，表示创建订阅配置信息。

如需销毁aclprofSubscribeConfig类型的数据，请参见[aclprofDestroySubscribeConfig](#aclprofDestroySubscribeConfig)。

### 约束说明

- 使用aclprofDestroySubscribeConfig接口销毁aclprofSubscribeConfig类型的数据，如不销毁会导致内存未被释放。

- 与[aclprofDestroySubscribeConfig](#aclprofDestroySubscribeConfig)接口配对使用，先调用aclprofCreateSubscribeConfig接口再调用aclprofDestroySubscribeConfig接口。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| timeInfoSwitch | 输入 | 是否采集网络模型中算子的性能数据：<br><br>  - 1：采集<br>  - 0：不采集<br><br>类型定义请参见[aclprofSubscribeConfig](#aclprofSubscribeConfig)和[aclprofAicoreMetrics](25-02_Enumerations.md#aclprofAicoreMetrics)。 |
| aicoreMetrics | 输入 | 表示AI Core性能指标采集项。<br> 说明： 订阅接口目前仅提供算子耗时统计的功能，暂时不支持AicoreMetrics采集功能。<br>取值详见[aclprofAicoreMetrics](25-02_Enumerations.md#aclprofAicoreMetrics)。 |
| fd | 输入 | 用户创建的管道写指针。<br>用户在调用aclprofModelUnSubscribe接口后，系统内部会在数据发送结束后，关闭该模型的管道写指针。 |

### 返回值说明

- 返回aclprofSubscribeConfig类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="aclprofDestroySubscribeConfig"></a>

## aclprofDestroySubscribeConfig

```c
aclError aclprofDestroySubscribeConfig(const aclprofSubscribeConfig *profSubscribeConfig)
```

### 产品支持情况

<!-- npu="960" id5105 -->
- Ascend 960DT系列产品：支持
<!-- end id5105 -->
<!-- npu="950" id1744 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1744 -->
<!-- npu="A3" id1745 -->
- Atlas A3系列产品：支持
<!-- end id1745 -->
<!-- npu="910b" id1746 -->
- Atlas A2系列产品：支持
<!-- end id1746 -->
<!-- npu="310b" id1747 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1747 -->
<!-- npu="310p" id1748 -->
- Atlas推理系列产品：支持
<!-- end id1748 -->
<!-- npu="910" id1749 -->
- Atlas训练系列产品：支持
<!-- end id1749 -->
<!-- npu="IPV350" id1750 -->
- IPV350：不支持
<!-- end id1750 -->
<!-- npu="5162A" id5012 -->
- Hisilicon5162A：不支持
<!-- end id5012 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id49 -->

### 功能说明

销毁通过[aclprofCreateSubscribeConfig](#aclprofCreateSubscribeConfig)接口创建的aclprofSubscribeConfig类型的数据。

### 约束说明

- 与[aclprofCreateSubscribeConfig](#aclprofCreateSubscribeConfig)接口配对使用，先调用aclprofCreateSubscribeConfig接口再调用aclprofDestroySubscribeConfig接口。
- 同一aclprofSubscribeConfig指针重复调用aclprofDestroySubscribeConfig接口，会出现重复释放内存的报错。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| profSubscribeConfig | 输入 | 待销毁的aclprofSubscribeConfig类型的指针。类型定义请参见[aclprofSubscribeConfig](#aclprofSubscribeConfig)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtAllocatorDesc"></a>

## aclrtAllocatorDesc

- **[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)**

- **[aclrtAllocatorDestroyDesc](#aclrtAllocatorDestroyDesc)**

- **[aclrtAllocatorSetObjToDesc](#aclrtAllocatorSetObjToDesc)**

- **[aclrtAllocatorSetAllocFuncToDesc](#aclrtAllocatorSetAllocFuncToDesc)**

- **[aclrtAllocatorSetAllocAdviseFuncToDesc](#aclrtAllocatorSetAllocAdviseFuncToDesc)**

- **[aclrtAllocatorSetFreeFuncToDesc](#aclrtAllocatorSetFreeFuncToDesc)**

- **[aclrtAllocatorSetGetAddrFromBlockFuncToDesc](#aclrtAllocatorSetGetAddrFromBlockFuncToDesc)**

<br>

<a class="method_anchor" id="aclrtAllocatorCreateDesc"></a>

## aclrtAllocatorCreateDesc

```c
aclrtAllocatorDesc aclrtAllocatorCreateDesc()
```

### 产品支持情况

<!-- npu="960" id5063 -->
- Ascend 960DT系列产品：支持
<!-- end id5063 -->
<!-- npu="950" id1534 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1534 -->
<!-- npu="A3" id1535 -->
- Atlas A3系列产品：支持
<!-- end id1535 -->
<!-- npu="910b" id1536 -->
- Atlas A2系列产品：支持
<!-- end id1536 -->
<!-- npu="310b" id1537 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1537 -->
<!-- npu="310p" id1538 -->
- Atlas推理系列产品：支持
<!-- end id1538 -->
<!-- npu="910" id1539 -->
- Atlas训练系列产品：支持
<!-- end id1539 -->
<!-- npu="IPV350" id1540 -->
- IPV350：不支持
<!-- end id1540 -->
<!-- npu="5162A" id5013 -->
- Hisilicon5162A：不支持
<!-- end id5013 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id7 -->

### 功能说明

创建aclrtAllocatorDesc类型的数据，表示Allocator描述信息，主要用于注册回调函数。

### 返回值说明

- 返回aclrtAllocatorDesc类型的数据，表示成功。
- 返回NULL，表示失败。

<br>

<a class="method_anchor" id="aclrtAllocatorDestroyDesc"></a>

## aclrtAllocatorDestroyDesc

```c
aclError aclrtAllocatorDestroyDesc(aclrtAllocatorDesc allocatorDesc)
```

### 产品支持情况

<!-- npu="960" id5064 -->
- Ascend 960DT系列产品：支持
<!-- end id5064 -->
<!-- npu="950" id1163 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1163 -->
<!-- npu="A3" id1164 -->
- Atlas A3系列产品：支持
<!-- end id1164 -->
<!-- npu="910b" id1165 -->
- Atlas A2系列产品：支持
<!-- end id1165 -->
<!-- npu="310b" id1166 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1166 -->
<!-- npu="310p" id1167 -->
- Atlas推理系列产品：支持
<!-- end id1167 -->
<!-- npu="910" id1168 -->
- Atlas训练系列产品：支持
<!-- end id1168 -->
<!-- npu="IPV350" id1169 -->
- IPV350：不支持
<!-- end id1169 -->
<!-- npu="5162A" id5014 -->
- Hisilicon5162A：不支持
<!-- end id5014 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id8 -->

### 功能说明

销毁通过aclrtAllocatorCreateDesc接口创建的aclrtAllocatorDesc类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | 待销毁的aclrtAllocatorDesc类型的数据。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtAllocatorSetObjToDesc"></a>

## aclrtAllocatorSetObjToDesc

```c
aclError aclrtAllocatorSetObjToDesc(aclrtAllocatorDesc allocatorDesc,  aclrtAllocator allocator)
```

### 产品支持情况

<!-- npu="960" id5065 -->
- Ascend 960DT系列产品：支持
<!-- end id5065 -->
<!-- npu="950" id3193 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3193 -->
<!-- npu="A3" id3194 -->
- Atlas A3系列产品：支持
<!-- end id3194 -->
<!-- npu="910b" id3195 -->
- Atlas A2系列产品：支持
<!-- end id3195 -->
<!-- npu="310b" id3196 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3196 -->
<!-- npu="310p" id3197 -->
- Atlas推理系列产品：支持
<!-- end id3197 -->
<!-- npu="910" id3198 -->
- Atlas训练系列产品：支持
<!-- end id3198 -->
<!-- npu="IPV350" id3199 -->
- IPV350：不支持
<!-- end id3199 -->
<!-- npu="5162A" id5015 -->
- Hisilicon5162A：不支持
<!-- end id5015 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id9 -->

### 功能说明

使用用户提供的Allocator场景下，向Allocator描述信息中设置Allocator对象。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | Allocator描述符指针。<br>需提前调用[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)接口设置Allocator描述信息。<br>取值详见[aclrtAllocatorDesc](#aclrtAllocatorDesc)。 |
| allocator | 输入 | 用户提供的Allocator对象指针。类型定义请参见[aclrtAllocator](25-05_Typedefs.md#aclrtAllocator)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败。

<br>

<a class="method_anchor" id="aclrtAllocatorSetAllocFuncToDesc"></a>

## aclrtAllocatorSetAllocFuncToDesc

```c
aclError aclrtAllocatorSetAllocFuncToDesc(aclrtAllocatorDesc allocatorDesc, aclrtAllocatorAllocFunc func)
```

### 产品支持情况

<!-- npu="960" id5066 -->
- Ascend 960DT系列产品：支持
<!-- end id5066 -->
<!-- npu="950" id2430 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2430 -->
<!-- npu="A3" id2431 -->
- Atlas A3系列产品：支持
<!-- end id2431 -->
<!-- npu="910b" id2432 -->
- Atlas A2系列产品：支持
<!-- end id2432 -->
<!-- npu="310b" id2433 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2433 -->
<!-- npu="310p" id2434 -->
- Atlas推理系列产品：支持
<!-- end id2434 -->
<!-- npu="910" id2435 -->
- Atlas训练系列产品：支持
<!-- end id2435 -->
<!-- npu="IPV350" id2436 -->
- IPV350：不支持
<!-- end id2436 -->
<!-- npu="5162A" id5016 -->
- Hisilicon5162A：不支持
<!-- end id5016 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id10 -->

### 功能说明

使用用户提供的Allocator场景下，设置“申请内存block”的回调函数。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | Allocator描述符指针。<br>需提前调用[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)接口设置Allocator描述信息。<br>取值详见[aclrtAllocatorDesc](#aclrtAllocatorDesc)。 |
| func | 输入 | 申请内存block的回调函数。<br>回调函数定义如下：<br>typedef void *(*aclrtAllocatorAllocFunc)([aclrtAllocator](25-05_Typedefs.md#aclrtAllocator) allocator, size_t size); |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtAllocatorSetAllocAdviseFuncToDesc"></a>

## aclrtAllocatorSetAllocAdviseFuncToDesc

```c
aclError aclrtAllocatorSetAllocAdviseFuncToDesc(aclrtAllocatorDesc allocatorDesc, aclrtAllocatorAllocAdviseFunc func)
```

### 产品支持情况

<!-- npu="960" id5067 -->
- Ascend 960DT系列产品：支持
<!-- end id5067 -->
<!-- npu="950" id2682 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2682 -->
<!-- npu="A3" id2683 -->
- Atlas A3系列产品：支持
<!-- end id2683 -->
<!-- npu="910b" id2684 -->
- Atlas A2系列产品：支持
<!-- end id2684 -->
<!-- npu="310b" id2685 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2685 -->
<!-- npu="310p" id2686 -->
- Atlas推理系列产品：支持
<!-- end id2686 -->
<!-- npu="910" id2687 -->
- Atlas训练系列产品：支持
<!-- end id2687 -->
<!-- npu="IPV350" id2688 -->
- IPV350：不支持
<!-- end id2688 -->
<!-- npu="5162A" id5017 -->
- Hisilicon5162A：不支持
<!-- end id5017 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id11 -->

### 功能说明

使用用户提供的Allocator场景下，设置"根据建议地址申请内存block"的回调函数，一般用于内存复用场景。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | Allocator描述符指针。<br>需提前调用[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)接口设置Allocator描述信息。<br>取值详见[aclrtAllocatorDesc](#aclrtAllocatorDesc)。 |
| func | 输入 | 根据建议地址申请内存block的回调函数。<br>回调函数定义如下：<br>typedef void *(*aclrtAllocatorAllocAdviseFunc)([aclrtAllocator](25-05_Typedefs.md#aclrtAllocator) allocator, size_t size, [aclrtAllocatorAddr](25-05_Typedefs.md#aclrtAllocatorAddr) addr); |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtAllocatorSetFreeFuncToDesc"></a>

## aclrtAllocatorSetFreeFuncToDesc

```c
aclError aclrtAllocatorSetFreeFuncToDesc(aclrtAllocatorDesc allocatorDesc, aclrtAllocatorFreeFunc func)
```

### 产品支持情况

<!-- npu="960" id5068 -->
- Ascend 960DT系列产品：支持
<!-- end id5068 -->
<!-- npu="950" id1751 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1751 -->
<!-- npu="A3" id1752 -->
- Atlas A3系列产品：支持
<!-- end id1752 -->
<!-- npu="910b" id1753 -->
- Atlas A2系列产品：支持
<!-- end id1753 -->
<!-- npu="310b" id1754 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1754 -->
<!-- npu="310p" id1755 -->
- Atlas推理系列产品：支持
<!-- end id1755 -->
<!-- npu="910" id1756 -->
- Atlas训练系列产品：支持
<!-- end id1756 -->
<!-- npu="IPV350" id1757 -->
- IPV350：不支持
<!-- end id1757 -->
<!-- npu="5162A" id5018 -->
- Hisilicon5162A：不支持
<!-- end id5018 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id12 -->

### 功能说明

使用用户提供的Allocator场景下，设置“释放内存block”的回调函数。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | Allocator描述符指针。<br>需提前调用[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)接口设置Allocator描述信息。<br>取值详见[aclrtAllocatorDesc](#aclrtAllocatorDesc)。 |
| func | 输入 | 释放内存block的回调函数。<br>回调函数定义如下：<br>typedef void (*aclrtAllocatorFreeFunc)([aclrtAllocator](25-05_Typedefs.md#aclrtAllocator) allocator, [aclrtAllocatorBlock](25-05_Typedefs.md#aclrtAllocatorBlock) block); |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtAllocatorSetGetAddrFromBlockFuncToDesc"></a>

## aclrtAllocatorSetGetAddrFromBlockFuncToDesc

```c
aclError aclrtAllocatorSetGetAddrFromBlockFuncToDesc(aclrtAllocatorDesc allocatorDesc, aclrtAllocatorGetAddrFromBlockFunc func)
```

### 产品支持情况

<!-- npu="960" id5069 -->
- Ascend 960DT系列产品：支持
<!-- end id5069 -->
<!-- npu="950" id1450 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1450 -->
<!-- npu="A3" id1451 -->
- Atlas A3系列产品：支持
<!-- end id1451 -->
<!-- npu="910b" id1452 -->
- Atlas A2系列产品：支持
<!-- end id1452 -->
<!-- npu="310b" id1453 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1453 -->
<!-- npu="310p" id1454 -->
- Atlas推理系列产品：支持
<!-- end id1454 -->
<!-- npu="910" id1455 -->
- Atlas训练系列产品：支持
<!-- end id1455 -->
<!-- npu="IPV350" id1456 -->
- IPV350：不支持
<!-- end id1456 -->
<!-- npu="5162A" id5019 -->
- Hisilicon5162A：不支持
<!-- end id5019 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id50 -->

### 功能说明

使用用户提供的Allocator场景下，设置“根据申请来的block获取device内存地址”的回调函数。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| allocatorDesc | 输入 | Allocator描述符指针。<br>需提前调用[aclrtAllocatorCreateDesc](#aclrtAllocatorCreateDesc)接口设置Allocator描述信息。<br>取值详见[aclrtAllocatorDesc](#aclrtAllocatorDesc)。 |
| func | 输入 | 根据申请来的block获取device内存地址的回调函数。<br>回调函数定义如下：<br>typedef void *(*aclrtAllocatorGetAddrFromBlockFunc)([aclrtAllocatorBlock](25-05_Typedefs.md#aclrtAllocatorBlock) block); |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="aclrtStreamConfigHandle"></a>

## aclrtStreamConfigHandle

- **[aclrtCreateStreamConfigHandle](#aclrtCreateStreamConfigHandle)**

- **[aclrtDestroyStreamConfigHandle](#aclrtDestroyStreamConfigHandle)**

<br>

<a class="method_anchor" id="aclrtCreateStreamConfigHandle"></a>

## aclrtCreateStreamConfigHandle

```c
aclrtStreamConfigHandle *aclrtCreateStreamConfigHandle(void)
```

### 产品支持情况

<!-- npu="960" id5070 -->
- Ascend 960DT系列产品：不支持
<!-- end id5070 -->
<!-- npu="950" id2374 -->
- Ascend 950PR&950DT系列产品：不支持
<!-- end id2374 -->
<!-- npu="A3" id2375 -->
- Atlas A3系列产品：不支持
<!-- end id2375 -->
<!-- npu="910b" id2376 -->
- Atlas A2系列产品：不支持
<!-- end id2376 -->
<!-- npu="310b" id2377 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2377 -->
<!-- npu="310p" id2378 -->
- Atlas推理系列产品：不支持
<!-- end id2378 -->
<!-- npu="910" id2379 -->
- Atlas训练系列产品：不支持
<!-- end id2379 -->
<!-- npu="IPV350" id2380 -->
- IPV350：支持
<!-- end id2380 -->
<!-- npu="5162A" id5020 -->
- Hisilicon5162A：不支持
<!-- end id5020 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id13 -->

### 功能说明

创建aclrtStreamConfigHandle类型的数据，表示一个Stream的配置对象。

如需销毁aclrtStreamConfigHandle类型的数据，请参见[aclrtDestroyStreamConfigHandle](#aclrtDestroyStreamConfigHandle)。

### 参数说明

无

### 返回值说明

- 返回aclrtStreamConfigHandle类型的指针，表示成功。
- 返回NULL，表示失败。

<br>

<a class="method_anchor" id="aclrtDestroyStreamConfigHandle"></a>

## aclrtDestroyStreamConfigHandle

```c
aclError aclrtDestroyStreamConfigHandle(aclrtStreamConfigHandle *handle)
```

### 产品支持情况

<!-- npu="960" id5071 -->
- Ascend 960DT系列产品：不支持
<!-- end id5071 -->
<!-- npu="950" id1471 -->
- Ascend 950PR&950DT系列产品：不支持
<!-- end id1471 -->
<!-- npu="A3" id1472 -->
- Atlas A3系列产品：不支持
<!-- end id1472 -->
<!-- npu="910b" id1473 -->
- Atlas A2系列产品：不支持
<!-- end id1473 -->
<!-- npu="310b" id1474 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1474 -->
<!-- npu="310p" id1475 -->
- Atlas推理系列产品：不支持
<!-- end id1475 -->
<!-- npu="910" id1476 -->
- Atlas训练系列产品：不支持
<!-- end id1476 -->
<!-- npu="IPV350" id1477 -->
- IPV350：支持
<!-- end id1477 -->
<!-- npu="5162A" id5021 -->
- Hisilicon5162A：不支持
<!-- end id5021 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id14 -->

### 功能说明

销毁通过[aclrtCreateStreamConfigHandle](#aclrtCreateStreamConfigHandle)接口创建的aclrtStreamConfigHandle类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| handle | 输入 | 待销毁的aclrtStreamConfigHandle类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtDataItem"></a>

## acltdtDataItem

- **[acltdtCreateDataItem](#acltdtCreateDataItem)**

- **[acltdtDestroyDataItem](#acltdtDestroyDataItem)**

- **[acltdtGetTensorTypeFromItem](#acltdtGetTensorTypeFromItem)**

- **[acltdtGetDataTypeFromItem](#acltdtGetDataTypeFromItem)**

- **[acltdtGetDataAddrFromItem](#acltdtGetDataAddrFromItem)**

- **[acltdtGetDataSizeFromItem](#acltdtGetDataSizeFromItem)**

- **[acltdtGetDimNumFromItem](#acltdtGetDimNumFromItem)**

- **[acltdtGetDimsFromItem](#acltdtGetDimsFromItem)**

<br>

<a class="method_anchor" id="acltdtCreateDataItem"></a>

## acltdtCreateDataItem

```c
acltdtDataItem *acltdtCreateDataItem(acltdtTensorType tdtType,
const int64_t *dims,
size_t dimNum,
aclDataType dataType,
void *data,
size_t size)
```

### 产品支持情况

<!-- npu="960" id5072 -->
- Ascend 960DT系列产品：支持
<!-- end id5072 -->
<!-- npu="950" id1604 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1604 -->
<!-- npu="A3" id1605 -->
- Atlas A3系列产品：支持
<!-- end id1605 -->
<!-- npu="910b" id1606 -->
- Atlas A2系列产品：支持
<!-- end id1606 -->
<!-- npu="310b" id1607 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1607 -->
<!-- npu="310p" id1608 -->
- Atlas推理系列产品：不支持
<!-- end id1608 -->
<!-- npu="910" id1609 -->
- Atlas训练系列产品：支持
<!-- end id1609 -->
<!-- npu="IPV350" id1610 -->
- IPV350：不支持
<!-- end id1610 -->
<!-- npu="5162A" id5022 -->
- Hisilicon5162A：不支持
<!-- end id5022 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id15 -->

### 功能说明

创建acltdtDataItem类型的数据，代表一个业务上的Tensor。

如需销毁acltdtDataItem类型的数据，请参见[acltdtDestroyDataItem](#acltdtDestroyDataItem)。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| tdtType | 输入 | tensor类型。类型定义请参见[acltdtTensorType](25-02_Enumerations.md#acltdtTensorType)。 |
| dims | 输入 | tensor的Shape。 |
| dimNum | 输入 | tensor的Shape中的维度个数。 |
| dataType | 输入 | 正常数据里的数据类型。类型定义请参见[aclDataType](25-02_Enumerations.md#aclDataType)。 |
| data | 输入 | 数据地址指针。 |
| size | 输入 | 数据长度。 |

### 返回值说明

- 返回acltdtDataItem类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyDataItem"></a>

## acltdtDestroyDataItem

```c
aclError acltdtDestroyDataItem(acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5073 -->
- Ascend 960DT系列产品：支持
<!-- end id5073 -->
<!-- npu="950" id3011 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3011 -->
<!-- npu="A3" id3012 -->
- Atlas A3系列产品：支持
<!-- end id3012 -->
<!-- npu="910b" id3013 -->
- Atlas A2系列产品：支持
<!-- end id3013 -->
<!-- npu="310b" id3014 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3014 -->
<!-- npu="310p" id3015 -->
- Atlas推理系列产品：不支持
<!-- end id3015 -->
<!-- npu="910" id3016 -->
- Atlas训练系列产品：支持
<!-- end id3016 -->
<!-- npu="IPV350" id3017 -->
- IPV350：不支持
<!-- end id3017 -->
<!-- npu="5162A" id5023 -->
- Hisilicon5162A：不支持
<!-- end id5023 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id16 -->

### 功能说明

销毁通过[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建的acltdtDataItem类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | 待销毁的acltdtDataItem类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetTensorTypeFromItem"></a>

## acltdtGetTensorTypeFromItem

```c
acltdtTensorType acltdtGetTensorTypeFromItem(const acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5074 -->
- Ascend 960DT系列产品：支持
<!-- end id5074 -->
<!-- npu="950" id3361 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3361 -->
<!-- npu="A3" id3362 -->
- Atlas A3系列产品：支持
<!-- end id3362 -->
<!-- npu="910b" id3363 -->
- Atlas A2系列产品：支持
<!-- end id3363 -->
<!-- npu="310b" id3364 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3364 -->
<!-- npu="310p" id3365 -->
- Atlas推理系列产品：不支持
<!-- end id3365 -->
<!-- npu="910" id3366 -->
- Atlas训练系列产品：支持
<!-- end id3366 -->
<!-- npu="IPV350" id3367 -->
- IPV350：不支持
<!-- end id3367 -->
<!-- npu="5162A" id5024 -->
- Hisilicon5162A：不支持
<!-- end id5024 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id17 -->

### 功能说明

收到dataItem数据之后，从数据描述里首先check这个数据是个正常数据，还是一个end数据，还是一个异常数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

请参见[acltdtTensorType](25-02_Enumerations.md#acltdtTensorType)。

<br>

<a class="method_anchor" id="acltdtGetDataTypeFromItem"></a>

## acltdtGetDataTypeFromItem

```c
aclDataType acltdtGetDataTypeFromItem(const acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5075 -->
- Ascend 960DT系列产品：支持
<!-- end id5075 -->
<!-- npu="950" id2857 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2857 -->
<!-- npu="A3" id2858 -->
- Atlas A3系列产品：支持
<!-- end id2858 -->
<!-- npu="910b" id2859 -->
- Atlas A2系列产品：支持
<!-- end id2859 -->
<!-- npu="310b" id2860 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2860 -->
<!-- npu="310p" id2861 -->
- Atlas推理系列产品：不支持
<!-- end id2861 -->
<!-- npu="910" id2862 -->
- Atlas训练系列产品：支持
<!-- end id2862 -->
<!-- npu="IPV350" id2863 -->
- IPV350：不支持
<!-- end id2863 -->
<!-- npu="5162A" id5025 -->
- Hisilicon5162A：不支持
<!-- end id5025 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id18 -->

### 功能说明

获取正常数据的数据类型。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

获取到的数据类型，类型定义请参见[aclDataType](25-02_Enumerations.md#aclDataType)。

<br>

<a class="method_anchor" id="acltdtGetDataAddrFromItem"></a>

## acltdtGetDataAddrFromItem

```c
void *acltdtGetDataAddrFromItem(const acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5076 -->
- Ascend 960DT系列产品：支持
<!-- end id5076 -->
<!-- npu="950" id526 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id526 -->
<!-- npu="A3" id527 -->
- Atlas A3系列产品：支持
<!-- end id527 -->
<!-- npu="910b" id528 -->
- Atlas A2系列产品：支持
<!-- end id528 -->
<!-- npu="310b" id529 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id529 -->
<!-- npu="310p" id530 -->
- Atlas推理系列产品：不支持
<!-- end id530 -->
<!-- npu="910" id531 -->
- Atlas训练系列产品：支持
<!-- end id531 -->
<!-- npu="IPV350" id532 -->
- IPV350：不支持
<!-- end id532 -->
<!-- npu="5162A" id5026 -->
- Hisilicon5162A：不支持
<!-- end id5026 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id19 -->

### 功能说明

得到正常数据的数据地址。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

返回正常数据的数据地址。

<br>

<a class="method_anchor" id="acltdtGetDataSizeFromItem"></a>

## acltdtGetDataSizeFromItem

```c
size_t acltdtGetDataSizeFromItem(const acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5077 -->
- Ascend 960DT系列产品：支持
<!-- end id5077 -->
<!-- npu="950" id1457 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1457 -->
<!-- npu="A3" id1458 -->
- Atlas A3系列产品：支持
<!-- end id1458 -->
<!-- npu="910b" id1459 -->
- Atlas A2系列产品：支持
<!-- end id1459 -->
<!-- npu="310b" id1460 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1460 -->
<!-- npu="310p" id1461 -->
- Atlas推理系列产品：不支持
<!-- end id1461 -->
<!-- npu="910" id1462 -->
- Atlas训练系列产品：支持
<!-- end id1462 -->
<!-- npu="IPV350" id1463 -->
- IPV350：不支持
<!-- end id1463 -->
<!-- npu="5162A" id5027 -->
- Hisilicon5162A：不支持
<!-- end id5027 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id20 -->

### 功能说明

得到正常数据的数据长度。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

获取到的数据长度。

<br>

<a class="method_anchor" id="acltdtGetDimNumFromItem"></a>

## acltdtGetDimNumFromItem

```c
size_t acltdtGetDimNumFromItem(const acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5078 -->
- Ascend 960DT系列产品：支持
<!-- end id5078 -->
<!-- npu="950" id2416 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2416 -->
<!-- npu="A3" id2417 -->
- Atlas A3系列产品：支持
<!-- end id2417 -->
<!-- npu="910b" id2418 -->
- Atlas A2系列产品：支持
<!-- end id2418 -->
<!-- npu="310b" id2419 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id2419 -->
<!-- npu="310p" id2420 -->
- Atlas推理系列产品：不支持
<!-- end id2420 -->
<!-- npu="910" id2421 -->
- Atlas训练系列产品：支持
<!-- end id2421 -->
<!-- npu="IPV350" id2422 -->
- IPV350：不支持
<!-- end id2422 -->
<!-- npu="5162A" id5028 -->
- Hisilicon5162A：不支持
<!-- end id5028 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id21 -->

### 功能说明

得到正常tensor数据的数据Shape中的维度个数。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

获取到的维度个数。

<br>

<a class="method_anchor" id="acltdtGetDimsFromItem"></a>

## acltdtGetDimsFromItem

```c
aclError acltdtGetDimsFromItem(const acltdtDataItem *dataItem, int64_t *dims, size_t dimNum)
```

### 产品支持情况

<!-- npu="960" id5079 -->
- Ascend 960DT系列产品：支持
<!-- end id5079 -->
<!-- npu="950" id365 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id365 -->
<!-- npu="A3" id366 -->
- Atlas A3系列产品：支持
<!-- end id366 -->
<!-- npu="910b" id367 -->
- Atlas A2系列产品：支持
<!-- end id367 -->
<!-- npu="310b" id368 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id368 -->
<!-- npu="310p" id369 -->
- Atlas推理系列产品：不支持
<!-- end id369 -->
<!-- npu="910" id370 -->
- Atlas训练系列产品：支持
<!-- end id370 -->
<!-- npu="IPV350" id371 -->
- IPV350：不支持
<!-- end id371 -->
<!-- npu="5162A" id5029 -->
- Hisilicon5162A：不支持
<!-- end id5029 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id22 -->

### 功能说明

得到正常tensor数据的数据Shape。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataItem | 输入 | acltdtDataItem类型的指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |
| dims | 输出 | 维度信息数组。 |
| dimNum | 输入 | 维度个数。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtDataset"></a>

## acltdtDataset

- **[acltdtCreateDataset](#acltdtCreateDataset)**

- **[acltdtDestroyDataset](#acltdtDestroyDataset)**

- **[acltdtGetDataItem](#acltdtGetDataItem)**

- **[acltdtAddDataItem](#acltdtAddDataItem)**

- **[acltdtGetDatasetSize](#acltdtGetDatasetSize)**

- **[acltdtGetDatasetName](#acltdtGetDatasetName)**

<br>

<a class="method_anchor" id="acltdtCreateDataset"></a>

## acltdtCreateDataset

```c
acltdtDataset *acltdtCreateDataset()
```

### 产品支持情况

<!-- npu="960" id5080 -->
- Ascend 960DT系列产品：支持
<!-- end id5080 -->
<!-- npu="950" id743 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id743 -->
<!-- npu="A3" id744 -->
- Atlas A3系列产品：支持
<!-- end id744 -->
<!-- npu="910b" id745 -->
- Atlas A2系列产品：支持
<!-- end id745 -->
<!-- npu="310b" id746 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id746 -->
<!-- npu="310p" id747 -->
- Atlas推理系列产品：不支持
<!-- end id747 -->
<!-- npu="910" id748 -->
- Atlas训练系列产品：支持
<!-- end id748 -->
<!-- npu="IPV350" id749 -->
- IPV350：不支持
<!-- end id749 -->
<!-- npu="5162A" id5030 -->
- Hisilicon5162A：不支持
<!-- end id5030 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id23 -->

### 功能说明

创建acltdtDataset类型的数据，对等一个Vector<tensor\>。

如需销毁acltdtDataset类型的数据，请参见[acltdtDestroyDataset](#acltdtDestroyDataset)。

### 参数说明

无

### 返回值说明

- 返回acltdtDataset类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyDataset"></a>

## acltdtDestroyDataset

```c
aclError acltdtDestroyDataset(acltdtDataset *dataset)
```

### 产品支持情况

<!-- npu="960" id5081 -->
- Ascend 960DT系列产品：支持
<!-- end id5081 -->
<!-- npu="950" id3277 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3277 -->
<!-- npu="A3" id3278 -->
- Atlas A3系列产品：支持
<!-- end id3278 -->
<!-- npu="910b" id3279 -->
- Atlas A2系列产品：支持
<!-- end id3279 -->
<!-- npu="310b" id3280 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3280 -->
<!-- npu="310p" id3281 -->
- Atlas推理系列产品：不支持
<!-- end id3281 -->
<!-- npu="910" id3282 -->
- Atlas训练系列产品：支持
<!-- end id3282 -->
<!-- npu="IPV350" id3283 -->
- IPV350：不支持
<!-- end id3283 -->
<!-- npu="5162A" id5031 -->
- Hisilicon5162A：不支持
<!-- end id5031 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id24 -->

### 功能说明

销毁通过[acltdtCreateDataset](#acltdtCreateDataset)接口创建的acltdtDataset类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataset | 输入 | 待销毁的acltdtDataset类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetDataItem"></a>

## acltdtGetDataItem

```c
acltdtDataItem *acltdtGetDataItem(const acltdtDataset *dataset, size_t index)
```

### 产品支持情况

<!-- npu="960" id5082 -->
- Ascend 960DT系列产品：支持
<!-- end id5082 -->
<!-- npu="950" id834 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id834 -->
<!-- npu="A3" id835 -->
- Atlas A3系列产品：支持
<!-- end id835 -->
<!-- npu="910b" id836 -->
- Atlas A2系列产品：支持
<!-- end id836 -->
<!-- npu="310b" id837 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id837 -->
<!-- npu="310p" id838 -->
- Atlas推理系列产品：不支持
<!-- end id838 -->
<!-- npu="910" id839 -->
- Atlas训练系列产品：支持
<!-- end id839 -->
<!-- npu="IPV350" id840 -->
- IPV350：不支持
<!-- end id840 -->
<!-- npu="5162A" id5032 -->
- Hisilicon5162A：不支持
<!-- end id5032 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id25 -->

### 功能说明

获取acltdtDataset中的第n个acltdtDataItem。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataset | 输入 | acltdtDataset类型的指针。<br>需提前调用[acltdtCreateDataset](#acltdtCreateDataset)接口创建acltdtDataset类型的数据，再调用[acltdtAddDataItem](#acltdtAddDataItem)接口添加acltdtDataItem。 |
| index | 输入 | 表明获取的是第几个acltdtDataItem。 |

### 返回值说明

- 获取成功，返回acltdtDataItem的地址。
- 获取失败返回空地址。

<br>

<a class="method_anchor" id="acltdtAddDataItem"></a>

## acltdtAddDataItem

```c
aclError acltdtAddDataItem(acltdtDataset *dataset, acltdtDataItem *dataItem)
```

### 产品支持情况

<!-- npu="960" id5083 -->
- Ascend 960DT系列产品：支持
<!-- end id5083 -->
<!-- npu="950" id806 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id806 -->
<!-- npu="A3" id807 -->
- Atlas A3系列产品：支持
<!-- end id807 -->
<!-- npu="910b" id808 -->
- Atlas A2系列产品：支持
<!-- end id808 -->
<!-- npu="310b" id809 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id809 -->
<!-- npu="310p" id810 -->
- Atlas推理系列产品：不支持
<!-- end id810 -->
<!-- npu="910" id811 -->
- Atlas训练系列产品：支持
<!-- end id811 -->
<!-- npu="IPV350" id812 -->
- IPV350：不支持
<!-- end id812 -->
<!-- npu="5162A" id5033 -->
- Hisilicon5162A：不支持
<!-- end id5033 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id26 -->

### 功能说明

向acltdtDataset中增加acltdtDataItem。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataset | 输入 | 待增加acltdtDataItem的acltdtDataset地址指针。<br>需提前调用[acltdtCreateDataset](#acltdtCreateDataset)接口创建acltdtDataset类型的数据。 |
| dataItem | 输入 | 待增加的acltdtDataItem地址指针。<br>需提前调用[acltdtCreateDataItem](#acltdtCreateDataItem)接口创建acltdtDataItem类型的数据。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetDatasetSize"></a>

## acltdtGetDatasetSize

```c
size_t acltdtGetDatasetSize(const acltdtDataset *dataset)
```

### 产品支持情况

<!-- npu="960" id5084 -->
- Ascend 960DT系列产品：支持
<!-- end id5084 -->
<!-- npu="950" id1443 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1443 -->
<!-- npu="A3" id1444 -->
- Atlas A3系列产品：支持
<!-- end id1444 -->
<!-- npu="910b" id1445 -->
- Atlas A2系列产品：支持
<!-- end id1445 -->
<!-- npu="310b" id1446 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1446 -->
<!-- npu="310p" id1447 -->
- Atlas推理系列产品：不支持
<!-- end id1447 -->
<!-- npu="910" id1448 -->
- Atlas训练系列产品：支持
<!-- end id1448 -->
<!-- npu="IPV350" id1449 -->
- IPV350：不支持
<!-- end id1449 -->
<!-- npu="5162A" id5034 -->
- Hisilicon5162A：不支持
<!-- end id5034 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id27 -->

### 功能说明

获取acltdtDataset中acltdtDataItem的个数。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataset | 输入 | acltdtDataset类型的指针。<br>需提前调用[acltdtCreateDataset](#acltdtCreateDataset)接口创建acltdtDataset类型的数据。 |

### 返回值说明

acltdtDataItem的个数。

<br>

<a class="method_anchor" id="acltdtGetDatasetName"></a>

## acltdtGetDatasetName

```c
const char *acltdtGetDatasetName(const acltdtDataset *dataset)
```

### 产品支持情况

<!-- npu="960" id5085 -->
- Ascend 960DT系列产品：支持
<!-- end id5085 -->
<!-- npu="950" id3438 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3438 -->
<!-- npu="A3" id3439 -->
- Atlas A3系列产品：支持
<!-- end id3439 -->
<!-- npu="910b" id3440 -->
- Atlas A2系列产品：支持
<!-- end id3440 -->
<!-- npu="310b" id3441 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3441 -->
<!-- npu="310p" id3442 -->
- Atlas推理系列产品：不支持
<!-- end id3442 -->
<!-- npu="910" id3443 -->
- Atlas训练系列产品：支持
<!-- end id3443 -->
<!-- npu="IPV350" id3444 -->
- IPV350：不支持
<!-- end id3444 -->
<!-- npu="5162A" id5035 -->
- Hisilicon5162A：不支持
<!-- end id5035 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id28 -->

### 功能说明

获取标识acltdtDataset（对等一个Vector<tensor\>）的描述符。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| dataset | 输入 | acltdtDataset类型的指针。<br>需提前调用[acltdtCreateDataset](#acltdtCreateDataset)接口创建acltdtDataset类型的数据。 |

### 返回值说明

标识acltdtDataset（对等一个Vector<tensor\>）的描述符的指针。

<br>

<a class="method_anchor" id="acltdtQueueAttr"></a>

## acltdtQueueAttr

- **[acltdtCreateQueueAttr](#acltdtCreateQueueAttr)**

- **[acltdtDestroyQueueAttr](#acltdtDestroyQueueAttr)**

- **[acltdtSetQueueAttr](#acltdtSetQueueAttr)**

- **[acltdtGetQueueAttr](#acltdtGetQueueAttr)**

<br>

<a class="method_anchor" id="acltdtCreateQueueAttr"></a>

## acltdtCreateQueueAttr

```c
acltdtQueueAttr *acltdtCreateQueueAttr()
```

### 产品支持情况

<!-- npu="960" id5086 -->
- Ascend 960DT系列产品：支持
<!-- end id5086 -->
<!-- npu="950" id2885 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2885 -->
<!-- npu="A3" id2886 -->
- Atlas A3系列产品：支持
<!-- end id2886 -->
<!-- npu="910b" id2887 -->
- Atlas A2系列产品：支持
<!-- end id2887 -->
<!-- npu="310b" id2888 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2888 -->
<!-- npu="310p" id2889 -->
- Atlas推理系列产品：支持
<!-- end id2889 -->
<!-- npu="910" id2890 -->
- Atlas训练系列产品：支持
<!-- end id2890 -->
<!-- npu="IPV350" id2891 -->
- IPV350：不支持
<!-- end id2891 -->
<!-- npu="5162A" id5036 -->
- Hisilicon5162A：不支持
<!-- end id5036 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id29 -->

### 功能说明

创建acltdtQueueAttr类型的数据，表示队列属性配置信息。

### 参数说明

无

### 返回值说明

- 返回acltdtQueueAttr类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyQueueAttr"></a>

## acltdtDestroyQueueAttr

```c
aclError acltdtDestroyQueueAttr(const acltdtQueueAttr *attr)
```

### 产品支持情况

<!-- npu="960" id5087 -->
- Ascend 960DT系列产品：支持
<!-- end id5087 -->
<!-- npu="950" id876 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id876 -->
<!-- npu="A3" id877 -->
- Atlas A3系列产品：支持
<!-- end id877 -->
<!-- npu="910b" id878 -->
- Atlas A2系列产品：支持
<!-- end id878 -->
<!-- npu="310b" id879 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id879 -->
<!-- npu="310p" id880 -->
- Atlas推理系列产品：支持
<!-- end id880 -->
<!-- npu="910" id881 -->
- Atlas训练系列产品：支持
<!-- end id881 -->
<!-- npu="IPV350" id882 -->
- IPV350：不支持
<!-- end id882 -->
<!-- npu="5162A" id5037 -->
- Hisilicon5162A：不支持
<!-- end id5037 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id30 -->

### 功能说明

销毁通过acltdtCreateQueueAttr接口创建的acltdtQueueAttr类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| attr | 输入 | 待销毁的acltdtQueueAttr类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtSetQueueAttr"></a>

## acltdtSetQueueAttr

```c
aclError acltdtSetQueueAttr(acltdtQueueAttr *attr, acltdtQueueAttrType type, size_t len, const void *param)
```

### 产品支持情况

<!-- npu="960" id5088 -->
- Ascend 960DT系列产品：支持
<!-- end id5088 -->
<!-- npu="950" id1324 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1324 -->
<!-- npu="A3" id1325 -->
- Atlas A3系列产品：支持
<!-- end id1325 -->
<!-- npu="910b" id1326 -->
- Atlas A2系列产品：支持
<!-- end id1326 -->
<!-- npu="310b" id1327 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1327 -->
<!-- npu="310p" id1328 -->
- Atlas推理系列产品：支持
<!-- end id1328 -->
<!-- npu="910" id1329 -->
- Atlas训练系列产品：支持
<!-- end id1329 -->
<!-- npu="IPV350" id1330 -->
- IPV350：不支持
<!-- end id1330 -->
<!-- npu="5162A" id5038 -->
- Hisilicon5162A：不支持
<!-- end id5038 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id31 -->

### 功能说明

设置队列属性值。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| attr | 输入&输出 | 队列属性配置信息的指针。<br>需提前调用[acltdtCreateQueueAttr](#acltdtCreateQueueAttr)接口创建acltdtQueueAttr类型的数据。 |
| type | 输入 | 属性类型。类型定义请参见[acltdtQueueAttrType](25-02_Enumerations.md#acltdtQueueAttrType)。 |
| len | 输入 | 属性值的字节数。<br><br>  - type取值的枚举名以_UINT64结尾时，此处配置为8；<br>  - type取值的枚举名以_UINT32结尾时，此处配置为4；<br>  - type取值的枚举名以_PTR结尾时，若操作系统是32位，则此处配置为4；若操作系统是64位，则配置为8。 |
| param | 输入 | 指向属性值的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetQueueAttr"></a>

## acltdtGetQueueAttr

```c
aclError acltdtGetQueueAttr(const acltdtQueueAttr *attr, acltdtQueueAttrType type, size_t len, size_t *paramRetSize, void *param)
```

### 产品支持情况

<!-- npu="960" id5089 -->
- Ascend 960DT系列产品：支持
<!-- end id5089 -->
<!-- npu="950" id1842 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1842 -->
<!-- npu="A3" id1843 -->
- Atlas A3系列产品：支持
<!-- end id1843 -->
<!-- npu="910b" id1844 -->
- Atlas A2系列产品：支持
<!-- end id1844 -->
<!-- npu="310b" id1845 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1845 -->
<!-- npu="310p" id1846 -->
- Atlas推理系列产品：支持
<!-- end id1846 -->
<!-- npu="910" id1847 -->
- Atlas训练系列产品：支持
<!-- end id1847 -->
<!-- npu="IPV350" id1848 -->
- IPV350：不支持
<!-- end id1848 -->
<!-- npu="5162A" id5039 -->
- Hisilicon5162A：不支持
<!-- end id5039 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id32 -->

### 功能说明

获取队列属性值。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| attr | 输入 | 队列属性配置信息的指针。<br>需提前调用[acltdtCreateQueueAttr](#acltdtCreateQueueAttr)接口创建acltdtQueueAttr类型的数据。 |
| type | 输入 | 属性类型。类型定义请参见[acltdtQueueAttrType](25-02_Enumerations.md#acltdtQueueAttrType). |
| len | 输入 | 属性值的字节数。<br><br>  - type取值的枚举名以_UINT64结尾时，此处配置为8；<br>  - type取值的枚举名以_UINT32结尾时，此处配置为4；<br>  - type取值的枚举名以_PTR结尾时，若操作系统是32位，则此处配置为4；若操作系统是64位，则配置为8。 |
| paramRetSize | 输出 | 实际返回的属性值字节数的指针。 |
| param | 输出 | 指向属性值的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtQueueRoute"></a>

## acltdtQueueRoute

- **[acltdtCreateQueueRoute](#acltdtCreateQueueRoute)**

- **[acltdtDestroyQueueRoute](#acltdtDestroyQueueRoute)**

- **[acltdtGetQueueRouteParam](#acltdtGetQueueRouteParam)**

<br>

<a class="method_anchor" id="acltdtCreateQueueRoute"></a>

## acltdtCreateQueueRoute

```c
acltdtQueueRoute* acltdtCreateQueueRoute(uint32_t srcId, uint32_t dstId)
```

### 产品支持情况

<!-- npu="960" id5090 -->
- Ascend 960DT系列产品：支持
<!-- end id5090 -->
<!-- npu="950" id1415 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1415 -->
<!-- npu="A3" id1416 -->
- Atlas A3系列产品：支持
<!-- end id1416 -->
<!-- npu="910b" id1417 -->
- Atlas A2系列产品：支持
<!-- end id1417 -->
<!-- npu="310b" id1418 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1418 -->
<!-- npu="310p" id1419 -->
- Atlas推理系列产品：支持
<!-- end id1419 -->
<!-- npu="910" id1420 -->
- Atlas训练系列产品：支持
<!-- end id1420 -->
<!-- npu="IPV350" id1421 -->
- IPV350：不支持
<!-- end id1421 -->
<!-- npu="5162A" id5040 -->
- Hisilicon5162A：不支持
<!-- end id5040 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id33 -->

### 功能说明

创建acltdtQueueRoute类型的数据，表示创建队列路由配置。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| srcId | 输入 | 源队列ID。 |
| dstId | 输入 | 目的队列ID。 |

### 返回值说明

- 返回acltdtQueueRoute类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyQueueRoute"></a>

## acltdtDestroyQueueRoute

```c
aclError acltdtDestroyQueueRoute(const acltdtQueueRoute *route)
```

### 产品支持情况

<!-- npu="960" id5091 -->
- Ascend 960DT系列产品：支持
<!-- end id5091 -->
<!-- npu="950" id1800 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1800 -->
<!-- npu="A3" id1801 -->
- Atlas A3系列产品：支持
<!-- end id1801 -->
<!-- npu="910b" id1802 -->
- Atlas A2系列产品：支持
<!-- end id1802 -->
<!-- npu="310b" id1803 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1803 -->
<!-- npu="310p" id1804 -->
- Atlas推理系列产品：支持
<!-- end id1804 -->
<!-- npu="910" id1805 -->
- Atlas训练系列产品：支持
<!-- end id1805 -->
<!-- npu="IPV350" id1806 -->
- IPV350：不支持
<!-- end id1806 -->
<!-- npu="5162A" id5041 -->
- Hisilicon5162A：不支持
<!-- end id5041 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id34 -->

### 功能说明

销毁通过[acltdtCreateQueueRoute](#acltdtCreateQueueRoute)接口创建的acltdtQueueRoute类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| route | 输入 | 待销毁的acltdtQueueRoute类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetQueueRouteParam"></a>

## acltdtGetQueueRouteParam

```c
aclError acltdtGetQueueRouteParam(const acltdtQueueRoute *route, acltdtQueueRouteParamType type, size_t len, size_t *paramRetSize, void *param)
```

### 产品支持情况

<!-- npu="960" id5092 -->
- Ascend 960DT系列产品：支持
<!-- end id5092 -->
<!-- npu="950" id1821 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1821 -->
<!-- npu="A3" id1822 -->
- Atlas A3系列产品：支持
<!-- end id1822 -->
<!-- npu="910b" id1823 -->
- Atlas A2系列产品：支持
<!-- end id1823 -->
<!-- npu="310b" id1824 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1824 -->
<!-- npu="310p" id1825 -->
- Atlas推理系列产品：支持
<!-- end id1825 -->
<!-- npu="910" id1826 -->
- Atlas训练系列产品：支持
<!-- end id1826 -->
<!-- npu="IPV350" id1827 -->
- IPV350：不支持
<!-- end id1827 -->
<!-- npu="5162A" id5042 -->
- Hisilicon5162A：不支持
<!-- end id5042 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id35 -->

### 功能说明

获取队列路由配置的相关信息，例如源队列ID、目标队列ID等。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| route | 输入 | 队列路由配置信息的指针。<br>需提前调用[acltdtCreateQueueRoute](#acltdtCreateQueueRoute)接口创建acltdtQueueRoute类型的数据。 |
| type | 输入 | 路由参数类型。类型定义请参见[acltdtQueueRouteParamType](25-02_Enumerations.md#acltdtQueueRouteParamType)。 |
| len | 输入 | 参数值的字节数。<br>type取值的枚举名以_UINT32或_INT32结尾，此处固定配置为4。 |
| paramRetSize | 输出 | 实际返回的参数值字节数的指针。 |
| param | 输出 | 指向参数值的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtQueueRouteList"></a>

## acltdtQueueRouteList

- **[acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)**

- **[acltdtDestroyQueueRouteList](#acltdtDestroyQueueRouteList)**

- **[acltdtAddQueueRoute](#acltdtAddQueueRoute)**

- **[acltdtGetQueueRoute](#acltdtGetQueueRoute)**

- **[acltdtGetQueueRouteNum](#acltdtGetQueueRouteNum)**

<br>

<a class="method_anchor" id="acltdtCreateQueueRouteList"></a>

## acltdtCreateQueueRouteList

```c
acltdtQueueRouteList* acltdtCreateQueueRouteList()
```

### 产品支持情况

<!-- npu="960" id5093 -->
- Ascend 960DT系列产品：支持
<!-- end id5093 -->
<!-- npu="950" id92 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id92 -->
<!-- npu="A3" id93 -->
- Atlas A3系列产品：支持
<!-- end id93 -->
<!-- npu="910b" id94 -->
- Atlas A2系列产品：支持
<!-- end id94 -->
<!-- npu="310b" id95 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id95 -->
<!-- npu="310p" id96 -->
- Atlas推理系列产品：支持
<!-- end id96 -->
<!-- npu="910" id97 -->
- Atlas训练系列产品：支持
<!-- end id97 -->
<!-- npu="IPV350" id98 -->
- IPV350：不支持
<!-- end id98 -->
<!-- npu="5162A" id5043 -->
- Hisilicon5162A：不支持
<!-- end id5043 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id36 -->

### 功能说明

创建acltdtQueueRouteList类型的数据，表示队列路由配置数组。

### 参数说明

无

### 返回值说明

- 返回acltdtQueueRouteList类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyQueueRouteList"></a>

## acltdtDestroyQueueRouteList

```c
aclError acltdtDestroyQueueRouteList(const acltdtQueueRouteList *routeList)
```

### 产品支持情况

<!-- npu="960" id5094 -->
- Ascend 960DT系列产品：支持
<!-- end id5094 -->
<!-- npu="950" id799 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id799 -->
<!-- npu="A3" id800 -->
- Atlas A3系列产品：支持
<!-- end id800 -->
<!-- npu="910b" id801 -->
- Atlas A2系列产品：支持
<!-- end id801 -->
<!-- npu="310b" id802 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id802 -->
<!-- npu="310p" id803 -->
- Atlas推理系列产品：支持
<!-- end id803 -->
<!-- npu="910" id804 -->
- Atlas训练系列产品：支持
<!-- end id804 -->
<!-- npu="IPV350" id805 -->
- IPV350：不支持
<!-- end id805 -->
<!-- npu="5162A" id5044 -->
- Hisilicon5162A：不支持
<!-- end id5044 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id37 -->

### 功能说明

销毁通过[acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)接口创建的acltdtQueueRouteList类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| routeList | 输入 | 待销毁的acltdtQueueRouteList类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtAddQueueRoute"></a>

## acltdtAddQueueRoute

```c
aclError acltdtAddQueueRoute(acltdtQueueRouteList *routeList, const acltdtQueueRoute *route)
```

### 产品支持情况

<!-- npu="960" id5095 -->
- Ascend 960DT系列产品：支持
<!-- end id5095 -->
<!-- npu="950" id1114 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1114 -->
<!-- npu="A3" id1115 -->
- Atlas A3系列产品：支持
<!-- end id1115 -->
<!-- npu="910b" id1116 -->
- Atlas A2系列产品：支持
<!-- end id1116 -->
<!-- npu="310b" id1117 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1117 -->
<!-- npu="310p" id1118 -->
- Atlas推理系列产品：支持
<!-- end id1118 -->
<!-- npu="910" id1119 -->
- Atlas训练系列产品：支持
<!-- end id1119 -->
<!-- npu="IPV350" id1120 -->
- IPV350：不支持
<!-- end id1120 -->
<!-- npu="5162A" id5045 -->
- Hisilicon5162A：不支持
<!-- end id5045 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id38 -->

### 功能说明

向队列路由配置数组中添加队列路由配置信息。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| routeList | 输入&输出 | 队列路由配置数组。<br>需提前调用[acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)接口创建acltdtQueueRouteList类型的数据。 |
| route | 输入 | 队列路由配置信息的指针。<br>需提前调用[acltdtCreateQueueRoute](#acltdtCreateQueueRoute)接口创建acltdtQueueRoute类型的数据。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetQueueRoute"></a>

## acltdtGetQueueRoute

```c
aclError acltdtGetQueueRoute(const acltdtQueueRouteList *routeList, size_t index, acltdtQueueRoute *route)
```

### 产品支持情况

<!-- npu="960" id5096 -->
- Ascend 960DT系列产品：支持
<!-- end id5096 -->
<!-- npu="950" id470 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id470 -->
<!-- npu="A3" id471 -->
- Atlas A3系列产品：支持
<!-- end id471 -->
<!-- npu="910b" id472 -->
- Atlas A2系列产品：支持
<!-- end id472 -->
<!-- npu="310b" id473 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id473 -->
<!-- npu="310p" id474 -->
- Atlas推理系列产品：支持
<!-- end id474 -->
<!-- npu="910" id475 -->
- Atlas训练系列产品：支持
<!-- end id475 -->
<!-- npu="IPV350" id476 -->
- IPV350：不支持
<!-- end id476 -->
<!-- npu="5162A" id5046 -->
- Hisilicon5162A：不支持
<!-- end id5046 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id39 -->

### 功能说明

从队列路由配置数组中获取指定的队列路由配置信息。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| routeList | 输入 | 队列路由配置数组。<br>需提前调用[acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)接口创建acltdtQueueRouteList类型的数据。 |
| index | 输入 | 指定获取哪一个队列路由配置信息，index编号从0开始。 |
| route | 输出 | 队列路由配置信息的指针。类型定义请参见[acltdtQueueRoute](#acltdtQueueRoute)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtGetQueueRouteNum"></a>

## acltdtGetQueueRouteNum

```c
size_t acltdtGetQueueRouteNum(const acltdtQueueRouteList *routeList)
```

### 产品支持情况

<!-- npu="960" id5097 -->
- Ascend 960DT系列产品：支持
<!-- end id5097 -->
<!-- npu="950" id2542 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2542 -->
<!-- npu="A3" id2543 -->
- Atlas A3系列产品：支持
<!-- end id2543 -->
<!-- npu="910b" id2544 -->
- Atlas A2系列产品：支持
<!-- end id2544 -->
<!-- npu="310b" id2545 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2545 -->
<!-- npu="310p" id2546 -->
- Atlas推理系列产品：支持
<!-- end id2546 -->
<!-- npu="910" id2547 -->
- Atlas训练系列产品：支持
<!-- end id2547 -->
<!-- npu="IPV350" id2548 -->
- IPV350：不支持
<!-- end id2548 -->
<!-- npu="5162A" id5047 -->
- Hisilicon5162A：不支持
<!-- end id5047 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id40 -->

### 功能说明

从队列路由配置数组中获取路由数量。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| routeList | 输入 | 队列路由配置数组。<br>需提前调用[acltdtCreateQueueRouteList](#acltdtCreateQueueRouteList)接口创建acltdtQueueRouteList类型的数据。 |

### 返回值说明

返回路由数量。

<br>

<a class="method_anchor" id="acltdtQueueRouteQueryInfo"></a>

## acltdtQueueRouteQueryInfo

- **[acltdtCreateQueueRouteQueryInfo](#acltdtCreateQueueRouteQueryInfo)**

- **[acltdtDestroyQueueRouteQueryInfo](#acltdtDestroyQueueRouteQueryInfo)**

- **[acltdtSetQueueRouteQueryInfo](#acltdtSetQueueRouteQueryInfo)**

<br>

<a class="method_anchor" id="acltdtCreateQueueRouteQueryInfo"></a>

## acltdtCreateQueueRouteQueryInfo

```c
acltdtQueueRouteQueryInfo* acltdtCreateQueueRouteQueryInfo()
```

### 产品支持情况

<!-- npu="960" id5098 -->
- Ascend 960DT系列产品：支持
<!-- end id5098 -->
<!-- npu="950" id2584 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2584 -->
<!-- npu="A3" id2585 -->
- Atlas A3系列产品：支持
<!-- end id2585 -->
<!-- npu="910b" id2586 -->
- Atlas A2系列产品：支持
<!-- end id2586 -->
<!-- npu="310b" id2587 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id2587 -->
<!-- npu="310p" id2588 -->
- Atlas推理系列产品：支持
<!-- end id2588 -->
<!-- npu="910" id2589 -->
- Atlas训练系列产品：支持
<!-- end id2589 -->
<!-- npu="IPV350" id2590 -->
- IPV350：不支持
<!-- end id2590 -->
<!-- npu="5162A" id5048 -->
- Hisilicon5162A：不支持
<!-- end id5048 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id41 -->

### 功能说明

创建acltdtQueueRouteQueryInfo类型的数据，表示队列路由关系查询条件。

### 参数说明

无

### 返回值说明

- 返回acltdtQueueRouteQueryInfo类型的指针，表示成功。
- 返回nullptr，表示失败。

<br>

<a class="method_anchor" id="acltdtDestroyQueueRouteQueryInfo"></a>

## acltdtDestroyQueueRouteQueryInfo

```c
aclError acltdtDestroyQueueRouteQueryInfo(const acltdtQueueRouteQueryInfo *info)
```

### 产品支持情况

<!-- npu="960" id5099 -->
- Ascend 960DT系列产品：支持
<!-- end id5099 -->
<!-- npu="950" id3200 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3200 -->
<!-- npu="A3" id3201 -->
- Atlas A3系列产品：支持
<!-- end id3201 -->
<!-- npu="910b" id3202 -->
- Atlas A2系列产品：支持
<!-- end id3202 -->
<!-- npu="310b" id3203 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id3203 -->
<!-- npu="310p" id3204 -->
- Atlas推理系列产品：支持
<!-- end id3204 -->
<!-- npu="910" id3205 -->
- Atlas训练系列产品：支持
<!-- end id3205 -->
<!-- npu="IPV350" id3206 -->
- IPV350：不支持
<!-- end id3206 -->
<!-- npu="5162A" id5049 -->
- Hisilicon5162A：不支持
<!-- end id5049 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id42 -->

### 功能说明

销毁通过[acltdtCreateQueueRouteQueryInfo](#acltdtCreateQueueRouteQueryInfo)接口创建的acltdtQueueRouteQueryInfo类型的数据。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| info | 输入 | 待销毁的acltdtQueueRouteQueryInfo类型的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>

<a class="method_anchor" id="acltdtSetQueueRouteQueryInfo"></a>

## acltdtSetQueueRouteQueryInfo

```c
aclError acltdtSetQueueRouteQueryInfo(acltdtQueueRouteQueryInfo *param, acltdtQueueRouteQueryInfoParamType type, size_t len, const void *value)
```

### 产品支持情况

<!-- npu="960" id5100 -->
- Ascend 960DT系列产品：支持
<!-- end id5100 -->
<!-- npu="950" id1387 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1387 -->
<!-- npu="A3" id1388 -->
- Atlas A3系列产品：支持
<!-- end id1388 -->
<!-- npu="910b" id1389 -->
- Atlas A2系列产品：支持
<!-- end id1389 -->
<!-- npu="310b" id1390 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id1390 -->
<!-- npu="310p" id1391 -->
- Atlas推理系列产品：支持
<!-- end id1391 -->
<!-- npu="910" id1392 -->
- Atlas训练系列产品：支持
<!-- end id1392 -->
<!-- npu="IPV350" id1393 -->
- IPV350：不支持
<!-- end id1393 -->
<!-- npu="5162A" id5050 -->
- Hisilicon5162A：不支持
<!-- end id5050 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-03_Operation_APIs_res.md#id43 -->

### 功能说明

设置路由关系查询条件。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| param | 输入&输出 | 队列路由关系查询条件的指针。<br>需提前调用[acltdtCreateQueueRouteQueryInfo](#acltdtCreateQueueRouteQueryInfo)创建acltdtQueueRouteQueryInfo类型的数据。 |
| type | 输入 | 参数类型。类型定义请参见[acltdtQueueRouteQueryInfoParamType](25-02_Enumerations.md#acltdtQueueRouteQueryInfoParamType)。 |
| len | 输入 | 参数值的字节数。<br><br>  - type取值的枚举名以_UINT64结尾时，此处配置为8；<br>  - type取值的枚举名以_UINT32结尾时，此处配置为4；<br>  - type取值的枚举名以_PTR结尾时，若操作系统是32位，则此处配置为4；若操作系统是64位，则配置为8。 |
| value | 输入 | 参数值的指针。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。
