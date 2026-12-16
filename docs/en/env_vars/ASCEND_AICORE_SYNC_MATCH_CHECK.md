# ASCEND\_AICORE\_SYNC\_MATCH\_CHECK

<!-- md-trans-meta sourceCommit=5424993ea301604cfd4582979389f340af0e647f translatedAt=2026-12-07T03:42:17.561Z pushedAt=2026-12-11T08:38:47.941Z nl=2 -->

## Description

Controls whether to enable AI Core task synchronization match check. It can be used to locate synchronization instruction mismatch issues in operators, including **set**/**wait** instruction mismatch between different pipelines within the same AI Core, and inter-core synchronization mismatch between different AI Cores.

The value can be:

- **0**: disabled. AI Core task synchronization match check is not enabled.
- **1**: enabled. Runtime performs AI Core task synchronization match check when running AI Core tasks. When a synchronization mismatch is detected, error information such as mismatched pipelines or inter-core asynchrony is output in the error message.
- Other values: Same as when configured to **0**.

>**Note:**
>
>- This environment variable is disabled by default. When it is not configured or is configured as empty, the behavior is the same as when it is configured to **0**.
>- This function is used for operator debugging. Enabling it may affect operator execution performance.

## Configuration Example

```bash
export ASCEND_AICORE_SYNC_MATCH_CHECK=1
```

## Constraints

- This environment variable does not support dynamic modification. The configuration must be completed before calling any Runtime interface. Modifications made after Runtime initialization do not take effect.
- It is recommended to enable this function only when locating AI Core task synchronization mismatch issues, and to disable it promptly after the issue is located.

<!-- npu="950" id1 -->
## Supported Models

Ascend 950PR&950DT products
<!-- end id1 -->
