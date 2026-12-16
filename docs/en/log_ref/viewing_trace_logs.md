# Viewing Trace Logs

<!-- md-trans-meta sourceCommit=cd3d612482cc86ed5153fe60854bc9bce7c6c13f translatedAt=2026-12-07T03:47:35.302Z pushedAt=2026-12-11T02:52:48.502Z nl=2 -->

## Overview

The trace mechanism records the maintenance and test information of the software stack in memory during the runtime process, and saves it to a file when a program error occurs or the process ends. This avoids frequently generating and recording log files during program execution, which will affect performance. Currently, this feature is supported only in the Ascend EP standard form.

## Log Description

The default root directory for writing trace logs to the disk is "`$HOME/ascend/atrace/`". You can also specify the trace log disk write path via the environment variable **ASCEND\_WORK\_PATH**, for example, by setting **export ASCEND\_WORK\_PATH=/home/test**. For details, see [Environment Variable Reference](https://gitcode.com/cann/docs/blob/9.3.0/docs/en/env-vars/README.md).

The specific storage path of trace logs is "`$HOME/ascend/atrace/trace_{Process group PID}_{PID of the process that initially loads the trace dynamic library}_{Timestamp of the initial load of the trace dynamic library}/{event_name}_event_{Current process PID}_{Timestamp when the directory is generated}/`", where **event\_name** indicates the event type, and the value can be as follows: **schedule** (service process exception, such as an operator execution error), **stackcore** (process crash or receipt of an abnormal signal), and **exit** (normal process exit and destruction).

**Table 1**  Trace log file description

|Storage Path|Description|
|--|--|
|`schedule_tracer_ts_{device_id}.txt`|Maintenance and test information returned by Task Schedule to the host side, including registers, hardware buffers, and bitmaps, when an AI Core error or notify wait timeout occurs.|
|`stackcore_tracer_{signal}_{tid}_{program_name}_{time}.txt`|A lightweight core file recorded when the host service process crashes, including stack frame addresses and base addresses. This file needs to be parsed using the asys tool. For details, see the [asys tool](https://gitcode.com/cann/oam-tools/blob/9.3.0/docs/en/user_guide/asys/stackcore_files_parsing.md).|
|`schedule_tracer_{object_name}.txt`|Trace information reported by modules such as Runtime and HCCL during the runtime process, recording the runtime information.|
|`schedule_tracer_{object_name}.bin`|Trace information reported by modules such as AI CPU during runtime, recording the runtime process. It is stored in binary format and needs to be parsed using the asys tool. For details, see the [asys tool](https://gitcode.com/cann/oam-tools/blob/9.3.0/docs/en/user_guide/asys/trace_files_parsing.md).|

- Configure the delay for transmitting device-side logs back to the host side via the environment variable **ASCEND\_LOG\_DEVICE\_FLUSH\_TIMEOUT**. For details, see [Environment Variable Reference](https://gitcode.com/cann/docs/blob/9.3.0/docs/en/env-vars/README.md).
- Control the aging specification of the "`schedule_event_{PID of the current process}_{timestamp when the directory is generated}`" subdirectory under "`$HOME/ascend/atrace/trace_{Process group PID}_{PID of the process that initially loads the trace dynamic library}_{Timestamp of the initial load of the trace dynamic library}/`" via the environment variable **ASCEND\_TRACE\_RECORD\_NUM**. For details, see [Environment Variable Reference](https://gitcode.com/cann/docs/blob/9.3.0/docs/en/env-vars/README.md).

The preceding directory is shared by all applications in the container or physical machine. New application processes are continuously added, and logs keep increasing. Therefore, you need to periodically clean up this directory (you can use the built-in logrotate to split logs). Otherwise, insufficient disk space may occur and affect normal service running.
