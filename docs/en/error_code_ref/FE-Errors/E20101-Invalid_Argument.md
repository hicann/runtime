# E20101 Invalid\_Argument

## Symptom

The following is error format. The meanings of the placeholders %s in sequence are: parameter value, parameter name, error cause.

```text
Value %s for parameter %s is invalid. Reason: %s.
```

Error example:

```text
Value -1 for parameter --aicore_num is invalid. Reason: The AI Core num should be a positive integer.
```

## Solution

Check the reason in the error message, correct the value of the parameter accordingly, and try again. If the issue cannot be resolved, report it at https://www.hiascend.com/support.
