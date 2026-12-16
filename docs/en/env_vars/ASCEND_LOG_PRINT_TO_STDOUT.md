# ASCEND\_LOG\_PRINT\_TO\_STDOUT

<!-- md-trans-meta sourceCommit=f46a647991668b85976d3d0944fac7b6074d7fd4 translatedAt=2026-12-07T03:43:20.107Z pushedAt=2026-12-11T02:17:57.694Z nl=2 -->

## Description

Whether to enable log display for host-side application logs and specify the log level for display. After this is enabled, logs are displayed on the screen and a copy is also saved to the log file.

The value can be:

- **0**: disable log display on the screen. Logs use the default output mode and are saved only to the log file.
- **1**: enable log display on the screen. All logs controlled by the log level are displayed on the screen.
- **2**: enable log display on the screen. Only WARNING and ERROR logs are displayed on the screen.
- **3**: enable log display on the screen. Only ERROR logs are displayed on screen.
- Other values: invalid.

> [!NOTE] Note
>
 > - Run the **echo $ASCEND\_LOG\_PRINT\_TO\_STDOUT** command to view the value set for the environment variable.
 > - If the environment variable is not configured, is set to an invalid value, or is set to an empty value, logs use the default output mode (saved to the log file only, without being displayed on the screen).
 > - The legacy variable [**ASCEND\_SLOG\_PRINT\_TO\_STDOUT**](ASCEND_SLOG_PRINT_TO_STDOUT_deprecated.md) (deprecated) does not support log display on the screen by level (values **2**/**3**) or "display on the screen while saving to the log file" behavior. It retains only the original 0/1 switch semantics (when set to **1**, logs are displayed on the screen only and are not saved to the log file).
 > - Event logs have an independent level (saving to the log file is controlled by [**ASCEND\_GLOBAL\_EVENT\_ENABLE**](ASCEND_GLOBAL_EVENT_ENABLE.md)): when set to **1**, event logs are displayed on the screen along with other logs; when set to **2**/**3**, event logs do not participate in level threshold filtering and are not displayed on screen.
 > - When display on the screen is enabled, logs are displayed on the screen and are still saved to the log file. The actual log level for displaying logs on the screen is determined by this environment variable together with [**ASCEND\_GLOBAL\_LOG\_LEVEL**](ASCEND_GLOBAL_LOG_LEVEL.md), and the higher of the two levels is used. For example:
 > - When ASCEND\_GLOBAL\_LOG\_LEVEL=3 and ASCEND\_LOG\_PRINT\_TO\_STDOUT=2, the log level for displaying logs on the screen is ERROR.
 > - When ASCEND\_GLOBAL\_LOG\_LEVEL=2 and ASCEND\_LOG\_PRINT\_TO\_STDOUT=3, the log level for displaying logs on the screen is ERROR.

## Configuration Example

```sh
export ASCEND_LOG_PRINT_TO_STDOUT=2
```

## Constraints

None

## Supported Models

Supported on all chips.
