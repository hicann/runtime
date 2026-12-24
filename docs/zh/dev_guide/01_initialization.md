# 初始化

**CANN Runtime**提供了aclInit、aclrtSetDevice接口，在应用程序启动时被调用，结合json配置文件完成如下功能：

- **初始化环境**：设置 CANN Runtime 运行时所需的环境参数，确保所有运行时资源和配置项都被正确加载。
- **设备资源配置**：初始化与硬件相关的资源（如AI处理器、加速卡等）并为其分配资源，使得后续的计算任务可以在适当的设备上执行。
- **设置日志**：提供日志记录的初始化，确保系统的运行状态可以被实时检查与调试。
- **资源管理初始化**：为后续的内存管理、任务调度、内存分配等功能提供资源准备。

以下是初始化及指定计算设备的代码示例，不可以直接拷贝编译运行，仅供参考。

<!-- npu="960,950,A3,910b,910,310p,310b" id1 -->
完整样例代码请参见[Link](https://gitcode.com/cann/runtime/tree/master/example/1_basic_features/device/0_device_normal)。
<!-- end id1 -->

```c
// 初始化
int32_t deviceId = 0;
aclInit(nullptr); // json配置路径为nullptr, 默认初始化
aclrtSetDevice(deviceId);

// SetDevice后才可以调用其他aclrt运行时接口。
......

// 去初始化
aclrtResetDeviceForce(deviceId);
aclFinalize();
```

若不显式调用aclrtSetDevice接口，可在aclInit接口的json文件中指定默认Device，例如acl.json文件内容如下：

```c
{
    "defaultDevice":{
        "default_device":"0"
    }
}
```

在aclInit接口中启用默认Device功能后，初始化的示例代码如下，不可以直接拷贝编译运行，仅供参考。默认Device配置说明请参见[aclInit接口](../api_ref/02_initialization_and_deinitialization.md#默认device配置示例)。

```c
// 初始化
int32_t deviceId = 0;
// 在acl.json中配置默认Device的ID
const char *aclConfigPath = "acl.json";
aclInit(aclConfigPath);

// 启用默认Device功能后，可以不显式调用aclrtSetDevice直接调用运行时接口
// 接口中会按json配置文件指定的Device，进行隐式aclrtSetDevice
aclrtMalloc(&devPtr, size, 0);

......

// 去初始化
aclrtResetDeviceForce(deviceId);
aclFinalize();
```

除了默认Device功能之外，还可以通过aclInit接口的json文件配置性能数据采集、模型输入/输出数据导出、溢出算子Dump等功能，无需修改代码二进制。相关配置示例及使用说明请参考aclInit接口中的说明。
