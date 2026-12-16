# 21. Snapshot Management

<!-- md-trans-meta sourceCommit=1e4f8794093e7282833e7ab2b2a0ee7825a59635 translatedAt=2026-12-07T04:00:18.752Z pushedAt=2026-12-14T02:28:35.331Z nl=2 -->

This chapter describes the snapshot management APIs of CANN Runtime, which are used to lock, back up, restore, and query the state of the target process, as well as to register and unregister callbacks of this process.

- [`aclError aclrtSnapShotProcessLock(int pid, void* reserve)`](#aclrtSnapShotProcessLock): Locks the target process to prevent subsequent runtime API calls of the target process, including device setting/release, memory allocation/release/copy, creation and destruction of resources such as context, stream, event, and Notify, and some task dispatch APIs.
- [`aclError aclrtSnapShotProcessBackup(int pid, aclrtSnapShotBackupArgs *args)`](#aclrtSnapShotProcessBackup): Backs up the device resources in the target process and stores them on the host side for subsequent restoration. For the target process, multiple backups are supported, and the last one takes effect.
- [`aclError aclrtSnapShotProcessRestore(int pid, aclrtSnapShotRestoreArgs *args)`](#aclrtSnapShotProcessRestore): Restores the device resources in the target process. Resources are restored based on the backed up device resources, from the last backup point.
- [`aclError aclrtSnapShotProcessUnlock(int pid, void* reserve)`](#aclrtSnapShotProcessUnlock): Unlocks the target process on the device and simultaneously releases the blocking calls of runtime APIs in the target process.
- [`aclError aclrtSnapShotCallbackRegister(aclrtSnapShotStage stage, aclrtSnapShotCallBack callback, void *args)`](#aclrtSnapShotCallbackRegister): Registers a callback function in this process. This callback function will be called at different stages of the snapshot operation of this process. Repeated registration is not supported.
- [`aclError aclrtSnapShotCallbackUnregister(aclrtSnapShotStage stage, aclrtSnapShotCallBack callback)`](#aclrtSnapShotCallbackUnregister): Unregisters the callback function of this process. After unregistering, the callback function will no longer be called in the corresponding snapshot stage of this process.
- [`aclError aclrtSnapshotProcessGetState(int pid, aclrtProcessState* state)`](#aclrtSnapshotProcessGetState): Queries the snapshot state of the target process.
- [`aclError aclrtSnapshotProcessGetRestoreThreadId(int pid, int* tid)`](#aclrtSnapshotProcessGetRestoreThreadId): Queries the snapshot thread ID of the target process.

## Cross-Process Call Constraints

- The caller and the target process must be on the same Linux host and in the same PID and file system view. In addition, the effective user of the caller must be the same as that of the target process, or be the root user.
- The target process must have initialized Runtime. The target user must have an accessible home directory in which the snapshot service directory can be created or written.
- Cross-process APIs return synchronously and wait for the task to complete. If communication is interrupted, an operation that has already started continues to execute.

<a class="method_anchor" id="aclrtSnapShotProcessLock"></a>

## aclrtSnapShotProcessLock

```c
aclError aclrtSnapShotProcessLock(int pid, void* reserve)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id1639 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id1639 -->
<!-- npu="A3" id1640 -->
- Atlas A3 products: Supported
<!-- end id1640 -->
<!-- npu="910b" id1641 -->
- Atlas A2 products: Supported
<!-- end id1641 -->
<!-- npu="310b" id1642 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id1642 -->
<!-- npu="310p" id1643 -->
- Atlas inference products: Not supported
<!-- end id1643 -->
<!-- npu="910" id1644 -->
- Atlas training products: Not supported
<!-- end id1644 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id1 -->

### Function

Locks the target process to prevent subsequent runtime API calls of the target process, including device setting/release, memory allocation/release/copy, creation and destruction of resources such as context, stream, event, and Notify, and some task dispatch APIs.

The initial snapshot state of the target process is **RUNNING**. Before calling this API, you must ensure that the target process is in the **RUNNING** state. After the call succeeds, the target process will become **LOCKED**.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| reserve | Input | Reserved parameter. Currently, only NULL is supported. |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapShotProcessBackup"></a>

## aclrtSnapShotProcessBackup

```c
aclError aclrtSnapShotProcessBackup(int pid, aclrtSnapShotBackupArgs *args)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id1380 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id1380 -->
<!-- npu="A3" id1381 -->
- Atlas A3 products: Supported
<!-- end id1381 -->
<!-- npu="910b" id1382 -->
- Atlas A2 products: Supported
<!-- end id1382 -->
<!-- npu="310b" id1383 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id1383 -->
<!-- npu="310p" id1384 -->
- Atlas inference products: Not supported
<!-- end id1384 -->
<!-- npu="910" id1385 -->
- Atlas training products: Not supported
<!-- end id1385 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id2 -->

### Function

Backs up the device resources in the target process and saves them on the host side for subsequent restoration. For the target process, multiple backups are supported, and the last one takes effect.

Before calling this API, you must ensure that the target process is in the **LOCKED** state. After the call succeeds, the target process will become **BACKED\_UP**.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| args | Input | Backup configuration parameter, of type [aclrtSnapShotBackupArgs](25-04_Structs.md#aclrtSnapShotBackupArgs). |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapShotProcessRestore"></a>

## aclrtSnapShotProcessRestore

```c
aclError aclrtSnapShotProcessRestore(int pid, aclrtSnapShotRestoreArgs *args)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id3130 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id3130 -->
<!-- npu="A3" id3131 -->
- Atlas A3 products: Supported
<!-- end id3131 -->
<!-- npu="910b" id3132 -->
- Atlas A2 products: Supported
<!-- end id3132 -->
<!-- npu="310b" id3133 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id3133 -->
<!-- npu="310p" id3134 -->
- Atlas inference products: Not supported
<!-- end id3134 -->
<!-- npu="910" id3135 -->
- Atlas training products: Not supported
<!-- end id3135 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id3 -->

### Function

Restores device resources in the target process. Resources are restored based on the backed-up device resources, from the last backup point.

Before calling this API, you must ensure that the target process is in the **BACKED\_UP** state. After the call succeeds, the target process will become **LOCKED**.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| args | Input | Restore configuration parameter, of type [aclrtSnapShotRestoreArgs](25-04_Structs.md#aclrtSnapShotRestoreArgs). |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

### Constraints

- Restoration and backup must be performed on the same device (that is, with the same Device ID). During restoration, if the device is occupied by other processes, the restoration fails.

- When **args** is not **NULL**, before restoration, Runtime first checks whether the driver supports device memory snapshot capability, and then checks the backup version information. If the backup version information is invalid, the version does not match, or the query fails, an error is returned. When **args** is **NULL**, the preceding checks are not performed.

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapShotProcessUnlock"></a>

## aclrtSnapShotProcessUnlock

```c
aclError aclrtSnapShotProcessUnlock(int pid, void* reserve)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id2822 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id2822 -->
<!-- npu="A3" id2823 -->
- Atlas A3 products: Supported
<!-- end id2823 -->
<!-- npu="910b" id2824 -->
- Atlas A2 products: Supported
<!-- end id2824 -->
<!-- npu="310b" id2825 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id2825 -->
<!-- npu="310p" id2826 -->
- Atlas inference products: Not supported
<!-- end id2826 -->
<!-- npu="910" id2827 -->
- Atlas training products: Not supported
<!-- end id2827 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id4 -->

### Function

Unlocks the target process on the device and simultaneously releases the blocking calls of runtime APIs in the target process.

Before calling this API, you must ensure that the target process is in the **LOCKED** or **BACKED\_UP** state. After the call succeeds, the target process will become **RUNNING**.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| reserve | Input | Reserved parameter. Currently, only NULL is supported. |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapShotCallbackRegister"></a>

## aclrtSnapShotCallbackRegister

```c
aclError aclrtSnapShotCallbackRegister(aclrtSnapShotStage stage, aclrtSnapShotCallBack callback, void *args)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id2766 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id2766 -->
<!-- npu="A3" id2767 -->
- Atlas A3 products: Supported
<!-- end id2767 -->
<!-- npu="910b" id2768 -->
- Atlas A2 products: Supported
<!-- end id2768 -->
<!-- npu="310b" id2769 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id2769 -->
<!-- npu="310p" id2770 -->
- Atlas inference products: Not supported
<!-- end id2770 -->
<!-- npu="910" id2771 -->
- Atlas training products: Not supported
<!-- end id2771 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id5 -->

### Function

Registers a callback function in this process. This callback function will be called at different stages of the snapshot operation of this process. Repeated registration is not supported. Registering a callback for other processes is not supported. When other processes initiate a cross-process snapshot operation on this process, the callback registered in advance in this process is triggered.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| stage | Input | Snapshot stage that triggers the callback. For the type definition, see [aclrtSnapShotStage](25-02_Enumerations.md#aclrtSnapShotStage). |
| callback | Input | Pointer to the callback function. The system automatically calls this function when the specified snapshot stage is reached.<br>The function is defined as follows:<br>typedef uint32_t (*aclrtSnapShotCallBack)(int32_t deviceId, void* args); |
| args | Input | Pointer to user-defined parameters, which is passed when the callback function is called. It can be NULL, indicating that no additional parameters need to be passed. |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

### Constraints

- The callback function can only be used to back up and restore the service's own state.
- It is prohibited to call Runtime APIs inside a callback function (including but not limited to snapshot management APIs, such as callback function registration and unregistration, process lock and unlock, and asynchronous copy); otherwise, the process may hang or undefined behavior may occur.

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapShotCallbackUnregister"></a>

## aclrtSnapShotCallbackUnregister

```c
aclError aclrtSnapShotCallbackUnregister(aclrtSnapShotStage stage, aclrtSnapShotCallBack callback)
```

**Note: This API is an experimental feature and may change in future releases. Do not use it in production.**

### Supported Products

<!-- npu="950" id1772 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id1772 -->
<!-- npu="A3" id1773 -->
- Atlas A3 products: Supported
<!-- end id1773 -->
<!-- npu="910b" id1774 -->
- Atlas A2 products: Supported
<!-- end id1774 -->
<!-- npu="310b" id1775 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id1775 -->
<!-- npu="310p" id1776 -->
- Atlas inference products: Not supported
<!-- end id1776 -->
<!-- npu="910" id1777 -->
- Atlas training products: Not supported
<!-- end id1777 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id6 -->

### Function Description

Unregisters the callback function of this process. After unregistering, the callback function will no longer be called in the corresponding snapshot stage of this process. Unregistering the callback of other processes is not supported.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| stage | Input | Specifies the snapshot stage that triggers the callback. See [aclrtSnapShotStage](25-02_Enumerations.md#aclrtSnapShotStage) for the type definition. |
| callback | Input | Pointer to the callback function to be unregistered.<br>The function is defined as follows:<br>typedef uint32_t (*aclrtSnapShotCallBack)(int32_t deviceId, void* args); |

### Return Values

Returns **0** on success; other return values indicate failure. See [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapshotProcessGetState"></a>

## aclrtSnapshotProcessGetState

```c
aclError aclrtSnapshotProcessGetState(int pid, aclrtProcessState* state)
```

**Note: This API is an experimental feature and may change in future versions. It does not support use in production environments.**

### Supported Products

<!-- npu="950" id1779 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id1779 -->
<!-- npu="A3" id1780 -->
- Atlas A3 products: Supported
<!-- end id1780 -->
<!-- npu="910b" id1781 -->
- Atlas A2 products: Supported
<!-- end id1781 -->
<!-- npu="310b" id1782 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id1782 -->
<!-- npu="310p" id1783 -->
- Atlas inference products: Not supported
<!-- end id1783 -->
<!-- npu="910" id1784 -->
- Atlas training products: Not supported
<!-- end id1784 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id7 -->

### Function

Queries the snapshot state of the target process.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| state | Output | Snapshot state of the target process, which must not be **NULL**. Writes the state on success and keeps the original value on failure. For the meaning of each state, see [aclrtProcessState](25-02_Enumerations.md#aclrtProcessState). |

### Return Values

0: success; others: failure. For details, see [aclError](25-01_aclError.md#aclError).

<br>
<br>
<br>

<a class="method_anchor" id="aclrtSnapshotProcessGetRestoreThreadId"></a>

## aclrtSnapshotProcessGetRestoreThreadId

```c
aclError aclrtSnapshotProcessGetRestoreThreadId(int pid, int* tid)
```

**Note: This API is an experimental feature and may change in future versions. It does not support use in production environments.**

### Supported Products

<!-- npu="950" id1786 -->
- Ascend 950PR products: Supported
- Ascend 950DT products: Not supported
<!-- end id1786 -->
<!-- npu="A3" id1787 -->
- Atlas A3 products: Supported
<!-- end id1787 -->
<!-- npu="910b" id1788 -->
- Atlas A2 products: Supported
<!-- end id1788 -->
<!-- npu="310b" id1789 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id1789 -->
<!-- npu="310p" id1790 -->
- Atlas inference products: Not supported
<!-- end id1790 -->
<!-- npu="910" id1791 -->
- Atlas training products: Not supported
<!-- end id1791 -->
<!-- @ref: runtime/res/docs/zh/api_ref/21_snapshot_management_res.md#id8 -->

### Function Description

Queries the thread ID that executes the cross-process snapshot operation in the target process.

### Parameters

| Parameter | Input/Output | Description |
| --- | :---: | --- |
| pid | Input | Target process ID, which must be greater than 0. Supports this process and other processes that meet the cross-process call constraints described in this chapter. |
| tid | Output | Linux thread ID in the PID namespace where the target process resides, which must not be **NULL**. Writes a TID greater than 0 on success and keeps the original value on failure. |

### Return Values

Returns **0** on success; other return values indicate failure. See [aclError](25-01_aclError.md#aclError).
