# aclprofEventAttributes

| 成员名称 | 说明 |
| --- | --- |
| version | int |
| size | int |
| messageType | int，张量信息取0（`ACL_PROF_MESSAGE_TYPE_TENSOR_INFO`）。其他值交由底层接口处理。 |
| message | dict，当`messageType`为0时，键`tensorInfo`的值为[aclprofTensorInfo](#aclproftensorinfo)字典。 |

## aclprofTensorInfo

| 成员名称 | 说明 |
| --- | --- |
| opNameId | int，算子名称的ID，由[acl.prof.str2id](../Profiling/function-str2id.md)生成。 |
| opTypeId | int，算子类型的ID，由[acl.prof.str2id](../Profiling/function-str2id.md)生成。 |
| resv | int，保留字段，填0。 |
| tensorNum | int，上报的张量数量，不能超过`tensors`列表长度。 |
| kernelType | int，kernel类型。 |
| blockNums | int，block数。 |
| stream | int，stream句柄。 |
| tensors | list[dict]，每个元素为一个[aclprofTensor](#aclproftensor)字典。按顺序读取前`tensorNum`项。数量为0时可省略。 |

## aclprofTensor

| 成员名称 | 说明 |
| --- | --- |
| type | int，0表示输入，1表示输出。 |
| format | int，张量的[数据格式](aclFormat.md)。 |
| dataType | int，张量元素的[数据类型](aclDataType.md)。 |
| shapeDim | int，张量维数，范围为0～8。 |
| shape | list[int]，各维度大小，取值范围为0～2³²−1。提供列表时，其长度至少为`shapeDim`，只读取前`shapeDim`项。 |

## Python数据样例

以下是传给`acl.prof.range_push_ex`的`attr`字典。该Add算子有两个输入张量和一个输出张量，均为ND格式的FP16张量。`stream`为本次提交使用的流句柄。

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
            "kernelType": 2,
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
