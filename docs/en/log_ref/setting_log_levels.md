# Setting Log Levels

<!-- md-trans-meta sourceCommit=cd3d612482cc86ed5153fe60854bc9bce7c6c13f translatedAt=2026-12-07T03:46:04.802Z pushedAt=2026-12-11T02:42:49.106Z nl=2 -->

## Overview

Logs record the running status of the runtime environment and the processing of functional flows. They are an important tool and means for maintenance personnel to view the system status and locate problems. Based on the log level set by the system, the log module records content at different levels of detail to meet different system maintenance requirements.

The log levels in ascending order are: DEBUG < INFO < WARNING < ERROR. The lower the level, the more detailed the output logs.

- **0**: DEBUG (debug level). Logs at this level record debugging information, which helps developers or maintenance personnel locate problems.
- 1: INFO (normal level). Logs at this level record information about normal system running.
- 2: WARNING (warning level). Logs at this level record information indicating that the system state is inconsistent with the expected state but does not affect the running of the entire system.
- 3: ERROR (general error level). Logs at this level record the following errors:
  - Unexpected data or events.
  - Errors that have a wide impact but can be handled within the module.
  - Errors confined within the module.
  - Errors that have a minor impact on other modules, for example, failure to create a statistics task.
  - Errors that cause call failures.
  - Information about error states and possible causes of errors in the case of service logic errors.
- 4: NULL (NULL level). No logs are output.

Debug logs default to the ERROR level and support log level adjustment. Security logs default to the DEBUG level, and runtime logs default to the INFO level. Neither security logs nor runtime logs support log level adjustment.

The following describes the specific methods for setting log levels. For details about the related environment variables, see [Environment Variable Reference](https://gitcode.com/cann/docs/blob/9.3.0/docs/en/env-vars/README.md).

## Setting the Application Log Level

- Set the global log level through **ASCEND\_GLOBAL\_LOG\_LEVEL**:

  ```sh
  export ASCEND_GLOBAL_LOG_LEVEL=1
  ```

- Set the module log level through **ASCEND\_MODULE\_LOG\_LEVEL**:

  ```sh
  export ASCEND_MODULE_LOG_LEVEL=TDT=0:DRV=0
  ```

- Set whether to enable event logs through **ASCEND\_GLOBAL\_EVENT\_ENABLE**:

  ```sh
  export ASCEND_GLOBAL_EVENT_ENABLE=0
  ```

## Setting the Log Level for Display on the Screen

Enable host-side application log display on the screen and specify the log level for display through **ASCEND\_LOG\_PRINT\_TO\_STDOUT**. When on-screen log display is enabled, logs are still persisted to disk as a copy:

```sh
export ASCEND_LOG_PRINT_TO_STDOUT=2
```

The actual log level for display on the screen is determined jointly by this environment variable and **ASCEND\_GLOBAL\_LOG\_LEVEL**, taking the higher of the two levels. For example, when **ASCEND\_GLOBAL\_LOG\_LEVEL=2** and **ASCEND\_LOG\_PRINT\_TO\_STDOUT=3**, the log level for display on the screen is **ERROR**.

The deprecated variable **ASCEND\_SLOG\_PRINT\_TO\_STDOUT** does not support this capability: it only retains the original 0/1 switch semantics (=1 means that logs are only displayed on the screen but not persisted to disks).

Event logs have an independent level and are not filtered by the on-screen log display level: when **ASCEND\_LOG\_PRINT\_TO\_STDOUT=1**, event logs are displayed on the screen; when **=2/3**, logs are not displayed on the screen. The persistence of event logs to disk is controlled by **ASCEND\_GLOBAL\_EVENT\_ENABLE**.

## Setting the System Log Level

For the Ascend EP form, use the msnpureport tool. For details, see [msnpureport Tool Usage Guide](https://support.huawei.com/enterprise/en/ascend-computing/ascend-hdk-pid-252764743?category=reference-guides&subcategory=command-reference).

<!-- npu="310b" id1 -->
For the Ascend RC form, on Atlas 200I/500 A2 inference products, use the `/etc/slog.conf` configuration file to set the global log level, module log level, and whether to enable event logs. For details, see [Viewing the Log Configuration File](viewing_config_file.md). After the settings are complete, restart the **slogd** process for the configuration to take effect. For details, see [Restarting Log Processes](restarting_log_processes.md).
<!-- end id1 -->
