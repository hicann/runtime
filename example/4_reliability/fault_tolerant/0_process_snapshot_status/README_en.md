# 0_process_snapshot_status

## Description

Check whether the current process can report snapshot diagnostics on Device 0. The sample verifies that the process is `RUNNING` and prints its snapshot service thread ID. It queries only the current process.

## Product Support

| Product | Supported |
| --- | --- |
| Atlas A2 series | √ |
| Atlas A3 series | √ |
| Ascend 950PR/Ascend 950DT | 950PR √, 950DT × |

The snapshot query APIs are experimental. The environment must allow Runtime to start the snapshot service thread.

## Compile and Run

Set up the matching CANN and driver as described in the [sample guide](../../../README_en.md), then run `bash run.sh` in this directory.

## CANN RUNTIME API

- Query the current process's snapshot state with `aclrtSnapshotProcessGetState`.
- Query the snapshot service thread ID with `aclrtSnapshotProcessGetRestoreThreadId`. Retry a limited number of times on the Runtime internal error that may occur during service startup.

## Sample Output

Expected output format. The system assigns the process and thread IDs.

```text
[INFO]  Process ... is RUNNING. Snapshot service thread ID: ...
[INFO]  Process snapshot status sample passed.
```
