# Structs

struct 类型数据。

<br>

- [aclCANNPackageVersion](#aclCANNPackageVersion)
- [acldumpTensorInfo](#acldumpTensorInfo)
- [aclmdlRICondTaskParams](#aclmdlRICondTaskParams)
- [aclmdlRIEventRecordTaskParams](#aclmdlRIEventRecordTaskParams)
- [aclmdlRIEventResetTaskParams](#aclmdlRIEventResetTaskParams)
- [aclmdlRIEventWaitTaskParams](#aclmdlRIEventWaitTaskParams)
- [aclmdlRIHostTaskParams](#aclmdlRIHostTaskParams)
- [aclmdlRIKernelTaskParams](#aclmdlRIKernelTaskParams)
- [aclmdlRISimtKernelTaskParams](#aclmdlRISimtKernelTaskParams)
- [aclmdlRIMemcpy2DTaskParams](#aclmdlRIMemcpy2DTaskParams)
- [aclmdlRIMemcpyBatchTaskParams](#aclmdlRIMemcpyBatchTaskParams)
- [aclmdlRIMemcpyTaskParams](#aclmdlRIMemcpyTaskParams)
- [aclmdlRIMemsetTaskParams](#aclmdlRIMemsetTaskParams)
- [aclmdlRINotifyRecordTaskParams](#aclmdlRINotifyRecordTaskParams)
- [aclmdlRINotifyWaitTaskParams](#aclmdlRINotifyWaitTaskParams)
- [aclmdlRITaskParams](#aclmdlRITaskParams)
- [aclmdlRIValueWaitTaskParams](#aclmdlRIValueWaitTaskParams)
- [aclmdlRIValueWriteTaskParams](#aclmdlRIValueWriteTaskParams)
- [aclrtAddrRange](#aclrtAddrRange)
- [aclrtAicAivTaskUpdateAttr](#aclrtAicAivTaskUpdateAttr)
- [aclrtBarrierCmoInfo](#aclrtBarrierCmoInfo)
- [aclrtBarrierTaskInfo](#aclrtBarrierTaskInfo)
- [aclrtBinaryLoadOption](#aclrtBinaryLoadOption)
- [aclrtBinaryLoadOptions](#aclrtBinaryLoadOptions)
- [aclrtBinaryLoadOptionValue](#aclrtBinaryLoadOptionValue)
- [aclrtCntNotifyRecordInfo](#aclrtCntNotifyRecordInfo)
- [aclrtCntNotifyWaitInfo](#aclrtCntNotifyWaitInfo)
- [aclrtDeviceSuspendConfig](#aclrtDeviceSuspendConfig)
- [aclrtDropoutBitmaskInfo](#aclrtDropoutBitmaskInfo)
- [aclrtIpcEventHandle](#aclrtIpcEventHandle)
- [aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr)
- [aclrtLaunchKernelCfg](#aclrtLaunchKernelCfg)
- [aclrtMallocAttribute](#aclrtMallocAttribute)
- [aclrtMallocConfig](#aclrtMallocConfig)
- [aclrtMemAccessDesc](#aclrtMemAccessDesc)
- [aclrtMemcpyBatchAttr](#aclrtMemcpyBatchAttr)
- [aclrtMemLocation](#aclrtMemLocation)
- [aclrtMemManagedLocation](#aclrtMemManagedLocation)
- [aclrtMemPoolProps](#aclrtMemPoolProps)
- [aclrtMemUceInfo](#aclrtMemUceInfo)
- [aclrtMemUsageInfo](#aclrtMemUsageInfo)
- [aclrtNormalDisInfo](#aclrtNormalDisInfo)
- [aclrtPhysicalMemProp](#aclrtPhysicalMemProp)
- [aclrtPlaceHolderInfo](#aclrtPlaceHolderInfo)
- [aclrtPtrAttributes](#aclrtPtrAttributes)
- [aclrtRandomNumFuncParaInfo](#aclrtRandomNumFuncParaInfo)
- [aclrtRandomNumTaskInfo](#aclrtRandomNumTaskInfo)
- [aclrtRandomParaInfo](#aclrtRandomParaInfo)
- [aclrtRandomTaskUpdateAttr](#aclrtRandomTaskUpdateAttr)
- [aclrtServerPid](#aclrtServerPid)
- [aclrtSnapShotBackupArgs](#aclrtSnapShotBackupArgs)
- [aclrtSnapShotRestoreArgs](#aclrtSnapShotRestoreArgs)
- [aclrtStreamAttrValue](#aclrtStreamAttrValue)
- [aclrtStreamBatchMemOpParams](#aclrtStreamBatchMemOpParams)
- [aclrtTaskUpdateInfo](#aclrtTaskUpdateInfo)
- [aclrtTimeoutUs](#aclrtTimeoutUs)
- [aclrtUniformDisInfo](#aclrtUniformDisInfo)
- [aclrtUpdateTaskAttrVal](#aclrtUpdateTaskAttrVal)
- [aclrtUtilizationInfo](#aclrtUtilizationInfo)
- [aclrtUuid](#aclrtUuid)
- [dim3](#dim3)

<br>

<a id="aclrtAddrRange"></a>

## aclrtAddrRange

```c
typedef struct aclrtAddrRange {
    void *startAddr;
    void *endAddr;
} aclrtAddrRange;
```

### 成员说明

| 成员名 | 说明 |
| --- | --- |
| startAddr | 地址范围的起始地址。 |
| endAddr | 地址范围的结束地址。 |

<br>

<a id="aclCANNPackageVersion"></a>

## aclCANNPackageVersion

```c
#define ACL_PKG_VERSION_MAX_SIZE       128
#define ACL_PKG_VERSION_PARTS_MAX_SIZE 64

typedef struct aclCANNPackageVersion {
    char version[ACL_PKG_VERSION_MAX_SIZE];               // 完整版本号
    char majorVersion[ACL_PKG_VERSION_PARTS_MAX_SIZE];    // 主版本号
    char minorVersion[ACL_PKG_VERSION_PARTS_MAX_SIZE];    // 次版本号
    char releaseVersion[ACL_PKG_VERSION_PARTS_MAX_SIZE];  // 发布号，如果查询不到，就补0
    char patchVersion[ACL_PKG_VERSION_PARTS_MAX_SIZE];    // 补丁版本号，如果查询不到，就补0
    char reserved[ACL_PKG_VERSION_MAX_SIZE];
} aclCANNPackageVersion;
```

<br>

<a id="acldumpTensorInfo"></a>

## acldumpTensorInfo

```c
#define ACL_DUMP_MAX_SHAPE_NUM 25

typedef struct acldumpTensorInfo {
    acldumpTensorType type;
    size_t tensorSize;
    int32_t format;
    int32_t dataType;
    int64_t* tensorAddr;
    acldumpTensorAddressType addrType;
    acldumpTensorPlacement placement;
    uint32_t argsOffset;
    uint32_t shapeNum;
    uint32_t originShapeNum;
    uint64_t shape[ACL_DUMP_MAX_SHAPE_NUM];
    uint64_t originShape[ACL_DUMP_MAX_SHAPE_NUM];
} acldumpTensorInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| type | tensor类型。类型定义请参见[acldumpTensorType](25-02_Enumerations.md#acldumpTensorType)。 |
| tensorSize | tensor大小，单位Byte。 |
| format | tensor数据格式。类型定义值请参见[aclFormat](25-02_Enumerations.md#aclFormat)。 |
| dataType | tensor数据类型。类型定义值请参见[aclDataType](25-02_Enumerations.md#aclDataType)。 |
| tensorAddr | tensor地址。 |
| addrType | tensor地址类型。类型定义请参见[acldumpTensorAddressType](25-02_Enumerations.md#acldumpTensorAddressType)。 |
| placement | tensor数据位置。类型定义请参见[acldumpTensorPlacement](25-02_Enumerations.md#acldumpTensorPlacement)。 |
| argsOffset | tensor基于算子首参数的偏移位置。 |
| shapeNum | tensor shape有效维度大小，不超过ACL_DUMP_MAX_SHAPE_NUM。 |
| originShapeNum | tensor原始shape有效维度大小，不超过ACL_DUMP_MAX_SHAPE_NUM。 |
| shape | tensor shape维度数组。 |
| originShape | tensor原始shape维度数组。 |

<br>

<a id="aclmdlRICondTaskParams"></a>

## aclmdlRICondTaskParams

```c
typedef struct tagAclmdlRICondTaskParams {
    aclmdlRICondHandle handle;
    aclmdlRICondTaskType type;
    uint32_t size;
    aclmdlRI* modelRIArray;
} aclmdlRICondTaskParams;
```

| 成员名 | 说明 |
| --- | --- |
| handle | 条件句柄。类型定义请参见[aclmdlRICondHandle](25-05_Typedefs.md#aclmdlRICondHandle)。 |
| type | 条件类型。类型定义请参见[aclmdlRICondTaskType](25-02_Enumerations.md#aclmdlRICondTaskType)。 |
| size | 分支数量。IF条件取1或2，WHILE条件取1，SWITCH条件取大于0的值。 |
| modelRIArray | 子图模型运行实例数组。类型定义请参见[aclmdlRI](25-05_Typedefs.md#aclmdlRI)。 |

<br>

<a id="aclmdlRIEventRecordTaskParams"></a>

## aclmdlRIEventRecordTaskParams

```c
typedef struct aclmdlRIEventRecordTaskParams {
    aclrtEvent event;
    uint32_t eventFlag;
    uint32_t recordFlag;
} aclmdlRIEventRecordTaskParams;
```
当aclmdlRIEventRecordTaskParams作为查询接口的输出时，若recordFlag为ACL_EVENT_RECORD_DEFAULT，则此时event不支持进行同步或查询操作。

| 成员名称 | 描述 |
| --- | --- |
| event | 指定Event。类型定义请参见[aclrtEvent](25-05_Typedefs.md#aclrtEvent)。<br>设置时传入的句柄必须有效，且该Event须通过aclrtCreateEventExWithFlag接口创建，创建时的flag仅支持ACL_EVENT_SYNC或ACL_EVENT_SYNC与ACL_EVENT_TIME_LINE的组合。新Event须与被更新任务归属同一个Context。在同一个模型运行实例内，同一个Event不可同时供多个External Event Record任务使用，也不能同时用于External Event Record和External Event Wait任务。 |
| eventFlag | Event flag。请参见aclrtCreateEventWithFlag或[aclrtCreateEventExWithFlag](07_event_management.md#aclrtCreateEventExWithFlag)中的flag说明。<br>设置该参数时须与event的创建flag保持一致；更新前后Event的创建flag仅允许在ACL_EVENT_TIME_LINE位上存在差异。 |
| recordFlag | 指定记录动作的行为。 recordFlag取值如下：当recordFlag为ACL_EVENT_RECORD_DEFAULT时，表示默认行为，适用于普通场景，等价于aclrtRecordEvent接口。当recordFlag为ACL_EVENT_RECORD_EXTERNAL时，仅适用于图捕获场景，当用户正在把Stream上的任务捕获成计算图时，带上这个flag，本次记录的事件对外部可见，用于实现图和外部Stream之间做同步、以及实现图和图之间做同步。非图捕获场景下，flag为ACL_EVENT_RECORD_EXTERNAL时，返回报错。<br>设置时仅支持ACL_EVENT_RECORD_EXTERNAL。 |

<br>

<a id="aclmdlRIEventResetTaskParams"></a>

## aclmdlRIEventResetTaskParams

```c
typedef struct aclmdlRIEventResetTaskParams {
    aclrtEvent event;
    uint32_t eventFlag;
    uint32_t resetFlag;
} aclmdlRIEventResetTaskParams;
```
当aclmdlRIEventResetTaskParams作为查询接口的输出时，event不支持进行同步或查询操作。

| 成员名称 | 描述 |
| --- | --- |
| event | 指定Event。类型定义请参见[aclrtEvent](25-05_Typedefs.md#aclrtEvent)。 |
| eventFlag | Event flag。请参见[aclrtCreateEventExWithFlag](07_event_management.md#aclrtCreateEventExWithFlag)中的flag说明。 |
| resetFlag | 预留参数，默认值为0。 |

<br>

<a id="aclmdlRIEventWaitTaskParams"></a>

## aclmdlRIEventWaitTaskParams

```c
typedef struct aclmdlRIEventWaitTaskParams {
    aclrtEvent event;
    uint32_t eventFlag;
    uint32_t waitFlag;
} aclmdlRIEventWaitTaskParams;
```
当aclmdlRIEventWaitTaskParams作为查询接口的输出时，若waitFlag为ACL_EVENT_WAIT_DEFAULT，则此时event不支持进行同步或查询操作。

| 成员名称 | 描述 |
| --- | --- |
| event | 指定Event。类型定义请参见[aclrtEvent](25-05_Typedefs.md#aclrtEvent)。<br>设置时传入的句柄必须有效，且该Event须通过aclrtCreateEventExWithFlag接口创建，创建时的flag仅支持ACL_EVENT_SYNC或ACL_EVENT_SYNC与ACL_EVENT_TIME_LINE的组合。新Event须与被更新任务属于同一个Context。同一个模型运行实例中，已用于External Event Wait或External Event Record任务的Event不能作为新Event。调用aclmdlRITaskSetParams替换等待的Event后，在下次执行模型使更新生效前，原Event仍不能用于其他External Event Wait或External Event Record任务。 |
| eventFlag | Event flag。请参见[aclrtCreateEventExWithFlag](07_event_management.md#aclrtCreateEventExWithFlag)中的flag说明。<br>设置该参数时须与event的创建flag保持一致；更新前后Event的创建flag仅允许在ACL_EVENT_TIME_LINE位上存在差异。 |
| waitFlag | 指定等待动作的行为。waitFlag取值如下：当waitFlag为ACL_EVENT_WAIT_DEFAULT时，表示默认标记，适用于普通场景，等价于aclrtStreamWaitEventWithTimeout接口。当waitFlag为ACL_EVENT_WAIT_EXTERNAL时，图捕获场景专用，当用户正在把Stream上的任务捕获成计算图时，带上这个flag，表示本次等待一个图之外的事件，用于实现图和外部Stream之间做同步、以及实现图和图之间做同步。<br>设置时仅支持ACL_EVENT_WAIT_EXTERNAL。 |

调用aclmdlRITaskSetParams更新Event Wait任务参数时，还需满足以下约束：

- 仅支持更新在图捕获过程中通过aclrtStreamWaitEventWithFlag接口下发的任务，且捕获时flag须为ACL_EVENT_WAIT_EXTERNAL、timeout须为0。

<br>

<a id="aclmdlRIHostTaskParams"></a>

## aclmdlRIHostTaskParams

```c
typedef struct aclmdlRIHostTaskParams {
    aclrtHostFunc fn;
    void* userData;
} aclmdlRIHostTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| fn | 指定要增加的回调函数，设置时不能为nullptr。<br>回调函数的函数原型为：<br>typedef void (*aclrtHostFunc)(void*args) |
| userData | 待传递给回调函数的用户数据。 |

调用aclmdlRITaskSetParams更新Host回调任务参数时，仅支持更新通过aclrtLaunchHostFunc下发、且不采用用户线程执行回调的任务。

<br>

<a id="aclmdlRIKernelTaskParams"></a>

## aclmdlRIKernelTaskParams

```c
typedef struct aclmdlRIKernelTaskParams {
    void* funcHandle;
    aclrtLaunchKernelCfg* cfg;
    void* args;
    uint32_t isHostArgs;
    size_t argsSize;
    uint32_t numBlocks;
    aclrtKernelArgsType argsType;
    union {
        void** argsArray;
        struct {
            void* hostArgs;
            size_t hostArgsSize;
            aclrtPlaceHolderInfo* placeHolderArray;
            size_t placeHolderNum;
        } hostBuffer;
        struct {
            void* deviceArgs;
            size_t deviceArgsSize;
        } deviceBuffer;
    };
    uint32_t rsv[2];
} aclmdlRIKernelTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| funcHandle | 核函数指针。此处可以是`__global__`声明的核函数名（比如myKernel，仅适用于Ascend C语言开发自定义算子并基于毕昇编译器进行Host和Device代码混合编译的场景），也可以是[aclrtFuncHandle](25-05_Typedefs.md#aclrtFuncHandle)类型的核函数句柄。 |
| cfg | 下发算子任务的配置信息。查询接口中固定返回nullptr，仅设置接口使用，不指定配置时可为nullptr。类型定义请参见[aclrtLaunchKernelCfg](#aclrtLaunchKernelCfg)。 |
| args | 存放核函数所有入参数据的地址指针。兼容保留的旧形态字段：设置接口在argsType为0时，按本字段与isHostArgs、argsSize解释入参；查询接口返回任务实际加载使用的参数地址（Device内存）。推荐改用argsType对应的union成员表达入参数据地址。 |
| isHostArgs | 标识args的内存属性。兼容保留的旧形态字段，设置接口仅在argsType为0时生效；查询接口固定返回0。<br>取值如下：<br><br>  - 0：Device内存。<br>  - 1：Host内存。 |
| argsSize | args参数处的内存大小，单位Byte。兼容保留的旧形态字段，设置接口仅在argsType为0时生效；查询接口返回任务实际加载使用的参数大小。推荐改用argsType对应的union成员表达入参数据大小。 |
| numBlocks | 指定核函数将会在几个核上执行。 |
| argsType | 参数形态。类型定义请参见[aclrtKernelArgsType](25-02_Enumerations.md#aclrtKernelArgsType)。<br>查询接口（aclmdlRITaskGetParams）返回该任务实际的参数形态。<br>设置接口（aclmdlRITaskSetParams）推荐使用aclrtKernelArgsType中枚举值，并填写union中对应成员。argsType为0时兼容旧形态字段args、isHostArgs、argsSize。 |
| argsArray | 参数指针数组（ACL_RT_KERNEL_ARGS_ARRAY形态）。查询接口输出，指向Runtime内部只读内存，在下次设置或任务销毁后失效；设置接口输入，各元素指向用户参数数据，参数数组需与核函数参数的顺序与数量一一对应，否则会导致未定义行为。 |
| hostBuffer.hostArgs | 存放核函数所有入参数据的Host内存地址指针（ACL_RT_KERNEL_ARGS_HOST_BUFFER形态）。查询接口输出指向Runtime内部只读内存，在下次设置或任务销毁后失效。 |
| hostBuffer.hostArgsSize | hostBuffer.hostArgs参数值的大小，单位为Byte。 |
| hostBuffer.placeHolderArray | placeholder参数数组。类型定义请参见[aclrtPlaceHolderInfo](#aclrtPlaceHolderInfo)。 |
| hostBuffer.placeHolderNum | placeholder参数数组的大小。 |
| deviceBuffer.deviceArgs | 存放核函数所有入参数据的Device内存地址指针（ACL_RT_KERNEL_ARGS_DEVICE_BUFFER形态），设置时零拷贝。查询接口原样返回设置时提供的Device指针（零拷贝，用户持有其所有权）。<br>调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新Kernel任务参数时，调用者负责保证deviceBuffer.deviceArgs指向的Device内存在使用期间有效。不得将Runtime管理的原始Device参数地址直接作为deviceBuffer.deviceArgs传入；需要复用其内容时，应先建立独立副本，避免更新过程中旧内存被释放。 |
| deviceBuffer.deviceArgsSize | deviceBuffer.deviceArgs参数值的大小，单位为Byte。 |
| rsv | 预留参数。 |

<br>

<a id="aclmdlRISimtKernelTaskParams"></a>

## aclmdlRISimtKernelTaskParams

```c
typedef struct aclmdlRISimtKernelTaskParams {
    void* func;
    uint32_t gridDimX;
    uint32_t gridDimY;
    uint32_t gridDimZ;
    uint32_t blockDimX;
    uint32_t blockDimY;
    uint32_t blockDimZ;

    size_t dynUbufSize;
    aclrtLaunchKernelCfg* cfg;
    aclrtKernelArgsType argsType;
    uint8_t rsv0[4];
    union {
        void** argsArray;
        struct {
            void* hostArgs;
            size_t hostArgsSize;
            aclrtPlaceHolderInfo* placeHolderArray;
            size_t placeHolderNum;
        } hostBuffer;
    };
} aclmdlRISimtKernelTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| func | 核函数指针。此处可以是`__global__`声明的核函数名（比如myKernel，仅适用于Ascend C语言开发自定义算子并基于毕昇编译器进行Host和Device代码混合编译的场景），也可以是[aclrtFuncHandle](25-05_Typedefs.md#aclrtFuncHandle)类型的核函数句柄。 |
| gridDimX / gridDimY / gridDimZ | 线程块网格，由多个线程块（Thread Block）组成。Grid采用三维结构，其维度X、Y和Z分别表示各方向的线程块数量。X的取值范围为[1, 2147483647]，Y和Z的取值范围均为[1, 65535]。 |
| blockDimX / blockDimY / blockDimZ | 线程块（Thread Block），采用三维结构，其维度X、Y和Z分别表示线程块中三个维度的线程数，各维度取值范围均为[1, 2048]，且X、Y、Z的乘积不得超过2048。 |
| dynUbufSize | 用于指定SIMT（Single Instruction Multiple Thread）算子执行时需要的UB（Unified Buffer，统一缓冲区）动态内存大小，单位Byte。 |
| cfg | 任务下发的配置信息。类型定义请参见[aclrtLaunchKernelCfg](#aclrtLaunchKernelCfg)。<br>不指定配置时，此处可传NULL。查询时返回NULL，仅设置时使用。 |
| argsType | 参数形态，仅支持ACL_RT_KERNEL_ARGS_ARRAY和ACL_RT_KERNEL_ARGS_HOST_BUFFER。类型定义请参见[aclrtKernelArgsType](25-02_Enumerations.md#aclrtKernelArgsType)。 |
| argsArray | 参数数组指针。<br/>参数数组中的每个元素均指向核函数参数数据在Host侧的内存地址。 |
| hostBuffer.hostArgs | 存放核函数所有入参数据的Host内存地址指针。 |
| hostBuffer.hostArgsSize | hostBuffer.hostArgs参数值的大小，单位为Byte。 |
| hostBuffer.placeHolderArray | placeholder参数数组。类型定义请参见[aclrtPlaceHolderInfo](#aclrtPlaceHolderInfo)。 |
| hostBuffer.placeHolderNum | placeholder参数数组的大小。 |
| rsv0 | 预留参数，置零。 |

<br>

<a id="aclmdlRIMemcpy2DTaskParams"></a>

## aclmdlRIMemcpy2DTaskParams

```c
typedef struct aclmdlRIMemcpy2DTaskParams {
    void* dst;
    void* src;
    size_t dpitch;
    size_t spitch;
    size_t width;
    size_t height;
    aclrtMemcpyKind kind;
} aclmdlRIMemcpy2DTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| dst | 目的内存地址指针。 |
| src | 源内存地址指针。 |
| dpitch | 目的内存中相邻两行数据的地址距离。 |
| spitch | 源内存中相邻两行数据的地址距离。 |
| width | 待复制的数据宽度，单位Byte。取值说明请参见[aclrtMemcpy2dAsync](11-03_memory_copy_and_set.md#aclrtMemcpy2dAsync)中的width说明。 |
| height | 待复制的数据高度，即待复制的数据行数。取值说明请参见[aclrtMemcpy2dAsync](11-03_memory_copy_and_set.md#aclrtMemcpy2dAsync)中的height说明。 |
| kind | 内存复制的类型。类型定义请参见[aclrtMemcpyKind](25-02_Enumerations.md#aclrtMemcpyKind)。 |

返回当前任务中保存的二维内存复制参数。一次二维内存复制由多个任务执行时，width和height仍返回创建当前任务时传入的值。

<br>

<a id="aclmdlRIMemcpyBatchTaskParams"></a>

## aclmdlRIMemcpyBatchTaskParams

```c
typedef struct aclmdlRIMemcpyBatchTaskParams {
    void** dsts;
    size_t* destMaxs;
    void** srcs;
    size_t* sizes;
    size_t numBatches;
    aclrtMemcpyBatchAttr* attrs;
    size_t* attrsIndexes;
    size_t numAttrs;
} aclmdlRIMemcpyBatchTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| dsts | 目的内存地址数组。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| destMaxs | 内存复制最大长度数组，用于存放当前任务中各目的内存地址的剩余内存长度，单位Byte。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| srcs | 源内存地址数组。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| sizes | 内存复制长度数组，用于存放当前任务中各子拷贝的内存大小，单位Byte。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| numBatches | dsts、destMaxs、srcs和sizes数组的长度。 |
| attrs | 内存复制属性数组。类型定义请参见[aclrtMemcpyBatchAttr](#aclrtMemcpyBatchAttr)。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| attrsIndexes | 内存复制属性索引数组，用于指定attrs数组中每个条目适用的复制范围。attrs[k]中指定的属性将应用于从attrsIndexes[k]到attrsIndexes[k+1] - 1的复制操作，同时attrs[numAttrs-1]将应用于从attrsIndexes[numAttrs-1]到numBatches - 1的复制操作。attrsIndexes的首个条目为0。<br>该数组由Runtime负责管理，调用者不得修改或释放。该数组在任务销毁前始终有效。 |
| numAttrs | attrs和attrsIndexes数组的长度。 |

返回当前任务中各子拷贝的参数。批量内存复制中的一个子拷贝由多个任务执行时，srcs、dsts和sizes返回当前任务对应的源内存地址、目的内存地址和内存复制长度。

<br>

<a id="aclmdlRIMemcpyTaskParams"></a>

## aclmdlRIMemcpyTaskParams

```c
typedef struct aclmdlRIMemcpyTaskParams {
    void* dst;
    void* src;
    size_t count;
    aclrtMemcpyKind kind;
} aclmdlRIMemcpyTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| dst | 目的内存地址指针。<br>设置时不能为nullptr，更新前后所指内存的Host、Device属性及所属Device不能改变。 |
| src | 源内存地址指针。<br>设置时不能为nullptr，更新前后所指内存的Host、Device属性及所属Device不能改变。 |
| count | 内存复制的长度，单位Byte。<br>设置时不能超过首次捕获时为该任务预留的内存拷贝容量。 |
| kind | 内存复制的类型。类型定义请参见[aclrtMemcpyKind](25-02_Enumerations.md#aclrtMemcpyKind)。<br>设置时必须与捕获时指定的值一致。 |

调用aclmdlRITaskGetParams查询时，返回当前任务的内存拷贝参数。

调用aclmdlRITaskSetParams更新Memcpy任务参数时，还需满足以下约束：

- 仅支持更新通过aclrtMemcpyAsync下发的任务。
- 采用统一总线（Unified Bus）协议的异步内存拷贝任务不支持参数更新。
- aclmdlRITaskParams.taskGrp和opInfoPtr必须为nullptr，opInfoSize必须为0。

<br>

<a id="aclmdlRIMemsetTaskParams"></a>

## aclmdlRIMemsetTaskParams

```c
typedef struct aclmdlRIMemsetTaskParams {
    void* devPtr;
    int32_t value;
    size_t count;
    uint32_t elementSize;
} aclmdlRIMemsetTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| devPtr | 内存起始地址的指针。<br>设置时不能为nullptr，所指内存的位置类型、所属Device及内存页大小须与首次捕获时一致。elementSize为4时，devPtr须按4字节对齐。 |
| value | 内存初始化的值。查询时返回传入的完整值。<br>elementSize为1时，使用该值的低8位填充每个字节。elementSize为4时，使用该值的全部32位填充每个元素。 |
| count | 需要设置为指定值的元素个数。elementSize为1时，表示内存长度，单位Byte。elementSize为4时，表示所填充的32位无符号整数值的数量。<br>更新时，取值为0表示本次执行不填充内存。<br>实际填充的字节数为count × elementSize，不能超过从devPtr开始的可写内存长度，也不能超过首次捕获时为该任务预留的内存初始化容量。超出该容量时，即使参数设置成功，后续执行模型也可能失败。 |
| elementSize | 每个元素的大小，单位Byte。<br>通过aclrtMemsetAsync下发的任务按字节填充，查询时返回1，更新时必须设为1。<br>通过aclrtMemsetD32Async下发的任务按32位无符号整数填充，查询时返回4，更新时必须设为4。 |

调用aclmdlRITaskGetParams查询时，返回当前任务的内存初始化参数。若已成功调用aclmdlRITaskSetParams设置参数，则返回最近一次成功设置的参数。

aclmdlRITaskSetParams仅支持更新通过aclrtMemsetAsync或aclrtMemsetD32Async下发的内存初始化任务的参数。

<br>

<a id="aclmdlRINotifyRecordTaskParams"></a>

## aclmdlRINotifyRecordTaskParams

```c
typedef struct aclmdlRINotifyRecordTaskParams {
    aclrtNotify notify;
} aclmdlRINotifyRecordTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| notify | 指定Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |

<br>

<a id="aclmdlRINotifyWaitTaskParams"></a>

## aclmdlRINotifyWaitTaskParams

```c
typedef struct aclmdlRINotifyWaitTaskParams {
    aclrtNotify notify;
    uint32_t timeout;
} aclmdlRINotifyWaitTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| notify | 需等待的Notify。类型定义请参见[aclrtNotify](25-05_Typedefs.md#aclrtNotify)。 |
| timeout | 等待的超时时间。<br>取值说明如下：<br>  - 0：表示永久等待；<br>  - >0：配置具体的超时时间，单位是毫秒。 |

<br>

<a id="aclmdlRITaskParams"></a>

## aclmdlRITaskParams

```c
typedef struct aclmdlRITaskParams {
    aclmdlRITaskType type;
    uint32_t rsv0[3];
    aclrtTaskGrp taskGrp;
    void* opInfoPtr;
    size_t opInfoSize;
    uint8_t rsv1[32];

    union {
        uint8_t rsv2[128];
        struct aclmdlRIKernelTaskParams kernelTaskParams;
        struct aclmdlRISimtKernelTaskParams simtKernelTaskParams;
        struct aclmdlRIEventRecordTaskParams eventRecordTaskParams;
        struct aclmdlRIEventWaitTaskParams eventWaitTaskParams;
        struct aclmdlRIEventResetTaskParams eventResetTaskParams;
        struct aclmdlRIValueWriteTaskParams valueWriteTaskParams;
        struct aclmdlRIValueWaitTaskParams valueWaitTaskParams;
        struct aclmdlRIMemcpyTaskParams memcpyTaskParams;
        struct aclmdlRIMemcpy2DTaskParams memcpy2DTaskParams;
        struct aclmdlRIMemsetTaskParams memsetTaskParams;
        struct aclmdlRIMemcpyBatchTaskParams memcpyBatchTaskParams;
        struct aclmdlRIHostTaskParams hostTaskParams;
        struct tagAclmdlRICondTaskParams condTaskParams;
        struct aclmdlRINotifyRecordTaskParams notifyRecordTaskParams;
        struct aclmdlRINotifyWaitTaskParams notifyWaitTaskParams;
    };
} aclmdlRITaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| type | 任务类型。类型定义请参见[aclmdlRITaskType](25-02_Enumerations.md#aclmdlRITaskType)。 |
| rsv0 | 预留参数。 |
| taskGrp | 标识任务组的句柄。类型定义请参见[aclrtTaskGrp](25-05_Typedefs.md#aclrtTaskGrp)。<br>该参数作为查询接口的输出。调用aclmdlRITaskSetParams更新非算子任务（type不为ACL_MODEL_RI_TASK_KERNEL）的参数时，必须将该参数设置为nullptr。 |
| opInfoPtr | 算子Shape信息的地址指针。<br>调用aclmdlRITaskSetParams更新Event Wait或内存初始化任务参数时，该参数必须为nullptr。 |
| opInfoSize | 算子Shape信息的大小，单位为字节。<br>调用aclmdlRITaskSetParams更新Event Wait或内存初始化任务参数时，该参数必须为0。 |
| rsv1 | 预留参数。 |
| rsv2 | 预留参数。 |
| kernelTaskParams | 算子任务的参数。类型定义请参见[aclmdlRIKernelTaskParams](#aclmdlRIKernelTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新时，将`type`设为`ACL_MODEL_RI_TASK_KERNEL`并填写该成员。 |
| simtKernelTaskParams | SIMT Kernel任务的参数。类型定义请参见[aclmdlRISimtKernelTaskParams](#aclmdlRISimtKernelTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新时，将`type`设为`ACL_MODEL_RI_TASK_SIMT_KERNEL`并填写该成员。 |
| eventRecordTaskParams | Event Record任务（通常对应aclrtRecordEvent或aclrtRecordEventWithFlag接口下发的任务）的参数。类型定义请参见[aclmdlRIEventRecordTaskParams](#aclmdlRIEventRecordTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)设置时，仅支持通过aclrtRecordEventWithFlag下发且flag为ACL_EVENT_RECORD_EXTERNAL的任务，将`type`设为`ACL_MODEL_RI_TASK_EVENT_RECORD`并填写该成员，`recordFlag`仅支持`ACL_EVENT_RECORD_EXTERNAL`。 |
| eventWaitTaskParams | Event Wait任务（通常对应aclrtStreamWaitEvent、aclrtStreamWaitEventWithTimeout或aclrtStreamWaitEventWithFlag接口下发的任务）的参数。类型定义请参见[aclmdlRIEventWaitTaskParams](#aclmdlRIEventWaitTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)设置时，仅支持通过aclrtStreamWaitEventWithFlag下发且flag为ACL_EVENT_WAIT_EXTERNAL、捕获时timeout为0的任务，将`type`设为`ACL_MODEL_RI_TASK_EVENT_WAIT`并填写该成员，`waitFlag`仅支持`ACL_EVENT_WAIT_EXTERNAL`。 |
| eventResetTaskParams | Event Reset任务（通常对应aclrtResetEvent接口下发的任务）的参数。类型定义请参见[aclmdlRIEventResetTaskParams](#aclmdlRIEventResetTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |
| valueWriteTaskParams | Value Write任务（通常对应aclrtValueWrite接口下发的任务）的参数。类型定义请参见[aclmdlRIValueWriteTaskParams](#aclmdlRIValueWriteTaskParams)。调用aclmdlRITaskSetParams更新Value Write任务参数时，aclmdlRITaskParams.taskGrp和opInfoPtr必须为nullptr，opInfoSize必须为0。 |
| valueWaitTaskParams | Value Wait任务（通常对应aclrtValueWait接口下发的任务）的参数。类型定义请参见[aclmdlRIValueWaitTaskParams](#aclmdlRIValueWaitTaskParams)。调用aclmdlRITaskSetParams更新Value Wait任务参数时，aclmdlRITaskParams.taskGrp和opInfoPtr必须为nullptr，opInfoSize必须为0。 |
| memcpyTaskParams | 内存复制任务（通常对应aclrtMemcpyAsync接口下发的任务）的参数。类型定义请参见[aclmdlRIMemcpyTaskParams](#aclmdlRIMemcpyTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新时，将`type`设为`ACL_MODEL_RI_TASK_MEMCPY`并填写该成员。 |
| memcpy2DTaskParams | 二维内存复制任务（通常对应aclrtMemcpy2dAsync接口下发的任务）的参数。类型定义请参见[aclmdlRIMemcpy2DTaskParams](#aclmdlRIMemcpy2DTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |
| memsetTaskParams | 内存初始化任务（通常对应aclrtMemsetAsync或aclrtMemsetD32Async接口下发的任务）的参数。类型定义请参见[aclmdlRIMemsetTaskParams](#aclmdlRIMemsetTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新时，将`type`设为`ACL_MODEL_RI_TASK_MEMSET`并填写该成员。 |
| memcpyBatchTaskParams | 批量内存复制任务（通常对应aclrtMemcpyBatchAsyncV2接口下发的任务）的参数。类型定义请参见[aclmdlRIMemcpyBatchTaskParams](#aclmdlRIMemcpyBatchTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |
| hostTaskParams | Host回调任务（对应aclrtLaunchHostFunc接口下发的任务）的参数。类型定义请参见[aclmdlRIHostTaskParams](#aclmdlRIHostTaskParams)。<br>调用[aclmdlRITaskGetParams](15_model_running_instance_management.md#aclmdlRITaskGetParams)查询时，该成员用于返回参数。调用[aclmdlRITaskSetParams](15_model_running_instance_management.md#aclmdlRITaskSetParams)更新时，将`type`设为`ACL_MODEL_RI_TASK_HOST`并填写该成员。 |
| condTaskParams | 条件任务（通常对应aclmdlRIAddCondTask接口下发的任务）的参数。类型定义请参见[aclmdlRICondTaskParams](#aclmdlRICondTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |
| notifyRecordTaskParams | Notify Record任务（通常对应aclrtRecordNotify接口下发的任务）的参数。类型定义请参见[aclmdlRINotifyRecordTaskParams](#aclmdlRINotifyRecordTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |
| notifyWaitTaskParams | Notify Wait任务（通常对应aclrtWaitAndResetNotify接口下发的任务）的参数。类型定义请参见[aclmdlRINotifyWaitTaskParams](#aclmdlRINotifyWaitTaskParams)。<br>该参数作为查询接口的输出，设置接口无需关注。 |

<br>

<a id="aclmdlRIValueWaitTaskParams"></a>

## aclmdlRIValueWaitTaskParams

```c
typedef struct aclmdlRIValueWaitTaskParams {
    void* devAddr;
    uint64_t value;
    uint32_t flag;
} aclmdlRIValueWaitTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| devAddr | Device侧内存地址，设置时必须为有效的Device内存地址。<br>devAddr的有效内存位宽为64bit。 |
| value | 需与内存中的数据作比较的值。 |
| flag | 比较的方式，等满足条件后解除阻塞。取值请参见[aclrtValueWait](11-09_stream_memory_operation.md#aclrtValueWait)中的说明。 |

<br>

<a id="aclmdlRIValueWriteTaskParams"></a>

## aclmdlRIValueWriteTaskParams

```c
typedef struct aclmdlRIValueWriteTaskParams {
    void* devAddr;
    uint64_t value;
} aclmdlRIValueWriteTaskParams;
```

| 成员名称 | 描述 |
| --- | --- |
| devAddr | Device侧内存地址，设置时必须为有效的Device内存地址。<br>此处需用户提前申请Device内存（例如调用aclrtMalloc接口），devAddr要求8Byte对齐，有效内存位宽为64bit。 |
| value | 需向内存中写入的数据。 |

<br>

<a id="aclrtAicAivTaskUpdateAttr"></a>

## aclrtAicAivTaskUpdateAttr

```c
typedef struct {
    void* binHandle;
    void* funcEntryAddr;
    void* blockDimAddr;
    uint32_t rsv[4];
} aclrtAicAivTaskUpdateAttr;
```

| 成员名称 | 说明 |
| --- | --- |
| binHandle | 存放待刷新的算子二进制句柄，可调用[aclrtBinaryLoadFromFile](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromFile)或[aclrtBinaryLoadFromData](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromData)接口获取算子二进制句柄。 |
| funcEntryAddr | 存放Function Entry（用于标识函数的关键字）的Device内存地址。 |
| blockDimAddr | 存放numBlocks(用于指定核函数将会在几个核上执行)的Device内存地址 |
| rsv | 预留参数。当前固定配置为0。 |

<br>

<a id="aclrtBarrierCmoInfo"></a>

## aclrtBarrierCmoInfo

```c
typedef struct {
    aclrtCmoType cmoType;
    uint32_t barrierId;
} aclrtBarrierCmoInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| cmoType | Cache内存操作类型。类型定义请参见[aclrtCmoType](25-02_Enumerations.md#aclrtCmoType)。 |
| barrierId | 屏障标识。 |

<br>

<a id="aclrtBarrierTaskInfo"></a>

## aclrtBarrierTaskInfo

```c
typedef struct {
    size_t barrierNum;
    aclrtBarrierCmoInfo cmoInfo[ACL_RT_CMO_MAX_BARRIER_NUM];
} aclrtBarrierTaskInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| barrierNum | cmoInfo数组的长度。 |
| cmoInfo | Cache内存操作的任务信息。类型定义请参见[aclrtBarrierCmoInfo](#aclrtBarrierCmoInfo)。<br>#define ACL_RT_CMO_MAX_BARRIER_NUM 6U |

<br>

<a id="aclrtBinaryLoadOption"></a>

## aclrtBinaryLoadOption

```c
typedef struct {
    aclrtBinaryLoadOptionType type;
    aclrtBinaryLoadOptionValue value;
} aclrtBinaryLoadOption;
```

加载算子二进制文件时，每个参数是由参数类型aclrtBinaryLoadOption.type及其对应的参数值aclrtBinaryLoadOption.value组成，例如，[aclrtBinaryLoadOption](#aclrtBinaryLoadOption).type为ACL\_RT\_BINARY\_LOAD\_OPT\_LAZY\_LOAD时，[aclrtBinaryLoadOption](#aclrtBinaryLoadOption).value需根据isLazyLoad的取值来配置。

[aclrtBinaryLoadOption](#aclrtBinaryLoadOption).type的定义请参见[aclrtBinaryLoadOptionType](25-02_Enumerations.md#aclrtBinaryLoadOptionType)。

[aclrtBinaryLoadOption](#aclrtBinaryLoadOption).value的定义请参见[aclrtBinaryLoadOptionValue](#aclrtBinaryLoadOptionValue)。

<br>

<a id="aclrtBinaryLoadOptions"></a>

## aclrtBinaryLoadOptions

```c
typedef struct aclrtBinaryLoadOptions {
    aclrtBinaryLoadOption* options;
    size_t numOpt;
} aclrtBinaryLoadOptions;
```

options结构体的定义请参见[aclrtBinaryLoadOption](#aclrtBinaryLoadOption)。

<br>

<a id="aclrtBinaryLoadOptionValue"></a>

## aclrtBinaryLoadOptionValue

```c
typedef union aclrtBinaryLoadOptionValue {
    uint32_t isLazyLoad;
    uint32_t magic;
    int32_t cpuKernelMode;
    uint32_t rsv[4];
} aclrtBinaryLoadOptionValue;
```

| 成员名称 | 描述 |
| --- | --- |
| isLazyLoad | 指定解析算子二进制、注册算子后，是否加载算子到Device侧。<br>取值如下：<br><br>  - 1：调用本接口时不加载算子到Device侧。<br>  - 0：调用本接口时加载算子到Device侧。如果不指定ACL_RT_BINARY_LOAD_OPT_LAZY_LOAD选项，系统默认按此值处理。 |
| magic | 标识算子计算单元的魔术数字。<br>取值为如下宏：<br><br>  - ACL_RT_BINARY_MAGIC_ELF_AICORE<br>  - ACL_RT_BINARY_MAGIC_ELF_VECTOR_CORE<br>  - ACL_RT_BINARY_MAGIC_ELF_CUBE_CORE<br><br>宏的定义如下：<br>#define ACL_RT_BINARY_MAGIC_ELF_AICORE  0x43554245U<br>#define ACL_RT_BINARY_MAGIC_ELF_VECTOR_CORE 0x41415246U<br>#define ACL_RT_BINARY_MAGIC_ELF_CUBE_CORE  0x41494343U<br>关于Core的定义及详细说明，请参见[aclrtDevAttr](25-02_Enumerations.md#aclrtDevAttr)。 |
| cpuKernelMode | AI CPU算子注册模式。<br>取值如下：<br><br>  - 0：调用[aclrtBinaryLoadFromFile](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromFile)接口加载算子时，使用算子信息库文件（.json）注册算子。该场景下，AI CPU算子库文件（.so）已经在调用[aclrtSetDevice](04_device_management.md#aclrtSetDevice)接口时被加载到Device。适用于加载CANN内置算子。<br>  - 1：调用[aclrtBinaryLoadFromFile](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromFile)接口加载算子时，使用算子信息库文件（.json）注册算子。该场景下，[aclrtBinaryLoadFromFile](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromFile)接口会查找算子信息库文件同名的AI CPU算子库文件（.so）。适用于加载用户自定义算子。<br>  - 2：调用[aclrtBinaryLoadFromData](14_Kernel_loading_and_execution.md#aclrtBinaryLoadFromData)接口加载算子，并配合使用[aclrtRegisterCpuFunc](14_Kernel_loading_and_execution.md#aclrtRegisterCpuFunc)接口注册AI CPU算子信息。适用于没有算子信息库文件，也没有算子库文件的场景。 |
| rsv | 预留值。 |

<br>

<a id="aclrtCntNotifyRecordInfo"></a>

## aclrtCntNotifyRecordInfo

```c
typedef struct {
    aclrtCntNotifyRecordMode mode;     // Record的行为模式
    uint32_t value;
} aclrtCntNotifyRecordInfo;
```

mode枚举值的定义请参见[aclrtCntNotifyRecordMode](25-02_Enumerations.md#aclrtCntNotifyRecordMode)。

<br>

<a id="aclrtCntNotifyWaitInfo"></a>

## aclrtCntNotifyWaitInfo

```c
typedef struct {
    aclrtCntNotifyWaitMode mode;  // Wait的行为模式
    uint32_t value;
    uint32_t timeout;             // 超时时间，单位是秒，其中，0表示永久等待
    uint8_t  isClear;             // wait解除阻塞后是否CntNotify的计数值自动清空为0，取值：1表示清空，0表示不清空
    uint8_t rsv[3];
} aclrtCntNotifyWaitInfo;
```

mode结构体定义请参见[aclrtCntNotifyWaitMode](25-02_Enumerations.md#aclrtCntNotifyWaitMode)。

<br>

<a id="aclrtDeviceSuspendConfig"></a>

## aclrtDeviceSuspendConfig

```c
typedef struct aclrtDeviceSuspendConfig {
    aclrtDeviceSuspendMode mode;
    uint32_t taskInterval;
    uint32_t reserved[6];
} aclrtDeviceSuspendConfig;
```

用于[aclrtDeviceSetSuspendConfig](04_device_management.md#aclrtDeviceSetSuspendConfig)和[aclrtDeviceGetSuspendConfig](04_device_management.md#aclrtDeviceGetSuspendConfig)接口，设置或查询当前进程中指定Device的任务执行暂停/恢复配置。

### 成员说明

| 成员名 | 说明 |
| --- | --- |
| mode | 任务执行暂停/恢复模式。类型定义请参见[aclrtDeviceSuspendMode](25-02_Enumerations.md#aclrtDeviceSuspendMode)。<br>ACL_RT_DEVICE_SUSPEND_MODE_DISABLE：关闭该功能，默认值。<br>ACL_RT_DEVICE_SUSPEND_MODE_DEVICE：开启该功能。 |
| taskInterval | Stream上设置等待点的计算类任务间隔，按计算类任务数量计数。取值范围为[0, 1024]。<br>设置为0表示使用默认值8，设置为[1, 1024]范围内的值表示使用指定间隔。<br>关闭该功能时，该参数值不生效。查询配置时，若未开启或关闭该功能，返回0。 |
| reserved | 预留参数。设置该参数时，数组中的所有元素必须设置为0；查询配置成功后，数组中的所有元素均为0。 |

<br>

<a id="aclrtDropoutBitmaskInfo"></a>

## aclrtDropoutBitmaskInfo

```c
typedef struct {
    aclrtRandomParaInfo dropoutRation;
} aclrtDropoutBitmaskInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| dropoutRation | 失活比参数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |

<br>

<a id="aclrtIpcEventHandle"></a>

## aclrtIpcEventHandle

```c
#define ACL_IPC_EVENT_HANDLE_SIZE 64U
typedef struct aclrtIpcEventHandle {
    char reserved[ACL_IPC_EVENT_HANDLE_SIZE];
} aclrtIpcEventHandle;
```

<br>

<a id="aclrtLaunchKernelAttr"></a>

## aclrtLaunchKernelAttr

```c
typedef struct aclrtLaunchKernelAttr {
    aclrtLaunchKernelAttrId id;
    aclrtLaunchKernelAttrValue value;
} aclrtLaunchKernelAttr;
```

Launch Kernel时，每个属性是由属性标识aclrtLaunchKernelAttr.id及其对应的属性值aclrtLaunchKernelAttr.value组成，例如，[aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr).id为ACL\_RT\_LAUNCH\_KERNEL\_ATTR\_SCHEM\_MODE时，[aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr).value需根据schemMode的取值来配置。

[aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr).id的定义请参见[aclrtLaunchKernelAttrId](25-02_Enumerations.md#aclrtLaunchKernelAttrId)。

[aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr).value的定义请参见[aclrtLaunchKernelAttrValue](#aclrtLaunchKernelAttrValue)。

<br>

<a id="aclrtLaunchKernelAttrValue"></a>

## aclrtLaunchKernelAttrValue

**须知：`aclrtLaunchKernelAttrValue.localMemorySize`成员在CANN 9.0.0版本标记为废弃，将在2027年3月30日之后的版本删除，替换为：`aclrtLaunchKernelAttrValue.dynUBufSize`成员。**

```c
typedef union aclrtLaunchKernelAttrValue {
    uint8_t schemMode;
    uint32_t dynUBufSize;
    aclrtEngineType engineType;
    uint32_t blockDimOffset;
    uint8_t isBlockTaskPrefetch;
    uint8_t isDataDump;
    uint16_t timeout;
    aclrtTimeoutUs timeoutUs;
    uint8_t enableProfiling;
    uint32_t rsv[4];
} aclrtLaunchKernelAttrValue;
```

成员说明如下：

- schemMode

    表示调度模式。

    取值如下：

    - 0：普通调度模式，有空闲的核，就启动算子执行。例如，当numBlocks为8时，表示算子核函数将会在8个核上执行，这时如果指定普通调度模式，则表示只要有1个核空闲了，就启动算子执行。
    - 1：batch调度模式，必须所有所需的核都空闲了，才启动算子执行。例如，当numBlocks为8时，表示算子核函数将会在8个核上执行，这时如果指定batch调度模式，则表示必须等8个核都空闲了，才启动算子执行。

- dynUBufSize

    用于指定SIMT（Single Instruction Multiple Thread）算子执行时需要的UB（Unified Buffer，统一缓冲区）动态内存大小，单位Byte。纯SIMD算子该参数仅支持设置为0。

    可通过[aclrtFunctionGetAvailDynUbufPerBlock](14_Kernel_loading_and_execution.md#aclrtFunctionGetAvailDynUbufPerBlock)接口获取dynUBufSize参数的最大值。

    <!-- npu="950,960" id1 -->
    Ascend 950PR&950DT系列产品、Ascend 960DT系列产品支持该参数。
    <!-- end id1 -->

    <!-- npu="IPV350" id2 -->
    对于IPV350，当前不支持该参数，配置该参数不生效。
    <!-- end id2 -->
    <!-- @ref: runtime/res/docs/zh/api_ref/25-05_Typedefs_res.md#id1 -->

- engineType

    表示算子执行引擎。类型定义请参见[aclrtEngineType](25-02_Enumerations.md#aclrtEngineType)。

    <!-- npu="310p" id3 -->
    仅Atlas推理系列产品支持该参数。
    <!-- end id3 -->

    <!-- npu="IPV350" id4 -->
    对于IPV350，当前不支持该参数，配置该参数不生效。
    <!-- end id4 -->
    <!-- @ref: runtime/res/docs/zh/api_ref/25-05_Typedefs_res.md#id2 -->

- blockDimOffset

    表示numBlocks偏移量。numBlocks用于指定算子的核函数将会在几个核上执行。

    <!-- npu="310p" id5 -->
    仅Atlas推理系列产品支持该参数。
    <!-- end id5 -->

    - **如果numBlocks ≤ AI Core核数**，则无需使用Vector Core上计算，可将engineType配置为ACL\_RT\_ENGINE\_TYPE\_AIC（表示在AI Core上计算），则此处的blockDimOffset配置为0。
    - **如果numBlocks \> AI Core核数**，则需：
        - 在一个Stream上下发任务，将engineType配置为ACL\_RT\_ENGINE\_TYPE\_AIC（表示在AI Core上计算），此处的blockDimOffset配置为0。
        - 在另一个Stream上下发任务，将engineType配置为ACL\_RT\_ENGINE\_TYPE\_AIV（表示在Vector Core上计算），此处的blockDimOffset配置为aicorenumBlocks，aicorenumBlocks的计算公式如下：
            - numBlocks ≤ AI Core核数+Vector Core核数时，aicorenumBlocks = AI Core核数
            - 否则，aicorenumBlocks = 向上取整 \( numBlocks \* \( AI Core核数 \) / \( AI Core核数 + Vector Core核数 \)\)

    <!-- npu="IPV350" id6 -->
    对于IPV350，当前不支持该参数，配置该参数不生效。
    <!-- end id6 -->
    <!-- @ref: runtime/res/docs/zh/api_ref/25-05_Typedefs_res.md#id3 -->

- isBlockTaskPrefetch

    任务下发时，是否阻止硬件预取本任务的信息。取值如下：0，不阻止；1，阻止。

- isDataDump

    表示是否开启Dump。取值如下：0，不开启；1，开启。

- timeout

    表示任务调度器等待任务执行的超时时间。仅适用于执行AI CPU或AI Core算子的场景。

    取值如下：

    - 0：表示永久等待；
    - \>0：配置具体的超时时间，单位是秒。

- timeoutUs

    表示任务调度器等待任务执行的超时时间，单位微秒。类型定义请参见[aclrtTimeoutUs](25-04_Structs.md#aclrtTimeoutUs)。

    若aclrtTimeoutUs结构体中，timeoutLow和timeoutHigh均被配置为0，则表示永久等待。

    对于同一个Launch Kernel任务，不能同时配置timeoutUs和timeout参数，否则返回报错。

- enableProfiling

    表示是否对当前Kernel任务开启Profiling。取值如下：0，关闭；1，开启。仅在启用算子Profiling采集时，该配置用于控制当前任务的采集。

- rsv

    预留参数。当前固定配置为0。

<br>

<a id="aclrtLaunchKernelCfg"></a>

## aclrtLaunchKernelCfg

```c
typedef struct aclrtLaunchKernelCfg {
    aclrtLaunchKernelAttr* attrs;
    size_t numAttrs;
} aclrtLaunchKernelCfg;
```

attrs结构体定义请参见[aclrtLaunchKernelAttr](#aclrtLaunchKernelAttr)。

<br>

<a id="aclrtMallocAttribute"></a>

## aclrtMallocAttribute

```c
typedef struct {
    aclrtMallocAttrType attr;
    aclrtMallocAttrValue value;
} aclrtMallocAttribute;
```

| 成员名称 | 说明 |
| --- | --- |
| attr | 属性类型。类型定义请参见[aclrtMallocAttrType](25-02_Enumerations.md#aclrtMallocAttrType)。 |
| value | 属性值。类型定义请参见[aclrtMallocAttrValue](#aclrtMallocAttrValue)。 |

<br>

<a id="aclrtMallocAttrValue"></a>

## aclrtMallocAttrValue

```c
typedef union {
    uint16_t moduleId;
    uint32_t deviceId;
    uint32_t vaFlag;
    aclrtHostMemMallocPolicy hostMemMallocPolicy;
    uint8_t rsv[8];
} aclrtMallocAttrValue;
```

| 成员名称 | 说明 |
| --- | --- |
| moduleId | 模块ID，建议配置为33，表示APP，用于表示该内存是由用户的应用程序申请的，便于维测场景下定位问题。 |
| deviceId | Device ID，若此处配置的Device ID与当前用于计算的Device ID不一致，接口会返回报错，建议不配置该属性值。 |
| vaFlag | 使用aclrtMallocHostWithCfg接口申请Host内存时，是否使用VA（virtual address）一致性功能：<br>  - 0：不使用（默认值）。<br>  - 1：使用，申请的Host内存通过[aclrtHostRegister](11-02_host_memory_management.md#aclrtHostRegister)接口注册后，返回的devPtr与ptr（表示Host内存地址）一致，Host和Device可以使用相同的VA访问。也可调用[aclrtHostRegisterV2](11-02_host_memory_management.md#aclrtHostRegisterV2)接口注册（flag包含ACL_HOST_REG_MAPPED），再调用[aclrtHostGetDevicePointer](11-02_host_memory_management.md#aclrtHostGetDevicePointer)接口获取与Host内存地址一致的Device内存地址。<br>vaFlag为1时，若无法分配所需的物理连续大页，aclrtMallocHostWithCfg接口直接返回失败，不会静默回退为小页或取消VA一致性。<br><br>仅部分产品型号支持使用VA一致性功能，不支持的型号使用该功能将返回报错。 |
| hostMemMallocPolicy | 使用aclrtMallocHostWithCfg接口申请Host内存时，通过该参数配置内存页大小，取值请参见[aclrtHostMemMallocPolicy](25-02_Enumerations.md#aclrtHostMemMallocPolicy)，仅部分产品型号支持使用该功能，不支持的型号使用该功能将返回报错。<br>vaFlag为1时，仅支持配置2MB或1GB大页，配置4KB小页返回参数错误。<br>注：实际分配的内存大小按指定页大小向上取整。例如，申请大小超过1个页但不足2个页时，实际分配2个页。指定1GB大页并申请1500MB内存时，实际分配2GB。 |
| rsv | 预留参数。当前固定配置为0。 |

<!-- npu="960,950,A3,910b,310p,310b" id7 -->
对于以下产品型号，支持配置vaFlag、hostMemMallocPolicy参数：

<!-- npu="960" id84707 -->
Ascend 960DT系列产品
<!-- end id84707 -->

<!-- npu="950" id10 -->
Ascend 950PR&950DT系列产品
<!-- end id10 -->

<!-- npu="A3" id13 -->
Atlas A3系列产品
<!-- end id13 -->

<!-- npu="910b" id14 -->
Atlas A2系列产品
<!-- end id14 -->

<!-- npu="310p" id15 -->
Atlas推理系列产品的Ascend EP形态
<!-- end id15 -->

<!-- npu="310b" id16 -->
Atlas 200I/500 A2推理产品的Ascend EP形态
<!-- end id16 -->
<!-- end id7 -->
<!-- @ref: runtime/res/docs/zh/api_ref/25-04_Structs_res.md#id4 -->
<br>

<a id="aclrtMallocConfig"></a>

## aclrtMallocConfig

```c
typedef struct {
    aclrtMallocAttribute* attrs;
    size_t numAttrs;
} aclrtMallocConfig;
```

| 成员名称 | 说明 |
| --- | --- |
| attrs | 属性，本参数是数组，可存放多个属性。类型定义请参见[aclrtMallocAttribute](#aclrtMallocAttribute)。 |
| numAttrs | 属性个数。 |

<br>

<a id="aclrtMemAccessDesc"></a>

## aclrtMemAccessDesc

```c
typedef struct {
    aclrtMemAccessFlags flags;
    aclrtMemLocation location;
    uint8_t rsv[12];
} aclrtMemAccessDesc;
```

| 成员名称 | 描述 |
| --- | --- |
| flags | 内存访问保护标志。类型定义请参见[aclrtMemAccessFlags](25-02_Enumerations.md#aclrtMemAccessFlags)。<br>当前仅支持ACL_RT_MEM_ACCESS_FLAGS_READWRITE，表示地址范围可读可写。 |
| location | 内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。<br>当前仅支持将aclrtMemLocation.type设置为ACL_MEM_LOCATION_TYPE_HOST或ACL_MEM_LOCATION_TYPE_DEVICE。当aclrtMemLocation.type为ACL_MEM_LOCATION_TYPE_HOST时，[aclrtMemLocation](#aclrtMemLocation).id无效，固定设置为0即可。 |
| rsv | 预留参数，当前固定配置为0。 |

<br>

<a id="aclrtMemcpyBatchAttr"></a>

## aclrtMemcpyBatchAttr

```c
typedef struct {
    aclrtMemLocation dstLoc;
    aclrtMemLocation srcLoc;
    uint8_t rsv[16];
} aclrtMemcpyBatchAttr;
```

| 成员名称 | 说明 |
| --- | --- |
| dstLoc | 目的内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。 |
| srcLoc | 源内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。 |
| rsv | 预留参数，当前固定配置为0。 |

<br>

<a id="aclrtMemLocation"></a>

## aclrtMemLocation

```c
typedef struct aclrtMemLocation {
    uint32_t id;                  // Device ID或NUMA（Non-Uniform Memory Access） ID
    aclrtMemLocationType type;    // 内存所在位置
} aclrtMemLocation;
```

内存所在位置请参见[aclrtMemLocationType](25-02_Enumerations.md#aclrtMemLocationType)中的定义。

<br>

<a id="aclrtMemManagedLocation"></a>

## aclrtMemManagedLocation

```c
typedef struct {
    aclrtMemManagedLocationType type;  // 内存所在位置
    int32_t id;                        // Device ID或NUMA（Non-Uniform Memory Access） ID
} aclrtMemManagedLocation;
```

当type为ACL\_MEM\_LOCATIONTYPE\_INVALID、ACL\_MEM\_LOCATIONTYPE\_HOST、ACL\_MEM\_LOCATIONTYPE\_HOST\_NUMA\_CURRENT时，id无效。

<br>

<a id="aclrtMemPoolProps"></a>

## aclrtMemPoolProps

```c
typedef struct {
    aclrtMemAllocationType allocType;
    aclrtMemHandleType handleType;
    aclrtMemLocation location;
    size_t maxSize;
    unsigned char reserved[32];
} aclrtMemPoolProps;
```

| 成员名称 | 描述 |
| --- | --- |
| allocType | 内存分配类型。类型定义请参见[aclrtMemAllocationType](25-02_Enumerations.md#aclrtMemAllocationType)。<br>当前仅支持ACL_MEM_ALLOCATION_TYPE_PINNED，表示锁页内存。 |
| handleType | handle类型。类型定义请参见[aclrtMemHandleType](25-02_Enumerations.md#aclrtMemHandleType)。 |
| location | 内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。<br>type当前仅支持设置为ACL_MEM_LOCATION_TYPE_DEVICE。 |
| maxSize | 内存池大小，单位Byte。 |
| reserved | 保留字段，当前必须为全0字符串。 |

<br>

<a id="aclrtMemUceInfo"></a>

## aclrtMemUceInfo

```c
#define MAX_MEM_UCE_INFO_ARRAY_SIZE 128
#define UCE_INFO_RESERVED_SIZE 14

typedef struct aclrtMemUceInfo {
    void* addr;
    size_t len;
    size_t reserved[UCE_INFO_RESERVED_SIZE];
} aclrtMemUceInfo;
```

| 成员名称 | 描述 |
| --- | --- |
| addr | 内存UCE的错误虚拟起始地址。 |
| len | 内存大小，单位Byte。<br>从addr开始的len大小范围内的内存都是异常的。 |
| reserved | 预留参数。 |

<br>

<a id="aclrtMemUsageInfo"></a>

## aclrtMemUsageInfo

```c
typedef struct aclrtMemUsageInfo {
    char name[32];          // 组件名称
    uint64_t curMemSize;    // 当前占用的内存大小，单位Byte
    uint64_t memPeakSize;   // 该组件的峰值内存，单位Byte
    size_t reserved[8];     // 预留参数
} aclrtMemUsageInfo;
```

<br>

<a id="aclrtNormalDisInfo"></a>

## aclrtNormalDisInfo

```c
typedef struct {
    aclrtRandomParaInfo mean;
    aclrtRandomParaInfo stddev;
} aclrtNormalDisInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| mean | 均值参数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |
| stddev | 标准差参数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |

<br>

<a id="aclrtPhysicalMemProp"></a>

## aclrtPhysicalMemProp

```c
typedef struct aclrtPhysicalMemProp {
    aclrtMemHandleType handleType;
    aclrtMemAllocationType allocationType;
    aclrtMemAttr memAttr;
    aclrtMemLocation location;
    uint64_t reserve;
} aclrtPhysicalMemProp;
```

| 成员名称 | 描述 |
| --- | --- |
| handleType | handle类型。类型定义请参见[aclrtMemHandleType](25-02_Enumerations.md#aclrtMemHandleType)。<br>当前仅支持ACL_MEM_HANDLE_TYPE_NONE 。 |
| allocationType | 内存分配类型。类型定义请参见[aclrtMemAllocationType](25-02_Enumerations.md#aclrtMemAllocationType)。<br>当前仅支持ACL_MEM_ALLOCATION_TYPE_PINNED，表示锁页内存。 |
| memAttr | 内存属性。类型定义请参见[aclrtMemAttr](25-02_Enumerations.md#aclrtMemAttr)。 |
| location | 内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。<br>当type为ACL_MEM_LOCATION_TYPE_HOST时，id无效，固定设置为0即可。 |
| reserve | 预留。 |

<br>

<a id="aclrtPlaceHolderInfo"></a>

## aclrtPlaceHolderInfo

```c
typedef struct {
    uint32_t addrOffset;
    uint32_t dataOffset;
} aclrtPlaceHolderInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| addrOffset | 待刷新的位置偏移。launch时，Runtime会申请Device内存并将该Device内存地址刷新到hostArgs中，该参数用于指定需刷新的位置偏移。 |
| dataOffset | 数据区的偏移。placeholder指向的数据区需拷贝到Device侧，该参数用于指定数据区基于hostArgs的地址偏移。 |

<br>

<a id="aclrtPtrAttributes"></a>

## aclrtPtrAttributes

```c
#pragma pack(4)
typedef struct aclrtPtrAttributes {
    aclrtMemLocation location;
    uint32_t pageSize;
    void* hostPtr;
    void* devicePtr;
} aclrtPtrAttributes;
#pragma pack()
```

| 成员名称 | 说明 |
| --- | --- |
| location | 内存所在位置。类型定义请参见[aclrtMemLocation](#aclrtMemLocation)。<br>当type为ACL_MEM_LOCATION_TYPE_HOST时，id无效。 |
| pageSize | 页表大小，单位Byte。 |
| hostPtr | 内存位于Host侧的指针，内存不在Host侧时为nullptr。 |
| devicePtr | 内存位于Device侧的指针，内存不在Device侧时为nullptr。 |

<br>

<a id="aclrtRandomNumFuncParaInfo"></a>

## aclrtRandomNumFuncParaInfo

```c
typedef struct {
    aclrtRandomNumFuncType funcType;
    union {
        aclrtDropoutBitmaskInfo dropoutBitmaskInfo;
        aclrtUniformDisInfo uniformDisInfo;
        aclrtNormalDisInfo normalDisInfo;
    } paramInfo;
} aclrtRandomNumFuncParaInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| funcType | 函数类别。类型定义请参见[aclrtRandomNumFuncType](25-02_Enumerations.md#aclrtRandomNumFuncType)。 |
| dropoutBitmaskInfo | Dropout bitmask信息。类型定义请参见[aclrtDropoutBitmaskInfo](#aclrtDropoutBitmaskInfo)。 |
| uniformDisInfo | 均匀分布信息。类型定义请参见[aclrtUniformDisInfo](#aclrtUniformDisInfo)。 |
| normalDisInfo | 正态分布信息或截断正态分布信息。类型定义请参见[aclrtNormalDisInfo](#aclrtNormalDisInfo)。 |

<br>

<a id="aclrtRandomNumTaskInfo"></a>

## aclrtRandomNumTaskInfo

```c
typedef struct {
    aclDataType dataType;
    aclrtRandomNumFuncParaInfo randomNumFuncParaInfo;
    void* randomParaAddr;
    void* randomResultAddr;
    void* randomCounterAddr;
    aclrtRandomParaInfo randomSeed;
    aclrtRandomParaInfo randomNum;
    uint8_t rsv[8];
} aclrtRandomNumTaskInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| dataType | 随机数数据类型。类型定义请参见[aclDataType](25-02_Enumerations.md#aclDataType)。<br>仅支持如下数据类型：ACL_INT32、ACL_INT64、ACL_UINT32、ACL_UINT64、ACL_BF16、ACL_FLOAT16、ACL_FLOAT。 |
| randomNumFuncParaInfo | 随机数函数信息，包括函数类别、参数信息。类型定义请参见[aclrtRandomNumFuncParaInfo](#aclrtRandomNumFuncParaInfo)。 |
| randomParaAddr | 此处传NULL时，由接口内部自行申请Device内存，存放randomNumFuncParaInfo参数中的数据；否则，由用户申请Device内存，将内存地址作为参数传入。 |
| randomResultAddr | 存放随机数结果的内存地址。<br>由用户提前申请Device内存，将内存地址作为参数传入。 |
| randomCounterAddr | 生成随机数的偏移量。<br>由用户提前申请Device内存，读入偏移量数据后，再将内存地址作为参数传入。 |
| randomSeed | 随机种子。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |
| randomNum | 随机数个数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |
| rsv | 预留参数。当前固定配置为0。 |

<br>

<a id="aclrtRandomParaInfo"></a>

## aclrtRandomParaInfo

```c
typedef struct {
    uint8_t isAddr;
    uint8_t valueOrAddr[8];
    uint8_t size;
    uint8_t rsv[6];
} aclrtRandomParaInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| isAddr | 取值：0，表示存放参数值；1，表示存放指向参数值的内存地址。 |
| valueOrAddr | 存放参数值或者存放指向参数值的内存地址。<br>当isAddr=0，请根据数据类型填充相应字节数，例如fp16,、bf16，填充前2个字节；fp32、uint32、int32，填充前4个字节；uint64、int64，填充8个字节。<br>当isAddr=1时，则填充8字节的内存地址值。 |
| size | 对valueOrAddr实际填充的字节数。 |
| rsv | 预留参数。当前固定配置为0。 |

<br>

<a id="aclrtRandomTaskUpdateAttr"></a>

## aclrtRandomTaskUpdateAttr

```c
typedef struct {
    void* srcAddr;
    size_t size;
    uint32_t rsv[4];
} aclrtRandomTaskUpdateAttr;
```

| 成员名称 | 说明 |
| --- | --- |
| srcAddr | 存放待刷新数据的Device内存地址，需按照[aclrtRandomNumTaskInfo](#aclrtRandomNumTaskInfo)结构体组织数据，且仅支持更新该结构体内的randomParaAddr、randomResultAddr、randomCounterAddr、randomSeed、randomNum参数值。 |
| size | 内存大小，单位Byte。 |
| rsv | 预留参数。当前固定配置为0。 |

<br>

<a id="aclrtServerPid"></a>

## aclrtServerPid

```c
typedef struct {
    uint32_t sdid;
    int32_t* pid;
    size_t num;
} aclrtServerPid;
```

| 成员名称 | 说明 |
| --- | --- |
| sdid | sdid（SuperPOD Device ID）表示超节点产品中的Device唯一标识，可提前调用[aclrtGetDeviceInfo](04_device_management.md#aclrtGetDeviceInfo)接口获取。 |
| pid | Host侧进程ID白名单数组。 |
| num | pid数组长度。 |

<br>

<a id="aclrtSnapShotBackupArgs"></a>

## aclrtSnapShotBackupArgs

```c
typedef struct aclrtSnapShotBackupArgs {
    uint32_t backupFlags;
    char reserved[60];
} aclrtSnapShotBackupArgs;
```

| 成员名称 | 说明 |
| --- | --- |
| backupFlags | 驱动备份可选内存的控制参数，取值为0或1，含义见下文。 |
| reserved | 预留字段，初始化为0。 |

`aclrtSnapShotProcessBackup` 的 `args` 传入非NULL时，Runtime会先检查驱动Device内存快照能力；能力支持时，backupFlags传给驱动：

- 0（ACL_RT_SNAPSHOT_BACKUP_REQUIRED_ONLY）：不设置包含可选内存的标志。
- 1（ACL_RT_SNAPSHOT_BACKUP_INCLUDE_OPTIONAL）：设置包含可选内存的标志。


<br>

<a id="aclrtSnapShotRestoreArgs"></a>

## aclrtSnapShotRestoreArgs

```c
typedef struct aclrtSnapShotRestoreArgs {
    uint32_t restoreFlags;
    char reserved[60];
} aclrtSnapShotRestoreArgs;
```

| 成员名称 | 说明 |
| --- | --- |
| restoreFlags | 驱动恢复可选内存的控制参数，取值为0或1，含义见下文。 |
| reserved | 预留字段，初始化为0。 |

`aclrtSnapShotProcessRestore` 的 `args` 传入非NULL时，Runtime会先检查驱动Device内存快照能力；能力支持时，restoreFlags传给驱动：

- 0（ACL_RT_SNAPSHOT_RESTORE_REQUIRED_ONLY）：不设置包含可选内存的标志。
- 1（ACL_RT_SNAPSHOT_RESTORE_INCLUDE_OPTIONAL）：设置包含可选内存的标志。


<br>

<a id="aclrtStreamAttrValue"></a>

## aclrtStreamAttrValue

```c
typedef union {
    uint64_t failureMode;
    uint32_t overflowSwitch;
    uint32_t userCustomTag;
    uint32_t cacheOpInfoSwitch;
    uint32_t streamPriority;
    uint32_t launchBlockingMode;
    uint32_t reserve[4];
} aclrtStreamAttrValue;
```

| 成员名称 | 说明 |
| --- | --- |
| failureMode | 设置aclrtStreamAttr中的ACL_STREAM_ATTR_FAILURE_MODE（表示Stream的任务调度模式）属性时，属性值的取值如下：<br><br>  - 0：某个任务失败后，继续执行下一个任务。默认值为0。<br>  - 1：某个任务失败后，停止执行后续的任务，通常称作遇错即停。触发遇错即停之后，不支持再下发新任务。当Stream上设置了遇错即停模式，该Stream所在的Context下的其它Stream也是遇错即停。 |
| overflowSwitch | 设置aclrtStreamAttr中的ACL_STREAM_ATTR_FLOAT_OVERFLOW_CHECK（表示溢出检测开关）属性时，属性值的取值如下：<br><br>  - 0：关闭溢出检测。默认值为0。<br>  - 1：打开溢出检测。 |
| userCustomTag | 设置aclrtStreamAttr中的ACL_STREAM_ATTR_USER_CUSTOM_TAG（表示溢出检测分组标签）属性时，属性值的取值范围：0~uint32_t类型的最大值。 |
| cacheOpInfoSwitch | 设置aclrtStreamAttr中的ACL_STREAM_ATTR_CACHE_OP_INFO （表示算子信息缓存开关）属性时，属性值的取值如下：<br><br>  - 0：关闭算子信息缓存开关。默认值为0。<br>  - 1：开启算子信息缓存开关。 |
| streamPriority | 设置aclrtStreamAttr中的ACL_STREAM_ATTR_PRIORITY （表示stream优先级）属性时，属性值的取值范围：0~7 值越小优先级级别越高，默认值为0。|
| launchBlockingMode | 设置aclrtStreamAttr中的ACL_STREAM_LAUNCH_BLOCKING_MODE属性时，用于控制以下接口在指定Stream上的执行模式为同步模式或异步模式：<br><br>  - aclrtLaunchKernel<br>  - aclrtLaunchKernelV2<br>  - aclrtLaunchKernelWithConfig<br>  - aclrtLaunchKernelWithHostArgs<br>  - aclrtLaunchKernelWithArgsArray<br>  - aclrtLaunchSIMTKernelWithArgsArray<br>  - aclrtLaunchSIMTKernelWithHostArgs<br>  - aclmdlRIExecuteAsync<br><br>属性值为如下宏：<br><br>  - ACL_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV：默认值。上述接口的执行模式由ASCEND_RT_LAUNCH_BLOCKING环境变量控制。环境变量配置为1时采用同步模式，其他情况采用异步模式。<br>  - ACL_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING：上述接口采用异步模式。<br>  - ACL_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING：上述接口采用同步模式。<br><br>宏的定义如下：<br>#define ACL_STREAM_LAUNCH_BLOCKING_MODE_CTRL_BY_ENV 0x00000000U<br>#define ACL_STREAM_LAUNCH_BLOCKING_MODE_NON_BLOCKING 0x00000001U<br>#define ACL_STREAM_LAUNCH_BLOCKING_MODE_BLOCKING 0x00000002U<br><br>在[aclrtNonBlockingLaunchBegin](06_stream_management.md#aclrtNonBlockingLaunchBegin)和[aclrtNonBlockingLaunchEnd](06_stream_management.md#aclrtNonBlockingLaunchEnd)接口之间，指定Stream保持异步模式，不执行同步等待。 |
| reserve | 预留值。 |

<br>

<a id="aclrtStreamBatchMemOpParams"></a>

## aclrtStreamBatchMemOpParams

[aclrtStreamBatchMemOp](11-09_stream_memory_operation.md#aclrtStreamBatchMemOp)中单项写入或等待操作的参数。调用前先将整个参数数组清零，再填写每项操作对应的成员。

```c
typedef union aclrtStreamBatchMemOpParams {
    aclrtStreamMemOpType operation;
    struct {
        aclrtStreamMemOpType operation;
        void* devAddr;
        uint64_t value;
        unsigned int flag;
    } valueWait;
    struct {
        aclrtStreamMemOpType operation;
        void* devAddr;
        uint64_t value;
        unsigned int flag;
    } valueWrite;
    uint64_t reserved[6];
} aclrtStreamBatchMemOpParams;
```

| 成员名称 | 说明 |
| --- | --- |
| operation | 操作类型。取值请参见[aclrtStreamMemOpType](25-02_Enumerations.md#aclrtStreamMemOpType)。 |
| valueWait | 等待操作的参数。将`operation`设为`ACL_RT_STREAM_MEM_OP_VALUE_WAIT`，`devAddr`设为要读取的Device内存地址，从该地址起至少8字节可读。将`value`设为比较值。`flag`的取值请参见[aclrtValueWait](11-09_stream_memory_operation.md#aclrtValueWait)。 |
| valueWrite | 写入操作的参数。将`operation`设为`ACL_RT_STREAM_MEM_OP_VALUE_WRITE`，`devAddr`设为要写入的Device内存地址。地址须按8字节对齐，从该地址起至少8字节可写。将`value`设为待写入的值，`flag`固定为0。 |
| reserved | 保留区，与其他成员共享存储。所选成员之后的未使用字节须保持为0。 |

<br>

<a id="aclrtTaskUpdateInfo"></a>

## aclrtTaskUpdateInfo

```c
typedef struct {
    aclrtUpdateTaskAttrId id;
    aclrtUpdateTaskAttrVal val;
} aclrtTaskUpdateInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| id | 待更新的任务类别。类型定义请参见[aclrtUpdateTaskAttrId](25-02_Enumerations.md#aclrtUpdateTaskAttrId)。 |
| val | 待更新的任务信息。类型定义请参见[aclrtUpdateTaskAttrVal](#aclrtUpdateTaskAttrVal)。 |

<!-- npu="A3,910b" id8 -->
Atlas A3系列产品、Atlas A2系列产品支持随机数生成任务。
<!-- end id8 -->

<!-- npu="310p" id9 -->
Atlas推理系列产品不支持随机数生成任务。
<!-- end id9 -->

<br>

<a id="aclrtTimeoutUs"></a>

## aclrtTimeoutUs

```c
typedef struct {
    uint32_t timeoutLow;  // 超时时间的低32位值
    uint32_t timeoutHigh; // 超时时间的高32位值
} aclrtTimeoutUs;
```

<br>

<a id="aclrtUniformDisInfo"></a>

## aclrtUniformDisInfo

```c
typedef struct {
    aclrtRandomParaInfo min;
    aclrtRandomParaInfo max;
} aclrtUniformDisInfo;
```

| 成员名称 | 说明 |
| --- | --- |
| min | 最小值参数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |
| max | 最大值参数。类型定义请参见[aclrtRandomParaInfo](#aclrtRandomParaInfo)。 |

<br>

<a id="aclrtUpdateTaskAttrVal"></a>

## aclrtUpdateTaskAttrVal

```c
typedef union {
    aclrtRandomTaskUpdateAttr randomTaskAttr;
    aclrtAicAivTaskUpdateAttr aicAivTaskAttr;
} aclrtUpdateTaskAttrVal;
```

| 成员名称 | 说明 |
| --- | --- |
| randomTaskAttr | 随机数生成任务。类型定义请参见[aclrtRandomTaskUpdateAttr](25-04_Structs.md#aclrtRandomTaskUpdateAttr)。 |
| aicAivTaskAttr | 在Cube\Vector计算单元上执行的计算任务。类型定义请参见[aclrtAicAivTaskUpdateAttr](25-04_Structs.md#aclrtAicAivTaskUpdateAttr)。 |

<!-- npu="A3,910b" id11 -->
Atlas A3系列产品、Atlas A2系列产品支持随机数生成任务。
<!-- end id11 -->

<!-- npu="310p" id12 -->
Atlas推理系列产品不支持随机数生成任务。
<!-- end id12 -->

<br>

<a id="aclrtUtilizationInfo"></a>

## aclrtUtilizationInfo

```c
typedef struct aclrtUtilizationInfo {
    int32_t cubeUtilization;   // Cube利用率
    int32_t vectorUtilization; // Vector利用率
    int32_t aicpuUtilization;  // AI CPU利用率
    int32_t memoryUtilization; // Device内存利用率
    aclrtUtilizationExtendInfo* utilizationExtend; // 预留参数，当前设置为null
} aclrtUtilizationInfo;
```

<br>

<a id="aclrtUuid"></a>

## aclrtUuid

```c
typedef struct aclrtUuid {
    char bytes[16];    // 一个16字节的字符串，作为Device的唯一标识
} aclrtUuid;
```

<br>

<a id="dim3"></a>

## dim3

```c
typedef struct dim3 {
    uint32_t x;
    uint32_t y;
    uint32_t z;
#ifdef __cplusplus
#if __cplusplus >= 201103L
    constexpr dim3(uint32_t vx = 1, uint32_t vy = 1, uint32_t vz = 1) : x(vx), y(vy), z(vz) {}
#else
    dim3(uint32_t vx = 1, uint32_t vy = 1, uint32_t vz = 1) : x(vx), y(vy), z(vz) {}
#endif
#endif // __cplusplus
} dim3;
```

- C++环境下，dim3提供默认构造函数，三个成员变量默认初始化为1。
- C语言环境下，dim3为普通结构体，使用时需显式初始化各成员变量。

<br>
