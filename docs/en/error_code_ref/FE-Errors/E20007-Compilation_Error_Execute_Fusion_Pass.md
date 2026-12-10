# E20007 Compilation\_Error\_Execute\_Fusion\_Pass

## Symptom

The following is error format. The meanings of the placeholders %s in sequence are: fusion pass name, fusion pass type.

```text
Graph fusion pass %s failed. The pass type is %s. Check the error log to locate the fusion pass code and review its implementation logic to identify the root cause.
```

Error example:

```text
Graph fusion pass UserSemanticInferencePass failed. The pass type is built-in-before-transnode-insertion-graph-pass. Check the error log to locate the fusion pass code and review its implementation logic to identify the root cause.
```

## Possible Cause

The current scenario is beyond the processing scope of the pass.

## Solution

Based on the error log, locate the specific fusion pass code by the fusion pass name and type, review the pass implementation logic, and determine whether the failed scenario is beyond the processing scope of the pass to identify the root cause. If it is a custom fusion pass, check whether its implementation logic is correct. If the issue cannot be resolved, report it at https://www.hiascend.com/support.
