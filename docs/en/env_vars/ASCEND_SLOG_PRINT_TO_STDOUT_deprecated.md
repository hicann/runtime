# ASCEND\_SLOG\_PRINT\_TO\_STDOUT (Deprecated)

<!-- md-trans-meta sourceCommit=497437999797572ecd187d1cb0fa7ca2fa1eee67 translatedAt=2026-12-07T03:44:05.867Z pushedAt=2026-12-11T08:40:45.760Z nl=2 -->

> [!WARNING] Warning
>
> The **ASCEND\_SLOG\_PRINT\_TO\_STDOUT** environment variable is marked as deprecated in CANN 9.2.0 and will be removed in versions after September 30, 2027. It is replaced by [ASCEND\_LOG\_PRINT\_TO\_STDOUT](ASCEND_LOG_PRINT_TO_STDOUT.md).
>
> You are advised not to use it to prevent compatibility issues. If both are configured, **ASCEND\_LOG\_PRINT\_TO\_STDOUT** takes precedence.

## Description

Whether to enable on-screen log display for host-side application logs. When enabled, logs are directly displayed on the screen instead of being saved to log files.

The value can be:

- **0**: disables on-screen log display. Logs are output in the default mode and saved to log files.
- **1**: enables on-screen log display.
- Other values are invalid.

> [!NOTE] Note
>
 > - The value of the environment variable can be viewed by running the **echo $ASCEND\_SLOG\_PRINT\_TO\_STDOUT** command.
 > - If the environment variable is not configured, is set to an invalid value, or is set to an empty value, the default log output mode is used (logs are written to disk only and not displayed on the screen).
 > - This variable does not support the behavior of displaying logs on the screen by level (values **2**/**3**) or "displaying logs on the screen and writing them to the disk". These capabilities are available only on [**ASCEND\_LOG\_PRINT\_TO\_STDOUT**](ASCEND_LOG_PRINT_TO_STDOUT.md).

## Configuration Example

```sh
export ASCEND_SLOG_PRINT_TO_STDOUT=1
```

## Constraints

None

## Supported Models

Supported on all chips.
