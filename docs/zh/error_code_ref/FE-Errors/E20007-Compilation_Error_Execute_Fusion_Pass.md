# E20007 Compilation\_Error\_Execute\_Fusion\_Pass

## 错误信息

报错格式如下，占位符%s的含义依次为融合规则名、融合规则类型：

```text
Graph fusion pass %s failed. The pass type is %s. Check the error log to locate the fusion pass code and review its implementation logic to identify the root cause.
```

报错示例如下：

```text
Graph fusion pass UserSemanticInferencePass failed. The pass type is built-in-before-transnode-insertion-graph-pass. Check the error log to locate the fusion pass code and review its implementation logic to identify the root cause.
```

## 可能原因

当前场景超出了融合规则的处理范围。

## 解决方法

请依据错误日志，通过融合规则的名称和类型定位到具体的融合规则代码，检查该融合规则的业务逻辑，判断失败场景是否超出该融合规则的处理范围，从而定位根因。若为自定义融合规则，请核查其业务逻辑实现是否正确。若无法自行解决，可通过<https://www.hiascend.com/support>页面反馈问题。
