# aclprofEventAttributes

| 成员名称 | 说明 |
| --- | --- |
| version | int，预留值，当前版本固定填1。 |
| size | int，预留值，当前版本在64位环境下固定填16。 |
| messageType | int，消息类型，取值参见[aclprofMessageType](#aclprofmessagetype)。 |
| message | dict，当`messageType`为0时，键`tensorInfo`的值为[aclprofTensorInfo](#aclproftensorinfo)字典。 |

## aclprofTensorInfo

| 成员名称 | 说明 |
| --- | --- |
| opNameId | int，算子名称的ID，由[acl.prof.str2id](../Profiling/function-str2id.md)生成。 |
| opTypeId | int，算子类型的ID，由[acl.prof.str2id](../Profiling/function-str2id.md)生成。 |
| resv | int，保留字段，填0。 |
| tensorNum | int，待上报的输入、输出Tensor总数，不能超过`tensors`列表长度。 |
| kernelType | int，预留字段，固定设置为0。 |
| blockNums | int，下发算子时指定的block数。 |
| stream | int，下发算子时使用的stream句柄。 |
| tensors | list[dict]，每个元素为一个[aclprofTensor](#aclproftensor)字典。按顺序读取前`tensorNum`项。数量为0时可省略。 |

## aclprofTensor

| 成员名称 | 说明 |
| --- | --- |
| type | int，Tensor类型。0表示输入Tensor，1表示输出Tensor。 |
| format | int，Tensor的数据格式，取值参见[aclFormat](aclFormat.md)。 |
| dataType | int，Tensor元素的数据类型，取值参见[aclDataType](aclDataType.md)。 |
| shapeDim | int，`shape`中的有效维度个数，取值范围为0～8。 |
| shape | list[int]，按维度顺序填写各维度的大小，每个值的取值范围为0～2³²−1。当`shapeDim`大于0时，应提供至少包含`shapeDim`个元素的列表。仅上报前`shapeDim`个维度。 |

## Python数据样例

以下是传给`acl.prof.range_push_ex`的`attr`字典。该Add算子有两个输入Tensor和一个输出Tensor，均为ND格式的FP16Tensor。`stream`为下发该算子时使用的流句柄。

```python
attr = {
    "version": 1,
    "size": 16,
    "messageType": 0,
    "message": {
        "tensorInfo": {
            "opNameId": acl.prof.str2id("add_custom"),
            "opTypeId": acl.prof.str2id("Add"),
            "resv": 0,
            "tensorNum": 3,
            "kernelType": 0,
            "blockNums": 8,
            "stream": stream,
            "tensors": [
                {"type": 0, "format": 2, "dataType": 1, "shapeDim": 2, "shape": [8, 2048]},
                {"type": 0, "format": 2, "dataType": 1, "shapeDim": 2, "shape": [8, 2048]},
                {"type": 1, "format": 2, "dataType": 1, "shapeDim": 2, "shape": [8, 2048]},
            ],
        },
    },
}
```

## aclprofMessageType

| 数据格式 | 说明 |
| --- | --- |
| ACL_PROF_MESSAGE_TYPE_TENSOR_INFO = 0 | 上报Tensor信息。 |
