# EE4004 Internal\_Error\_Enable\_Profiling

## Symptom

The following is error format. The placeholder %s indicates the error cause.

```text
Failed to enable profiling. %s
```

Error example:

```text
Failed to enable profiling. Reason: sample based profiling is ongoing.
```

## Solution

Do not enable profiling repeatedly.
