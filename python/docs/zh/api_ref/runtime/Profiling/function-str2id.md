# 函数：str2id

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

将字符串转换为Profiling使用的64位哈希ID，可用于标识算子名称或算子类型。

## 函数原型

- **C函数原型**

    ```c
    uint64_t aclprofStr2Id(const char *message)
    ```

- **python函数**

    ```python
    msg_id = acl.prof.str2id(message)
    ```

## 参数说明

| 参数名 | 说明 |
| --- | --- |
| message | str，待转换的字符串，例如算子名称或类型。字符串中不能包含空字符（\0）。 |

## 返回值说明

| 返回值 | 说明 |
| --- | --- |
| msg_id | int，64位无符号哈希ID。返回`2**64 - 1`表示转换失败。 |

## 约束说明

在调用[acl.prof.range\_push\_ex](function-range_push_ex.md)之前获取ID。
