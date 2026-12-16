# ASCEND\_TRACE\_RECORD\_NUM

<!-- md-trans-meta sourceCommit=894d64aab0d014da2cb4c1996ed07a85bb42ee8c translatedAt=2026-12-07T03:43:59.906Z pushedAt=2026-12-11T02:30:10.423Z nl=2 -->

## Description

Sets the aging specification of trace log files. The value range is \[10, 1000\].

Specifically, it refers to the aging specification of the `schedule_event_{Current process PID}_{Timestamp when the directory is generated}` subdirectory under the `$HOME/ascend/atrace/trace_{Process group PID}_{PID of the process that initially loads the trace dynamic library}_{Timestamp of the initial load of the trace dynamic library}/` directory. The trace log files on the host side and the trace log files on the device side are counted separately. After configuration, the number of directories on the host and device sides is controlled separately.

## Configuration Example

```sh
export ASCEND_TRACE_RECORD_NUM=15
```

This indicates that a maximum of 15 directories named `schedule_event_{Current process PID}_{Timestamp when the directory is generated}` are generated under `$HOME/ascend/atrace/trace_{Process group PID}_{PID of the process that initially loads the trace dynamic library}_{Timestamp of the initial load of the trace dynamic library}/`. When the number of directories exceeds this limit, directories with older timestamps are automatically deleted.

## Constraints

None

## Supported Models

Supported on all chips.
