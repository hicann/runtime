# E20001 Compilation\_Error

## 错误信息

报错格式如下，占位符%s的含义依次为算子名称、算子类型：

```text
Operator %s compilation failed. Optype is %s. Check the stack information near the error location in the log to identify the direct cause, then determine whether the issue lies in the operator implementation or the input arguments.
```

报错示例如下：

```text
Operator QuantBatchMatmulV3 compilation failed. Optype is QuantBatchMatmulV3. Check the stack information near the error location in the log to identify the direct cause, then determine whether the issue lies in the operator implementation or the input arguments.
```

## 可能原因

算子参数无效或者算子实现逻辑异常。

## 解决方法

请检查日志中报错位置附近的堆栈信息，定位直接原因，并根据直接原因进一步排查：1. 若为算子输入参数非法，请检查传入算子的输入（如shape、dtype、format、属性等）是否符合算子约束要求；2. 若为算子实现异常，请检查算子实现代码与tiling逻辑。若无法自行解决，可通过<https://www.hiascend.com/support>页面反馈问题。
