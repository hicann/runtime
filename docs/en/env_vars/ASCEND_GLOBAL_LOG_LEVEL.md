# ASCEND\_GLOBAL\_LOG\_LEVEL

<!-- md-trans-meta sourceCommit=894d64aab0d014da2cb4c1996ed07a85bb42ee8c translatedAt=2026-12-07T03:42:16.257Z pushedAt=2026-12-11T02:00:17.598Z nl=2 -->

## Description

Sets the log level of application logs and the log level of each module. Only debug logs are supported.

The value can be:

- **0**: DEBUG level.
- **1**: INFO level.
- **2**: WARNING level.
- **3**: ERROR level, which is the default level.
- **4**: NULL level, in which no logs are output.
- Other values: invalid.

> [!NOTE] Note
>
>- You can run the **echo $ASCEND_GLOBAL_LOG_LEVEL** command to view the log level set for the environment variable.
>- If the environment variable is not set, is set to an invalid value, or is set as empty, the default log level is used.
>- After the log level is set to **DEBUG**, service performance may be affected due to excessive log traffic.

## Configuration Example

```sh
export ASCEND_GLOBAL_LOG_LEVEL=1
```

## Constraints

None

## Supported Models

Supported on all chips.
