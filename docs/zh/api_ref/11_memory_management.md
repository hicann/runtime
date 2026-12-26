# 11. 内存管理

本章节描述 CANN Runtime 的内存管理接口，涵盖设备内存分配、主机内存管理、内存拷贝、虚拟内存、统一内存、缓存操作、IPC 内存共享等功能。

## 内存使用说明

各产品型号在内存使用上有一些注意事项，如下所示。

- 若涉及媒体数据处理功能，由于媒体数据处理功能对存放输入、输出数据的内存有更高的要求，因此需调用专用的内存申请接口，例如hi_mpi_dvpp_malloc。

- 调用专用的内存申请接口申请出来的内存可以满足媒体数据处理的要求，也可以在其它任务中使用，例如，从性能角度，为了减少拷贝，媒体数据处理的输出作为模型推理的输入，实现内存复用。

- 但由于媒体数据处理访问的地址空间有限，为确保媒体数据处理时内存足够，除媒体数据处理功能外的其它功能（例如，模型加载），建议调用[内存管理](11_memory_management.md)下的接口申请内存，例如[aclrtMalloc](11-01_device_memory_malloc_and_free.md#aclrtMalloc)接口、[aclrtMallocHost](11-02_host_memory_management.md#aclrtMallocHost)接口等。

<!-- npu="960,950,A3,910b" id1 -->
- 对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，若涉及申请Device上的大页内存，需注意，当前版本为防止大页内存不够用，系统内部已提前预留大页内存，用户在使用大页内存前，可调用[aclrtGetMemInfo](11-01_device_memory_malloc_and_free.md#aclrtGetMemInfo)接口，查询空闲的大页内存。
<!-- end id1 -->

<!-- npu="960,950,A3,910b" id2 -->
- 对于Ascend 960DT系列产品、Ascend 950PR&950DT系列产品、Atlas A3系列产品、Atlas A2系列产品，Ascend EP形态下，Device启动后首次执行推理或训练任务时，会将系统包加载到Device上，因此会占用部分Device内存（300MB左右，不同AI处理器有所不同）。若Device重启，这部分内存才会释放。
<!-- end id2 -->

<!-- npu="910,310p,310b" id3 -->
- 对于Atlas 200I/500 A2推理产品、Atlas推理系列产品、Atlas训练系列产品，Ascend EP形态下，Device启动后首次执行推理任务时，会将AI CPU算子从Host搬迁到Device上并缓存在Device上，用于性能提升，因此会占用部分Device内存（100MB~200MB左右，不同AI处理器有所不同）。若Device重启，这部分AI CPU算子缓存才会释放。
<!-- end id3 -->

---

本分类包含以下子类：

- [11-01 设备内存分配与释放](11-01_device_memory_malloc_and_free.md)
- [11-02 主机内存管理](11-02_host_memory_management.md)
- [11-03 内存拷贝与设置](11-03_memory_copy_and_set.md)
- [11-04 虚拟内存管理](11-04_virtual_memory_management.md)
- [11-05 统一寻址](11-05_unified_addressing.md)
- [11-06 CMO 缓存操作](11-06_CMO_memory_operation.md)
- [11-07 IPC 进程间内存共享](11-07_IPC_memory_sharing.md)
- [11-08 自定义内存分配器](11-08_custom_memory_allocator.md)
- [11-09 流内存操作](11-09_stream_memory_operation.md)
- [11-10 Stream有序内存分配](11-10_ordered_stream_memory_allocation.md)
- [11-11 Device变量内存操作](11-11_device_variable_memory_operation.md)
