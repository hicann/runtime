# 11-10 Stream有序内存分配

本章节描述 CANN Runtime 的 Stream 有序内存分配（SOMA）接口，用于内存池的创建、配置及异步内存分配与释放。

- [`aclError aclrtMemPoolCreate(aclrtMemPool *memPool, const aclrtMemPoolProps *poolProps)`](#aclrtMemPoolCreate)：创建内存池。
- [`aclError aclrtMemPoolDestroy(const aclrtMemPool memPool)`](#aclrtMemPoolDestroy)：销毁通过[aclrtMemPoolCreate](#aclrtMemPoolCreate)接口创建的内存池。
- [`aclError aclrtMemPoolSetAttr(aclrtMemPool memPool, aclrtMemPoolAttr attr, void *value)`](#aclrtMemPoolSetAttr)：设置属性值。
- [`aclError aclrtMemPoolGetAttr(aclrtMemPool memPool, aclrtMemPoolAttr attr, void *value)`](#aclrtMemPoolGetAttr)：获取指定属性的值。
- [`aclError aclrtMemPoolMallocAsync(void **ptr, size_t size, aclrtMemPool memPool, aclrtStream stream)`](#aclrtMemPoolMallocAsync)：从内存池中申请指定大小的内存。异步接口。
- [`aclError aclrtMemPoolFreeAsync(void *ptr, aclrtStream stream)`](#aclrtMemPoolFreeAsync)：销毁通过[aclrtMemPoolMallocAsync](#aclrtMemPoolMallocAsync)接口申请的内存，仅将内存归还给内存池，而不是实际释放物理内存。异步接口。
- [`aclError aclrtMemPoolTrimTo(aclrtMemPool memPool, size_t minBytesToKeep)`](#aclrtMemPoolTrimTo)：收缩内存池，保留指定大小的内存。
- [`aclError aclrtMemPoolSetAccess(aclrtMemPool memPool, const aclrtMemAccessDesc *descList, size_t count)`](#aclrtMemPoolSetAccess)：设置内存池对指定Device的访问权限。
- [`aclError aclrtMemPoolGetAccess(aclrtMemPool memPool, const aclrtMemLocation *location, aclrtMemAccessFlags *flags)`](#aclrtMemPoolGetAccess)：获取内存池对指定Device的访问权限。

## Stream有序内存分配使用说明

### 背景

aclrtMalloc和aclrtFree是用于同步内存分配和管理的接口。以下示例代码展示了一个常见的内存使用场景：使用aclrtMalloc申请内存，通过异步拷贝的方式将内存数据拷贝到Device侧以备算子使用，算子执行完成后，通过Stream同步来确认该内存使用完毕，然后使用aclrtFree释放内存。在异步操作较少的情况下，这样的方式是可接受的。然而，在有大量算子下发和对申请内存的高频异步操作时，这种方式存在以下不足：

1. **同步瓶颈**：在任务下发过程中，如果需要进行内存分配或释放的调整，容易产生同步瓶颈，影响整体效率。
2. **累积延迟**：内存申请与释放本身耗时，频繁操作会累积不必要的延迟，进一步降低性能。

```c
#include "acl/acl_rt.h"
#include "acl/acl.h"

int main() {
    typedef struct {
        ......
    } ArgsInfo;

    void *ptr0 = nullptr;
    aclrtStream stream1;

    // 申请内存
    aclrtMalloc(&ptr0, sizeof(ArgsInfo), ACL_MEM_MALLOC_HUGE_FIRST);
    ......

    // 配置任务下发
    ArgsInfo usrArgs;
    // 拷贝信息到device侧申请内存
    error = aclrtMemcpyAsync(ptr0, sizeof(ArgsInfo), (void *)&usrArgs, sizeof(ArgsInfo), ACL_MEMCPY_HOST_TO_DEVICE, stream1);

    // 下发任务
    uint32_t blockDim = 32;
    aclrtLaunchKernelV2(funcHandle, blockDim, (void *)&usrArgs, sizeof(ArgsInfo), nullptr, stream1);

    // 流同步以同步释放申请内存
    aclrtSynchronizeStream(stream1);

    // 释放内存，释放前需要流同步
    aclrtFree(ptr0);
    ......

    // 流同步
    aclrtSynchronizeStream(stream1);

    return 0;
}
```

相比之下，本章所描述的Stream有序内存分配机制将内存分配与释放操作融入到Stream调度序列中，以管理内存。这种方式将内存管理与Stream中的任务执行紧密结合，无需显式同步Stream中的任务即可进行内存管理，并且可依靠Stream本身的保序机制确保操作的有序执行。此外，Runtime还提供内存复用的能力，能够全面支持复杂的内存管理场景。

```c
#include "acl/acl_rt.h"
#include "acl/acl.h"

int main() {
    typedef struct {
        ......
    } ArgsInfo;

    void *ptr0 = nullptr;
    aclrtStream stream1;

    // 异步申请内存,testReusePool为用户创建的内存池
    aclrtMemPoolMallocAsync(&ptr0, sizeof(ArgsInfo), testReusePool, stream1);
    ......

    // 配置任务下发
    ArgsInfo usrArgs;
    // 拷贝信息到device侧申请内存
    error = aclrtMemcpyAsync(ptr0, sizeof(ArgsInfo), (void *)&usrArgs, sizeof(ArgsInfo), ACL_MEMCPY_HOST_TO_DEVICE, stream1);

    // 下发任务
    uint32_t blockDim = 32;
    aclrtLaunchKernelV2(funcHandle, blockDim, (void *)&usrArgs, sizeof(ArgsInfo), nullptr, stream1);

    // 异步释放内存，无需进行流同步
    aclrtMemPoolFreeAsync(ptr0, stream1);
    ......

    // 流同步
    aclrtSynchronizeStream(stream1);

    return 0;
}
```

### 内存复用机制

调用aclrtMemPoolFreeAsync接口时，仅将内存归还至内存池，而不实际释放物理内存，以便后续任务能够复用这些物理内存，从而避免频繁申请和释放物理内存，提升性能。复用内存时，会根据本次任务所需的内存大小选择符合大小最接近的空闲内存。

![](figures/memory_reuse_diagram.png)

默认规则：若内存池内空闲的物理内存超出指定阈值（阈值可通过aclrtMemPoolSetAttr配置，默认值为0），则在下一次无超时、执行成功的同步操作（包括aclrtSynchronizeStream、aclrtSynchronizeEvent、aclrtSynchronizeDevice）完成后，系统会尝试释放该同步对应设备上内存池的空闲物理内存；带超时参数的同步接口不会触发该隐式内存收缩。此外，调用aclrtMalloc接口申请Device内存首次失败时，系统会先对当前设备上的内存池触发一次隐式内存收缩，尽量归还空闲物理内存后重试申请；该收缩的目标为0，不受内存池释放阈值影响。

目前支持在一个Stream中复用内存，也支持在两个Stream之间复用内存：

- 一个Stream内进行内存复用时，基于下面的机制进行：在执行某个Stream的任务时，系统会查找该 Stream 中前序任务已归还到内存池中的内存，并复用这些内存资源，以提高内存利用率和减少内存分配的开销。
- 两个Stream之间复用内存，支持以下几种类型：
    - 事件依赖内存复用：在执行某个Stream的任务时，系统会查找与该Stream通过Event关联的其他Stream，并复用这些关联Stream中的任务已归还到内存池中的内存。此机制适用于用户应用程序中通过Event实现Stream间任务同步的场景。
    - 机会主义内存复用：在执行某个Stream的任务时，系统会尝试复用内存池中符合条件的内存；未找到时，继续执行内存池正常分配流程，是否成功以分配结果为准。
    - 隐式依赖内存复用：在执行某个Stream的任务时，系统会检索内存池中可复用的内存。若这些内存曾被其他Stream使用，但相关Stream之间不存在任务依赖关系，则系统将自动实现相关Stream之间的同步等待，以确保前一个Stream中的任务对内存的访问已经结束，从而实现安全的内存复用。

### 示例代码

以下代码示例展现了应用异步内存申请与释放的场景，结合aclrtLaunchKernelV2接口下发任务。代码仅做参考，不能直接复制编译，需要根据实际环境和需求进行调整。

```c
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <gtest/gtest.h>
#include "acl/acl_rt.h"
#include "acl/acl.h"

int main() {
    uint32_t devid = 0;
    aclInit(NULL);
    aclrtSetDevice(devid);

    // 创建Context和Stream
    aclrtContext context;
    aclrtStream stream1;

    aclrtCreateContext(&context, 0);
    aclrtCreateStream(&stream1);

    // 设置内存池属性
    aclrtMemLocation testLoc = {
            0,                           // id
            ACL_MEM_LOCATION_TYPE_DEVICE // type
    };
    aclrtMemPoolProps testProp = {
            ACL_MEM_ALLOCATION_TYPE_PINNED, // allocType
            ACL_MEM_HANDLE_TYPE_NONE,       // handleType
            testLoc,                        // location
            14UL << 30,                     // maxSize = 14GB， 内存池大小为14GB
            {0}                             // reserved
    };

    // 创建内存池
    aclrtMemPool testReusePool;
    auto ret = aclrtMemPoolCreate(&testReusePool, &testProp);
    if (ret != ACL_SUCCESS) {
        fprintf(stderr, "Failed to create memory pool\n");
        return -1;
    }

    const size_t GB_TO_B = 1024ULL * 1024 * 1024;

    // 定义算子信息结构体
    typedef struct {
        void *input_x;
        void *input_y;
        void *output_z;
    } ArgsInfo;

    aclrtBinHandle bin_handle = nullptr;
    aclrtFuncHandle func_handle;
    aclError aclrtBinaryGetFunction(binHandle, "add_custom", &funcHandle);

    void *ptr0 = nullptr;
    void *ptr1 = nullptr;
    void *ptr2 = nullptr;
    void *ptr3 = nullptr;

    // 异步申请内存
    aclrtMemPoolMallocAsync(&ptr1, sizeof(uint64_t), testReusePool, stream1);
    aclrtMemPoolMallocAsync(&ptr2, sizeof(uint64_t), testReusePool, stream1);
    aclrtMemPoolMallocAsync(&ptr3, sizeof(uint64_t), testReusePool, stream1);
    aclrtMemPoolMallocAsync(&ptr0, sizeof(ArgsInfo), testReusePool, stream1);

    // 配置任务下发
    ArgsInfo usrArgs;
    usrArgs.input_x = ptr1
    usrArgs.input_y = ptr2;
    usrArgs.output_z = ptr3;

    error = aclrtMemcpyAsync(devPtr, sizeof(ArgsInfo), (void *)&usrArgs, sizeof(ArgsInfo), ACL_MEMCPY_HOST_TO_DEVICE, stream1);

    // 下发任务
    uint32_t blockDim = 32;
    aclrtLaunchKernelV2(funcHandle, blockDim, (void *)&usrArgs, sizeof(ArgsInfo), nullptr, stream1);

    // 异步释放内存，此前无需进行流同步
    aclrtMemPoolFreeAsync(ptr0, stream1);
    aclrtMemPoolFreeAsync(ptr1, stream1);
    aclrtMemPoolFreeAsync(ptr2, stream1);
    aclrtMemPoolFreeAsync(ptr3, stream1);

    // 流同步
    aclrtSynchronizeStream(stream1);

    // 销毁内存池、Stream和Context
    aclrtMemPoolDestroy(testReusePool);
    aclrtDestroyStream(stream1);
    aclrtDestroyContext(context);

    aclrtResetDevice(devid);
    aclFinalize();
    return 0;
}
```

---

<a class="method_anchor" id="aclrtMemPoolCreate"></a>

## aclrtMemPoolCreate

```c
aclError aclrtMemPoolCreate(aclrtMemPool *memPool, const aclrtMemPoolProps *poolProps)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84538 -->
- Ascend 960DT系列产品：支持
<!-- end id84538 -->
<!-- npu="950" id3039 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id3039 -->
<!-- npu="A3" id3040 -->
- Atlas A3系列产品：不支持
<!-- end id3040 -->
<!-- npu="910b" id3041 -->
- Atlas A2系列产品：支持
<!-- end id3041 -->
<!-- npu="310b" id3042 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id3042 -->
<!-- npu="310p" id3043 -->
- Atlas推理系列产品：不支持
<!-- end id3043 -->
<!-- npu="910" id3044 -->
- Atlas训练系列产品：不支持
<!-- end id3044 -->
<!-- npu="IPV350" id3045 -->
- IPV350：不支持
<!-- end id3045 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：不支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id1 -->

### 功能说明

创建内存池。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| memPool | 输出 | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |
| poolProps | 输入 | 内存池配置。类型定义请参见[aclrtMemPoolProps](25-04_Structs.md#aclrtMemPoolProps)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolDestroy"></a>

## aclrtMemPoolDestroy

```c
aclError aclrtMemPoolDestroy(const aclrtMemPool memPool)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84539 -->
- Ascend 960DT系列产品：支持
<!-- end id84539 -->
<!-- npu="950" id1555 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1555 -->
<!-- npu="A3" id1556 -->
- Atlas A3系列产品：不支持
<!-- end id1556 -->
<!-- npu="910b" id1557 -->
- Atlas A2系列产品：支持
<!-- end id1557 -->
<!-- npu="310b" id1558 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1558 -->
<!-- npu="310p" id1559 -->
- Atlas推理系列产品：不支持
<!-- end id1559 -->
<!-- npu="910" id1560 -->
- Atlas训练系列产品：不支持
<!-- end id1560 -->
<!-- npu="IPV350" id1561 -->
- IPV350：不支持
<!-- end id1561 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：不支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id2 -->

### 功能说明

销毁通过[aclrtMemPoolCreate](#aclrtMemPoolCreate)接口创建的内存池。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| memPool | 输入 | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolSetAttr"></a>

## aclrtMemPoolSetAttr

```c
aclError aclrtMemPoolSetAttr(aclrtMemPool memPool, aclrtMemPoolAttr attr, void *value)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84540 -->
- Ascend 960DT系列产品：支持
<!-- end id84540 -->
<!-- npu="950" id1485 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1485 -->
<!-- npu="A3" id1486 -->
- Atlas A3系列产品：不支持
<!-- end id1486 -->
<!-- npu="910b" id1487 -->
- Atlas A2系列产品：支持
<!-- end id1487 -->
<!-- npu="310b" id1488 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1488 -->
<!-- npu="310p" id1489 -->
- Atlas推理系列产品：不支持
<!-- end id1489 -->
<!-- npu="910" id1490 -->
- Atlas训练系列产品：不支持
<!-- end id1490 -->
<!-- npu="IPV350" id1491 -->
- IPV350：不支持
<!-- end id1491 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：不支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id3 -->

### 功能说明

设置属性值。

多次对同一个内存池的同一个属性值进行设置，以最后一次为准。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| memPool | 输入 | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |
| attr | 输入 | 指定属性。类型定义请参见[aclrtMemPoolAttr](25-02_Enumerations.md#aclrtMemPoolAttr)。 |
| value | 输入 | 指向写入属性值地址的指针，写入的数据，其类型需要与attr处指定属性的类型相同。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolGetAttr"></a>

## aclrtMemPoolGetAttr

```c
aclError aclrtMemPoolGetAttr(aclrtMemPool memPool, aclrtMemPoolAttr attr, void *value)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84541 -->
- Ascend 960DT系列产品：支持
<!-- end id84541 -->
<!-- npu="950" id1695 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1695 -->
<!-- npu="A3" id1696 -->
- Atlas A3系列产品：不支持
<!-- end id1696 -->
<!-- npu="910b" id1697 -->
- Atlas A2系列产品：支持
<!-- end id1697 -->
<!-- npu="310b" id1698 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1698 -->
<!-- npu="310p" id1699 -->
- Atlas推理系列产品：不支持
<!-- end id1699 -->
<!-- npu="910" id1700 -->
- Atlas训练系列产品：不支持
<!-- end id1700 -->
<!-- npu="IPV350" id1701 -->
- IPV350：不支持
<!-- end id1701 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：不支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id4 -->

### 功能说明

获取指定属性的值。

如果未通过[aclrtMemPoolSetAttr](#aclrtMemPoolSetAttr)接口设置相应属性，则获取该属性的默认值。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | :---: | --- |
| memPool | 输入 | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |
| attr | 输入 | 指定属性。类型定义请参见[aclrtMemPoolAttr](25-02_Enumerations.md#aclrtMemPoolAttr)。 |
| value | 输出 | 指向输出属性值地址的指针，该指针指向的类型需与attr处指定属性的类型相同。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolMallocAsync"></a>

## aclrtMemPoolMallocAsync

```c
aclError aclrtMemPoolMallocAsync(void **ptr, size_t size, aclrtMemPool memPool, aclrtStream stream)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**
### 产品支持情况

<!-- npu="960" id84542 -->
- Ascend 960DT系列产品：支持
<!-- end id84542 -->
<!-- npu="950" id1569 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1569 -->
<!-- npu="A3" id1570 -->
- Atlas A3系列产品：不支持
<!-- end id1570 -->
<!-- npu="910b" id1571 -->
- Atlas A2系列产品：支持
<!-- end id1571 -->
<!-- npu="310b" id1572 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1572 -->
<!-- npu="310p" id1573 -->
- Atlas推理系列产品：不支持
<!-- end id1573 -->
<!-- npu="910" id1574 -->
- Atlas训练系列产品：不支持
<!-- end id1574 -->
<!-- npu="IPV350" id1575 -->
- IPV350：不支持
<!-- end id1575 -->
<!-- npu="5162A" id5005 -->
- Hisilicon5162A：不支持
<!-- end id5005 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id5 -->

### 功能说明

从内存池中申请指定大小的内存，异步接口，不支持在图捕获（ACL Graph）场景下使用本接口。

### 参数说明

| 参数名  | 输入/输出 | 说明                                                         |
| ------- | :-------: | ------------------------------------------------------------ |
| ptr     |   输出    | 指向待分配内存地址的指针。                                   |
| size    |   输入    | 待分配的内存大小，单位Byte。                                 |
| memPool |   输入    | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |
| stream  |   输入    | 指定执行内存申请任务的Stream。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolFreeAsync"></a>

## aclrtMemPoolFreeAsync

```c
aclError aclrtMemPoolFreeAsync(void *ptr, aclrtStream stream)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84543 -->
- Ascend 960DT系列产品：支持
<!-- end id84543 -->
<!-- npu="950" id512 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id512 -->
<!-- npu="A3" id513 -->
- Atlas A3系列产品：不支持
<!-- end id513 -->
<!-- npu="910b" id514 -->
- Atlas A2系列产品：支持
<!-- end id514 -->
<!-- npu="310b" id515 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id515 -->
<!-- npu="310p" id516 -->
- Atlas推理系列产品：不支持
<!-- end id516 -->
<!-- npu="910" id517 -->
- Atlas训练系列产品：不支持
<!-- end id517 -->
<!-- npu="IPV350" id518 -->
- IPV350：不支持
<!-- end id518 -->
<!-- npu="5162A" id5006 -->
- Hisilicon5162A：不支持
<!-- end id5006 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id6 -->

### 功能说明

销毁通过[aclrtMemPoolMallocAsync](#aclrtMemPoolMallocAsync)接口申请的内存，仅将内存归还给内存池，而不是实际释放物理内存。异步接口。

### 参数说明

| 参数名  | 输入/输出 | 说明                                                         |
| ------- | :-------: | ------------------------------------------------------------ |
| ptr     |   输入    | 指向待释放内存地址的指针。                                   |
| stream  |   输入    | 指定执行内存释放任务的Stream。类型定义请参见[aclrtStream](25-05_Typedefs.md#aclrtStream)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolTrimTo"></a>

## aclrtMemPoolTrimTo

```c
aclError aclrtMemPoolTrimTo(aclrtMemPool memPool, size_t minBytesToKeep)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84544 -->
- Ascend 960DT系列产品：支持
<!-- end id84544 -->
<!-- npu="950" id1030 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1030 -->
<!-- npu="A3" id1031 -->
- Atlas A3系列产品：不支持
<!-- end id1031 -->
<!-- npu="910b" id1032 -->
- Atlas A2系列产品：支持
<!-- end id1032 -->
<!-- npu="310b" id1033 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id1033 -->
<!-- npu="310p" id1034 -->
- Atlas推理系列产品：不支持
<!-- end id1034 -->
<!-- npu="910" id1035 -->
- Atlas训练系列产品：不支持
<!-- end id1035 -->
<!-- npu="IPV350" id1036 -->
- IPV350：不支持
<!-- end id1036 -->
<!-- npu="5162A" id5007 -->
- Hisilicon5162A：不支持
<!-- end id5007 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id7 -->

### 功能说明

收缩内存池，保留指定大小的内存。

在调用[aclrtMemPoolFreeAsync](#aclrtMemPoolFreeAsync)接口释放内存时，内存仅归还给内存池，而不会实际释放物理内存，这可能导致内存持续被占用，进而使得[aclrtMemPoolMallocAsync](#aclrtMemPoolMallocAsync)接口无法申请新的内存。此时，可以调用aclrtMemPoolTrimTo接口主动收缩内存池，释放未使用的物理内存，而不影响当前正在使用的物理内存。

该接口只收缩传入内存池所在设备上的目标内存池，不会影响其他设备上的内存池。收缩按优先释放未被任务使用的缓存物理内存，正在被任务使用或暂时无法释放的物理内存会保留，因此返回成功仅表示收缩流程执行完成，不保证内存池保留的物理内存精确等于minBytesToKeep。

### 参数说明

| 参数名         | 输入/输出 | 说明                                                         |
| -------------- | :-------: | ------------------------------------------------------------ |
| memPool        |   输入    | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。 |
| minBytesToKeep |   输入    | 收缩内存池后，内存池中要保留的物理内存大小，单位Byte。       |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolSetAccess"></a>

## aclrtMemPoolSetAccess

```c
aclError aclrtMemPoolSetAccess(aclrtMemPool memPool, const aclrtMemAccessDesc *descList, size_t count)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84545 -->
- Ascend 960DT系列产品：支持
<!-- end id84545 -->
<!-- npu="950" id9501 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id9501 -->
<!-- npu="A3" id9502 -->
- Atlas A3系列产品：不支持
<!-- end id9502 -->
<!-- npu="910b" id9503 -->
- Atlas A2系列产品：不支持
<!-- end id9503 -->
<!-- npu="310b" id9504 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id9504 -->
<!-- npu="310p" id9505 -->
- Atlas推理系列产品：不支持
<!-- end id9505 -->
<!-- npu="910" id9506 -->
- Atlas训练系列产品：不支持
<!-- end id9506 -->
<!-- npu="IPV350" id9507 -->
- IPV350：不支持
<!-- end id9507 -->
<!-- npu="5162A" id9508 -->
- Hisilicon5162A：不支持
<!-- end id9508 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id8 -->

### 功能说明

设置其他Device访问本内存池的权限。

- 可通过 descList 批量设置多个Device的访问权限。调用本接口前，需确保内存池所属Device与descList中指定的Device之间已建立对等访问关系，否则返回失败。调用[aclrtDeviceCanAccessPeer](04_device_management.md#aclrtDeviceCanAccessPeer)查询两个Device之间是否支持数据交互，调用[aclrtDeviceEnablePeerAccess](04_device_management.md#aclrtDeviceEnablePeerAccess)开启两个Device之间的数据交互。
- 已授予权限的Device不能直接更改授予其他权限：重复设置ACL_RT_MEM_ACCESS_FLAGS_READ或ACL_RT_MEM_ACCESS_FLAGS_READWRITE会返回失败，需先将flags设置为ACL_RT_MEM_ACCESS_FLAGS_NONE撤销权限，再授予新权限（例如READ → NONE → READWRITE）。
- 撤销访问权限（flags为ACL_RT_MEM_ACCESS_FLAGS_NONE）时，不校验对等访问关系。

### 参数说明

| 参数名   | 输入/输出 | 说明                                                         |
| -------- | :-------: | ------------------------------------------------------------ |
| memPool  |   输入    | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。<br>必须为[aclrtMemPoolCreate](#aclrtMemPoolCreate)接口创建且未销毁的内存池。 |
| descList |   输入    | 内存访问配置数组，包含内存访问保护标志、内存所在位置等。类型定义请参见[aclrtMemAccessDesc](25-04_Structs.md#aclrtMemAccessDesc)。<br>数组长度由count指定。<br>descList[i].location.type仅支持设置为ACL_MEM_LOCATION_TYPE_DEVICE。<br>descList[i].location.id为Device ID，可调用[aclrtGetDeviceCount](04_device_management.md#aclrtGetDeviceCount)接口获取可用的Device数量，取值范围为[0, (可用的Device数量-1)]，且不能为内存池所属的Device。<br>descList[i].flags仅支持设置为ACL_RT_MEM_ACCESS_FLAGS_NONE、ACL_RT_MEM_ACCESS_FLAGS_READ或ACL_RT_MEM_ACCESS_FLAGS_READWRITE。<br>descList[i].rsv为预留字段，固定设置为全0。 |
| count    |   输入    | descList数组长度，取值范围为[0, 65]。<br>取值为0时，本接口不做任何处理，直接返回成功。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>

<a class="method_anchor" id="aclrtMemPoolGetAccess"></a>

## aclrtMemPoolGetAccess

```c
aclError aclrtMemPoolGetAccess(aclrtMemPool memPool, const aclrtMemLocation *location, aclrtMemAccessFlags *flags)
```

**须知：本接口为试验特性，后续版本可能会存在变更，不支持应用于生产环境中。**

### 产品支持情况

<!-- npu="960" id84546 -->
- Ascend 960DT系列产品：支持
<!-- end id84546 -->
<!-- npu="950" id9511 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id9511 -->
<!-- npu="A3" id9512 -->
- Atlas A3系列产品：不支持
<!-- end id9512 -->
<!-- npu="910b" id9513 -->
- Atlas A2系列产品：不支持
<!-- end id9513 -->
<!-- npu="310b" id9514 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id9514 -->
<!-- npu="310p" id9515 -->
- Atlas推理系列产品：不支持
<!-- end id9515 -->
<!-- npu="910" id9516 -->
- Atlas训练系列产品：不支持
<!-- end id9516 -->
<!-- npu="IPV350" id9517 -->
- IPV350：不支持
<!-- end id9517 -->
<!-- npu="5162A" id9518 -->
- Hisilicon5162A：不支持
<!-- end id9518 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-10_ordered_stream_memory_allocation_res.md#id9 -->

### 功能说明

获取指定Device访问本内存池的权限。

如果未通过[aclrtMemPoolSetAccess](#aclrtMemPoolSetAccess)接口设置该Device的访问权限，则获取到的权限为ACL_RT_MEM_ACCESS_FLAGS_NONE。

### 参数说明

| 参数名   | 输入/输出 | 说明                                                         |
| -------- | :-------: | ------------------------------------------------------------ |
| memPool  |   输入    | 内存池实例。类型定义请参见[aclrtMemPool](25-05_Typedefs.md#aclrtMemPool)。<br>必须为[aclrtMemPoolCreate](#aclrtMemPoolCreate)接口创建且未销毁的内存池。 |
| location |   输入    | 待查询权限的Device位置。类型定义请参见[aclrtMemLocation](25-04_Structs.md#aclrtMemLocation)。<br>location.type仅支持设置为ACL_MEM_LOCATION_TYPE_DEVICE。<br>location.id为Device ID，可调用[aclrtGetDeviceCount](04_device_management.md#aclrtGetDeviceCount)接口获取可用的Device数量，取值范围为[0, (可用的Device数量-1)]。 |
| flags    |   输出    | 访问权限。类型定义请参见[aclrtMemAccessFlags](25-02_Enumerations.md#aclrtMemAccessFlags)。 |

### 返回值说明

返回0表示成功，返回其他值表示失败，请参见[aclError](25-01_aclError.md#aclError)。

<br>
<br>
<br>
