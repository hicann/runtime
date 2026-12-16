# 11-09 Stream Memory Operations

<!-- md-trans-meta sourceCommit=cd3d612482cc86ed5153fe60854bc9bce7c6c13f translatedAt=2026-12-07T03:52:36.003Z pushedAt=2026-12-14T02:28:35.317Z nl=2 -->

This topic describes the memory value write and wait APIs, which are used to asynchronously write to or wait for memory values on a stream.

- [`aclError aclrtValueWrite(void* devAddr, uint64_t value, uint32_t flag, aclrtStream stream)`](#aclrtValueWrite): Writes data to the specified memory. This is an asynchronous API.
- [`aclError aclrtValueWait(void* devAddr, uint64_t value, uint32_t flag, aclrtStream stream)`](#aclrtValueWait): Waits until the data in the specified memory meets certain conditions and then releases the block. This is an asynchronous API.
- [`aclError aclrtStreamBatchMemOp(aclrtStreamBatchMemOpParams* paramArray, size_t count, uint32_t flags, aclrtStream stream)`](#aclrtStreamBatchMemOp): Submits write or wait operations in batches in the order of elements in `paramArray`. It is an asynchronous API.

<a class="method_anchor" id="aclrtValueWrite"></a>

## aclrtValueWrite

```c
aclError aclrtValueWrite(void* devAddr, uint64_t value, uint32_t flag, aclrtStream stream)
```

### Supported Products

<!-- npu="950" id2234 -->
- Ascend 950PR&950DT products: Supported
<!-- end id2234 -->
<!-- npu="A3" id2235 -->
- Atlas A3 products: Supported
<!-- end id2235 -->
<!-- npu="910b" id2236 -->
- Atlas A2 products: Supported
<!-- end id2236 -->
<!-- npu="310b" id2237 -->
- Atlas 200I/500 A2 inference products: Not Supported
<!-- end id2237 -->
<!-- npu="310p" id2238 -->
- Atlas inference products: Not Supported
<!-- end id2238 -->
<!-- npu="910" id2239 -->
- Atlas training products: Not Supported
<!-- end id2239 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-09_stream_memory_operation_res.md#id1 -->

### Description

Writes data to the specified memory. This is an asynchronous API.

### Parameters

| Name | Input/Output | Description |
| --- | :---: | --- |
| devAddr | Input | Device-side memory address.<br>The user must request device memory in advance (for example, by calling the **aclrtMalloc** API). **devAddr** must be 8-byte aligned, and the effective memory bit width is 64 bits. |
| value | Input | Data to be written to the memory. |
| flag | Input | Reserved parameter, which is currently fixed to **0**. |
| stream | Input | Stream on which the data write task is executed. For details about the type definition, see [aclrtStream](25-05_Typedefs.md#aclrtStream).<br>Passing **NULL** is supported here, indicating that the default stream is used. |

### Return Values

Returns **0** if the operation is successful; returns other values if the operation fails. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtValueWait"></a>

## aclrtValueWait

```c
aclError aclrtValueWait(void* devAddr, uint64_t value, uint32_t flag, aclrtStream stream)
```

### Supported Products

<!-- npu="950" id883 -->
- Ascend 950PR&950DT products: Supported
<!-- end id883 -->
<!-- npu="A3" id884 -->
- Atlas A3 products: Supported
<!-- end id884 -->
<!-- npu="910b" id885 -->
- Atlas A2 products: Supported
<!-- end id885 -->
<!-- npu="310b" id886 -->
- Atlas 200I/500 A2 inference products: Not Supported
<!-- end id886 -->
<!-- npu="310p" id887 -->
- Atlas inference products: Not Supported
<!-- end id887 -->
<!-- npu="910" id888 -->
- Atlas training products: Not Supported
<!-- end id888 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-09_stream_memory_operation_res.md#id2 -->

### Description

Waits until the data in the specified memory meets certain conditions and then releases the block. This is an asynchronous API.

### Parameters

| Name | Input/Output | Description |
| --- | :---: | --- |
| **devAddr** | Input | Device-side memory address.<br>The effective memory bit width of **devAddr** is 64 bits. |
| **value** | Input | Value to be compared with the data in the memory. |
| **flag** | Input | Comparison method. The block is released after the condition is met. The values are as follows:<br>ACL_STREAM_WAIT_VALUE_GEQ = 0x00000000U;  // Wait until (int64_t)(\*devAddr - value) >= 0 <br>ACL_STREAM_WAIT_VALUE_EQ = 0x00000001U;  // Wait until \*devAddr == value <br>ACL_STREAM_WAIT_VALUE_AND = 0x00000002U;  // Wait until (\*devAddr & value) != 0 <br>ACL_STREAM_WAIT_VALUE_NOR = 0x00000003U;  // Wait until ~(\*devAddr \| value) != 0 |
| **stream** | Input | Stream on which the wait task is executed. For details about the type definition, see [aclrtStream](25-05_Typedefs.md#aclrtStream).<br>Passing **NULL** is supported here, indicating that the default stream is used. |

### Return Values

Returns **0** if the operation is successful; returns other values if the operation fails. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a id="aclrtStreamBatchMemOp"></a>

## aclrtStreamBatchMemOp

```c
aclError aclrtStreamBatchMemOp(aclrtStreamBatchMemOpParams* paramArray, size_t count, uint32_t flags, aclrtStream stream)
```

### Supported Products

<!-- npu="950" id5003 -->
- Ascend 950PR&950DT products: Supported
<!-- end id5003 -->
<!-- npu="A3" id5004 -->
- Atlas A3 products: Supported
<!-- end id5004 -->
<!-- npu="910b" id5005 -->
- Atlas A2 products: Supported
<!-- end id5005 -->
<!-- npu="310b" id5006 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id5006 -->
<!-- npu="310p" id5007 -->
- Atlas inference products: Not supported
<!-- end id5007 -->
<!-- npu="910" id5008 -->
- Atlas training products: Not supported
<!-- end id5008 -->
<!-- @ref: runtime/res/docs/zh/api_ref/11-09_stream_memory_operation_res.md#id3 -->

### Function Description

Submits write or wait operations on the specified stream in the order of elements in `paramArray`. Both the written value and the compared value are of the `uint64_t` type. This is an asynchronous API.

The API first checks the array pointer, `count`, and `flags`, and then checks the operation type, device memory address, `flag`, and unused reserved bytes of each item. Submission starts only after all checks pass. If any check fails, the entire batch is not submitted.

When multiple threads submit tasks to the same stream, other tasks may be inserted between two operations of this batch.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| paramArray | Input | Array of operation parameters on the host, containing at least `count` elements. The array must remain valid and unchanged during the call, and can be released or reused after the API returns. See [aclrtStreamBatchMemOpParams](25-04_Structs.md#aclrtStreamBatchMemOpParams) for the type definition. |
| count | Input | Number of operations, in the range [1,255]. |
| flags | Input | Reserved parameter, currently fixed to **0**. |
| stream | Input | Stream on which the memory operation tasks are executed. See [aclrtStream](25-05_Typedefs.md#aclrtStream) for the type definition.<br>Here, you can pass **NULL**, which indicates that the default stream is used. |

### Return Values

Returns **0**, indicating that the entire batch of tasks is submitted successfully. After submitting tasks on a stream that is not in the captured state, you can call [aclrtSynchronizeStream](06_stream_management.md#aclrtSynchronizeStream) to wait for execution complete.

Other return values indicate failure. See [aclError](25-01_aclError.md#aclError). When an error is encountered during item-by-item submission, the API returns immediately and stops submitting subsequent operations. Operations that have already been submitted are not rolled back. The return value only provides an error code, and the caller should avoid directly retrying the entire batch.

### Constraints

- For the wait condition, see the `flag` description of [aclrtValueWait](#aclrtValueWait). If a write is used to release a wait, the write should be placed before the wait operation on the same stream, or arranged on another stream that can execute the write independently. Avoid multiple streams waiting for each other.
- The target device memory must remain valid until the operation execution is complete.
- When called on a stream in the ACL Graph capture state, the operations of this batch are recorded into the model in array order and run when the model is executed by calling [aclmdlRIExecuteAsync](15_model_running_instance_management.md#aclmdlRIExecuteAsync). The target device memory must remain valid until the last execution of the model is complete. For multiple executions, initialize the memory value as required by the business.

### Example

```c
aclrtStreamBatchMemOpParams ops[2] = {0};
ops[0].valueWrite.operation = ACL_RT_STREAM_MEM_OP_VALUE_WRITE;
ops[0].valueWrite.devAddr = devAddr;
ops[0].valueWrite.value = 1;
ops[1].valueWait.operation = ACL_RT_STREAM_MEM_OP_VALUE_WAIT;
ops[1].valueWait.devAddr = devAddr;
ops[1].valueWait.value = 1;
ops[1].valueWait.flag = ACL_STREAM_WAIT_VALUE_EQ;
aclError ret = aclrtStreamBatchMemOp(ops, 2, 0, stream);
/* Even if ret is not 0, do not automatically retry the entire batch. */
```
