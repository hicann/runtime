# 0_process_snapshot_status

## 描述

在 Device 0 上检查当前进程能否提供快照诊断信息。样例确认进程处于 `RUNNING` 状态，并打印快照服务线程 ID。查询范围仅限当前进程。

## 产品支持情况

| 产品 | 是否支持 |
| --- | --- |
| Atlas A2 系列产品 | √ |
| Atlas A3 系列产品 | √ |
| Ascend 950PR/Ascend 950DT | 950PR √，950DT × |

快照查询接口为试验特性。运行环境须允许 Runtime 启动快照服务线程。

## 编译运行

按[样例使用指导](../../../README.md#运行样例)准备配套 CANN 和驱动，在本目录执行 `bash run.sh`。

## CANN RUNTIME API

在该Sample中，涉及的关键功能点及其关键接口，如下所示：

- 查询当前进程的快照状态。使用 `aclrtSnapshotProcessGetState`。
- 查询快照服务线程 ID。使用 `aclrtSnapshotProcessGetRestoreThreadId`，对服务启动期间可能返回的 Runtime 内部错误做有限重试。

## 示例输出

预期输出格式如下，进程 ID 和线程 ID 由系统分配。

```text
[INFO]  Process ... is RUNNING. Snapshot service thread ID: ...
[INFO]  Process snapshot status sample passed.
```
