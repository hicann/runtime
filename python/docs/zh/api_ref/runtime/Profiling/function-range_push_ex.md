# 函数：range\_push\_ex

## 产品支持情况

<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：支持
<!-- end id6 -->

## 功能说明

本接口用于标记一次Profiling数据上报的起点。当传入的事件属性字典`attr`中`messageType`为0（`ACL_PROF_MESSAGE_TYPE_TENSOR_INFO`）时，Profiling记录当前时间戳作为起始时间，并缓存`attr`中的输入、输出Tensor信息，供后续[acl.prof.range\_pop](function-range_pop.md)接口上报。

本接口与`acl.prof.range_pop`接口配对使用，在下发算子任务前调用。

## 函数原型

- **C函数原型**

    ```c
    aclError aclprofRangePushEx(aclprofEventAttributes *attr)
    ```

- **python函数**

    ```python
    ret = acl.prof.range_push_ex(attr)
    ```

## 参数说明

| 参数名 | 说明 |
| --- | --- |
| attr | dict，需要上报的Tensor信息。成员说明和Python数据样例见[aclprofEventAttributes](../datatypes/aclprofEventAttributes.md)。 |

## 返回值说明

| 返回值 | 说明 |
| --- | --- |
| ret | int，错误码。<br>返回0表示成功。<br>返回其它值表示失败。 |

## 约束说明

- 与[acl.prof.range\_pop](function-range_pop.md)接口配对使用，先调用`acl.prof.range_push_ex`接口，再调用`acl.prof.range_pop`接口。
- 按[aclprofEventAttributes](../datatypes/aclprofEventAttributes.md)的要求填写`attr`。pyACL会检查Tensor数量、维数和列表长度等边界条件。其余参数取值的正确性由用户自行保证，接口不进行校验。
