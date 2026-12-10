# E20001 Compilation\_Error

## Symptom

The following is error format. The meanings of the placeholders %s in sequence are: op name, op type.

```text
Operator %s compilation failed. Optype is %s. Check the stack information near the error location in the log to identify the direct cause, then determine whether the issue lies in the operator implementation or the input arguments.
```

Error example:

```text
Operator QuantBatchMatmulV3 compilation failed. Optype is QuantBatchMatmulV3. Check the stack information near the error location in the log to identify the direct cause, then determine whether the issue lies in the operator implementation or the input arguments.
```

## Possible Cause

1. The operator has an invalid argument.
2. The operator implementation logic is abnormal.

## Solution

Check the stack information near the error location in the log to identify the direct cause, and then troubleshoot based on the direct cause: 1. If the operator input arguments are invalid, check whether the inputs passed to the operator (such as shape, dtype, format, and attributes) meet the operator constraints. 2. If the operator implementation is abnormal, check the operator implementation code and tiling logic. If the issue cannot be resolved, report it at https://www.hiascend.com/support.
