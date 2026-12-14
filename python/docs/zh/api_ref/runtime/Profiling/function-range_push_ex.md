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

在提交算子前缓存本次调用的张量信息并记录开始时间。提交后调用[acl.prof.range\_pop](function-range_pop.md)上报这些信息。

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
| attr | dict，事件属性，成员说明和Python数据样例见[aclprofEventAttributes](../datatypes/aclprofEventAttributes.md)。 |

## 返回值说明

| 返回值 | 说明 |
| --- | --- |
| ret | int，错误码。<br>返回0表示成功。<br>返回其它值表示失败。 |

## 约束说明

在同一线程内与[acl.prof.range\_pop](function-range_pop.md)配对使用。完成当前算子的pop后再push下一个算子。
