# 函数：range\_pop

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

本接口用于完成一次Profiling数据上报。调用本接口后，Profiling获取当前时间戳，并上报[acl.prof.range\_push\_ex](function-range_push_ex.md)缓存的Tensor信息，算子的Tensor信息将关联到本次Profiling采集结果中。

本接口与`acl.prof.range_push_ex`接口配对使用，在下发算子任务后调用。

## 函数原型

- **C函数原型**

    ```c
    aclError aclprofRangePop()
    ```

- **python函数**

    ```python
    ret = acl.prof.range_pop()
    ```

## 参数说明

无

## 返回值说明

| 返回值 | 说明 |
| --- | --- |
| ret | int，错误码。<br>返回0表示成功。<br>返回其它值表示失败。 |

## 约束说明

- 与[acl.prof.range\_push\_ex](function-range_push_ex.md)接口配对使用，先调用`acl.prof.range_push_ex`接口，再调用`acl.prof.range_pop`接口。
