# aclError 返回码列表

aclError 返回码列表。

<br>

<br>

<a id="aclError"></a>

## aclError

```c
typedef int aclError;
```

ACL_ERROR_GE开头的返回码，其详细说明请参见《[图引擎API](https://gitcode.com/cann/ge/blob/master/docs/zh/api/graph_engine_api/README.md)》。

返回码定义规则：

- 规则1：开发人员的环境异常或者代码逻辑错误，可以通过优化环境或代码逻辑的方式解决问题，此时返回码定义为1XXXXX。
- 规则2：资源不足（Stream、内存等）、开发人员编程时使用的接口或参数与当前硬件不匹配，可以通过在编程时合理使用资源的方式解决，此时返回码定义为2XXXXX。
- 规则3：业务功能异常，比如队列满、队列空等，此时返回码定义为3XXXXX。
- 规则4：软硬件内部异常，包括软件内部错误、Device执行失败等，此时返回码定义为5XXXXX。
- 规则5：无法识别的错误，当前都映射为500000。

<a id="table1323834101720"></a>
**表 1**  acl返回码列表

| 返回码 | 含义 | 可能原因及解决方法 |
| --- | --- | --- |
| static const int ACL_SUCCESS = 0; | 执行成功。 | - |
| static const int ACL_ERROR_INVALID_EXCEPTION_INFO = -1; | 无效的异常信息。 | 请检查传入的异常信息参数值是否为空指针。 |
| static const int ACL_ERROR_NONE = 0;<br>须知：`ACL_ERROR_NONE`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：ACL_SUCCESS返回码。 | 执行成功。 | - |
| static const int ACL_ERROR_INVALID_PARAM = 100000; | 参数校验失败。 | 请检查接口的入参值是否正确。 |
| static const int ACL_ERROR_UNINITIALIZE = 100001; | 未初始化。 | - 请检查是否已调用aclInit接口进行初始化，请确保已调用aclInit接口，且在其它acl接口之前调用。<br>  - 请检查是否已调用对应功能的初始化接口，例如初始化Dump的aclmdlInitDump接口、初始化Profiling的aclprofInit接口。 |
| static const int ACL_ERROR_REPEAT_INITIALIZE = 100002; | 重复初始化或重复加载。 | 请检查是否调用对应的接口重复初始化或重复加载。 |
| static const int ACL_ERROR_INVALID_FILE = 100003; | 无效的文件。 | 请检查文件是否存在、文件是否能被访问等。 |
| static const int ACL_ERROR_WRITE_FILE = 100004; | 写文件失败。 | 请检查文件路径是否存在、文件是否有写权限等。 |
| static const int ACL_ERROR_INVALID_FILE_SIZE = 100005; | 无效的文件大小。 | 请检查文件大小是否符合接口要求。 |
| static const int ACL_ERROR_PARSE_FILE = 100006; | 解析文件失败。 | 请检查文件内容是否合法。 |
| static const int ACL_ERROR_FILE_MISSING_ATTR = 100007; | 文件缺失参数。 | 请检查文件内容是否完整。 |
| static const int ACL_ERROR_FILE_ATTR_INVALID = 100008; | 文件参数无效。 | 请检查文件中参数值是否正确。 |
| static const int ACL_ERROR_INVALID_DUMP_CONFIG = 100009; | 无效的Dump配置。 | 请检查Dump配置是否正确。 |
| static const int ACL_ERROR_INVALID_PROFILING_CONFIG = 100010; | 无效的Profiling配置。 | 请检查Profiling配置是否正确。 |
| static const int ACL_ERROR_INVALID_MODEL_ID = 100011; | 无效的模型ID。 | 请检查模型ID是否正确、模型是否正确加载。 |
| static const int ACL_ERROR_DESERIALIZE_MODEL = 100012; | 反序列化模型失败。 | 模型可能与当前版本不匹配，请重新构建模型。 |
| static const int ACL_ERROR_PARSE_MODEL = 100013; | 解析模型失败。 | 模型可能与当前版本不匹配，请重新构建模型。 |
| static const int ACL_ERROR_READ_MODEL_FAILURE = 100014; | 读取模型失败。 | 请检查模型文件是否存在、模型文件是否能被访问等。 |
| static const int ACL_ERROR_MODEL_SIZE_INVALID = 100015; | 无效的模型大小。 | 模型文件无效，请重新构建模型。 |
| static const int ACL_ERROR_MODEL_MISSING_ATTR = 100016; | 模型缺少参数。 | 模型可能与当前版本不匹配，请重新构建模型。 |
| static const int ACL_ERROR_MODEL_INPUT_NOT_MATCH = 100017; | 模型的输入不匹配。 | 请检查模型的输入是否正确。 |
| static const int ACL_ERROR_MODEL_OUTPUT_NOT_MATCH = 100018; | 模型的输出不匹配。 | 请检查模型的输出是否正确。 |
| static const int ACL_ERROR_MODEL_NOT_DYNAMIC = 100019; | 非动态模型。 | 请检查当前模型是否支持动态场景，如不支持，请重新构建模型。 |
| static const int ACL_ERROR_OP_TYPE_NOT_MATCH = 100020; | 单算子类型不匹配。 | 请检查算子类型是否正确。 |
| static const int ACL_ERROR_OP_INPUT_NOT_MATCH = 100021; | 单算子的输入不匹配。 | 请检查算子的输入是否正确。 |
| static const int ACL_ERROR_OP_OUTPUT_NOT_MATCH = 100022; | 单算子的输出不匹配。 | 请检查算子的输出是否正确。 |
| static const int ACL_ERROR_OP_ATTR_NOT_MATCH = 100023; | 单算子的属性不匹配。 | 请检查算子的属性是否正确。 |
| static const int ACL_ERROR_OP_NOT_FOUND = 100024; | 单算子未找到。 | 请检查算子类型是否支持。 |
| static const int ACL_ERROR_OP_LOAD_FAILED = 100025; | 单算子加载失败。 | 模型可能与当前版本不匹配，请重新构建单算子模型。 |
| static const int ACL_ERROR_UNSUPPORTED_DATA_TYPE = 100026; | 不支持的数据类型。 | 请检查数据类型是否存在或当前是否支持。 |
| static const int ACL_ERROR_FORMAT_NOT_MATCH = 100027; | Format不匹配。 | 请检查Format是否正确。 |
| static const int ACL_ERROR_BIN_SELECTOR_NOT_REGISTERED = 100028; | 使用二进制选择方式编译算子接口时，算子未注册选择器。 | 请检查是否调用aclopRegisterSelectKernelFunc接口注册算子选择器。 |
| static const int ACL_ERROR_KERNEL_NOT_FOUND = 100029; | 编译算子时，算子Kernel未注册。 | 请检查是否调用aclopCreateKernel接口注册算子Kernel。 |
| static const int ACL_ERROR_BIN_SELECTOR_ALREADY_REGISTERED = 100030; | 使用二进制选择方式编译算子接口时，算子重复注册。 | 请检查是否重复调用aclopRegisterSelectKernelFunc接口注册算子选择器。 |
| static const int ACL_ERROR_KERNEL_ALREADY_REGISTERED = 100031; | 编译算子时，算子Kernel重复注册。 | 请检查是否重复调用aclopCreateKernel接口注册算子Kernel。 |
| static const int ACL_ERROR_INVALID_QUEUE_ID = 100032; | 无效的队列ID。 | 请检查队列ID是否正确。 |
| static const int ACL_ERROR_REPEAT_SUBSCRIBE = 100033; | 重复订阅。 | 请检查针对同一个Stream，是否重复调用aclrtSubscribeReport接口。 |
| static const int ACL_ERROR_STREAM_NOT_SUBSCRIBE = 100034;<br>须知：`ACL_ERROR_STREAM_NOT_SUBSCRIBE`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_STREAM_NO_CB_REG](#table1089051917356)返回码。 | Stream未订阅。 | 请检查是否已调用aclrtSubscribeReport接口。 |
| static const int ACL_ERROR_THREAD_NOT_SUBSCRIBE = 100035;<br>须知：`ACL_ERROR_THREAD_NOT_SUBSCRIBE`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_THREAD_SUBSCRIBE](#table1089051917356)返回码。 | 线程未订阅。 | 请检查是否已调用aclrtSubscribeReport接口。 |
| static const int ACL_ERROR_WAIT_CALLBACK_TIMEOUT = 100036;<br>须知：`ACL_ERROR_WAIT_CALLBACK_TIMEOUT`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_REPORT_TIMEOUT](#table1089051917356)返回码。 | 等待callback超时。 | 请检查是否已调用aclrtLaunchCallback接口下发callback任务；<br>请检查aclrtProcessReport接口中超时时间是否合理；<br>请检查callback任务是否已经处理完成，如果已处理完成，但还调用aclrtProcessReport接口，则需优化代码逻辑。 |
| static const int ACL_ERROR_REPEAT_FINALIZE = 100037; | 重复去初始化。 | 请检查是否重复调用aclFinalize接口或重复调用aclFinalizeReference接口进行去初始化。 |
| static const int ACL_ERROR_NOT_STATIC_AIPP = 100038;<br>须知：`ACL_ERROR_NOT_STATIC_AIPP`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：ACL_ERROR_GE_AIPP_NOT_EXIST返回码。 | 静态AIPP配置信息不存在。 | 调用aclmdlGetFirstAippInfo接口时，请传入正确的index值。 |
| static const int ACL_ERROR_COMPILING_STUB_MODE = 100039; | 运行应用前配置的动态库路径是编译桩的路径，不是正确的动态库路径。 | 请检查动态库路径的配置，确保使用运行模式的动态库。 |
| static const int ACL_ERROR_GROUP_NOT_SET = 100040;<br>须知：`ACL_ERROR_GROUP_NOT_SET`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_GROUP_NOT_SET](#table1089051917356)返回码。 | 未设置Group。 | 请检查是否已调用aclrtSetGroup接口。 |
| static const int ACL_ERROR_GROUP_NOT_CREATE = 100041;<br>须知：`ACL_ERROR_GROUP_NOT_CREATE`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_GROUP_NOT_CREATE](#table1089051917356)返回码。 | 未创建对应的Group。 | 请检查调用接口时设置的Group ID是否在支持的范围内，Group ID的取值范围：[0, (Group数量-1)]，用户可调用aclrtGetGroupCount接口获取Group数量。 |
| static const int ACL_ERROR_PROF_ALREADY_RUN = 100042; | 已存在采集Profiling数据的任务。 | - 请检查代码逻辑，“通过调用AscendCL API方式采集Profiling数据”的配置不能与其它方式的Profiling配置并存，只能保留一种。<br>  - 请检查是否对同一个Device重复下发了多次Profiling配置。 |
| static const int ACL_ERROR_PROF_NOT_RUN = 100043; | 未使用aclprofInit接口先进行Profiling初始化。 | 请检查接口调用顺序。 |
| static const int ACL_ERROR_DUMP_ALREADY_RUN = 100044; | 已存在获取Dump数据的任务。 | 请检查在调用aclmdlInitDump接口、aclmdlSetDump接口、aclmdlFinalizeDump接口配置Dump信息前，是否已调用aclInit接口配置Dump信息，如是，请调整代码逻辑，保留一种方式配置Dump信息即可。 |
| static const int ACL_ERROR_DUMP_NOT_RUN = 100045; | 未使用aclmdlInitDump接口先进行Dump初始化。 | 请检查获取Dump数据的接口调用顺序，参考aclmdlInitDump接口处的说明。 |
| static const int ACL_ERROR_PROF_REPEAT_SUBSCRIBE = 148046; | 重复订阅同一个模型。 | 请检查接口调用顺序。 |
| static const int ACL_ERROR_PROF_API_CONFLICT = 148047; | 采集性能数据的接口调用冲突。 | 两种方式的Profiling性能数据采集接口不能交叉调用，aclprofInit接口和aclprofFinalize接口之间不能调用aclprofModelSubscribe接口、aclprofGet*接口、aclprofModelUnSubscribe接口，aclprofModelSubscribe接口和aclprofModelUnSubscribe接口之间不能调用aclprofInit接口、aclprofStart接口、aclprofStop接口、aclprofFinalize。 |
| static const int ACL_ERROR_INVALID_MAX_OPQUEUE_NUM_CONFIG = 148048; | 无效的算子缓存信息老化配置。 | 请检查算子缓存信息老化配置，参考aclInit处的配置说明及示例。 |
| static const int ACL_ERROR_INVALID_OPP_PATH = 148049; | 没有设置ASCEND_OPP_PATH环境变量，或该环境变量的值设置错误。 | 请检查是否设置ASCEND_OPP_PATH环境变量，且该环境变量的值是否为opp软件包的安装路径。 |
| static const int ACL_ERROR_OP_UNSUPPORTED_DYNAMIC = 148050; | 算子不支持动态Shape。 | - 请检查单算子模型文件中该算子的Shape是否为动态，如果是动态的，需要修改为固定Shape。<br>  - 请检查编译算子时，aclTensorDesc的Shape是否为动态，如果是动态的，需要按照固定Shape重新创建aclTensorDesc。 |
| static const int ACL_ERROR_RELATIVE_RESOURCE_NOT_CLEARED = 148051; | 相关的资源尚未释放。 | 在销毁通道描述信息时，如果相关的通道尚未销毁则返回此错误码。请检查与此通道描述信息相关联的通道是否被销毁。 |
| static const int ACL_ERROR_UNSUPPORTED_JPEG = 148052; | JPEGD功能不支持的输入图片编码格式（例如算术编码、渐进式编码等）。 | 实现JPEGD图片解码功能时，仅支持Huffman编码，压缩前的原图像色彩空间为YUV，像素的各分量比例为4:4:4或4:2:2或4:2:0或4:0:0或4:4:0，不支持算术编码、不支持渐进JPEG格式、不支持JPEG2000格式。 |
| static const int ACL_ERROR_INVALID_BUNDLE_MODEL_ID = 148053; | 无效的模型ID。 | 请检查模型ID是否正确、模型是否正确加载。 |
| static const int ACL_ERROR_BAD_ALLOC = 200000; | 申请内存失败。 | 请检查硬件环境上的内存剩余情况。 |
| static const int ACL_ERROR_API_NOT_SUPPORT = 200001; | 接口不支持。 | 请检查调用的接口当前是否支持。 |
| static const int ACL_ERROR_INVALID_DEVICE = 200002;<br>须知：`ACL_ERROR_INVALID_DEVICE`返回码在CANN 8.5.0版本标记为废弃，将在2026年12月30日之后的版本删除，替换为：[ACL_ERROR_RT_INVALID_DEVICEID](#table1089051917356)返回码。 | 无效的Device。 | 请检查Device是否存在。 |
| static const int ACL_ERROR_MEMORY_ADDRESS_UNALIGNED = 200003; | 内存地址未对齐。 | 请检查内存地址是否符合接口要求。 |
| static const int ACL_ERROR_RESOURCE_NOT_MATCH = 200004; | 资源不匹配。 | 请检查调用接口时，是否传入正确的Stream、Context等资源。 |
| static const int ACL_ERROR_INVALID_RESOURCE_HANDLE = 200005; | 无效的资源句柄。 | 请检查调用接口时，传入的Stream、Context等资源是否已被销毁或占用。 |
| static const int ACL_ERROR_FEATURE_UNSUPPORTED = 200006; | 特性不支持。 | 当前硬件或驱动版本不支持该特性，请升级Ascend HDK驱动版本或更换实现方式。 |
| static const int ACL_ERROR_PROF_MODULES_UNSUPPORTED = 200007; | 下发了不支持的Profiling配置。 | 请参见aclprofCreateConfig中的说明检查Profiling的配置是否正确。 |
| static const int ACL_ERROR_STORAGE_OVER_LIMIT = 300000; | 超出存储上限。 | 请检查硬件环境上的存储剩余情况。 |
| static const int ACL_ERROR_INTERNAL_ERROR = 500000; | 未知内部错误。 | 请检查主机内存是否充足、所使用的模型是否正确、模型是否成功加载等。 |
| static const int ACL_ERROR_FAILURE = 500001; | 内部错误。 | 请检查环境问题，例如软件包安装是否正确、主机内存是否充足等。 |
| static const int ACL_ERROR_GE_FAILURE = 500002; | GE（Graph Engine）模块的错误。 | GE侧任务执行异常，请根据日志中的提示信息进行检查，例如任务参数是否正确、同步是否超时等。 |
| static const int ACL_ERROR_RT_FAILURE = 500003; | Runtime模块的错误。 | Runtime侧任务执行异常，请根据日志中的提示信息进行检查，例如任务参数是否正确、同步是否超时等。 |
| static const int ACL_ERROR_DRV_FAILURE = 500004; | Driver模块的错误。 | Driver侧任务执行异常，请根据日志中的提示信息进行检查，例如检查任务参数是否正确、Driver与固件或CANN版本的配套是否正确。 |
| static const int ACL_ERROR_PROFILING_FAILURE = 500005; | Profiling模块的错误。 | 请检查Profiling组件与当前 CANN 软件包的版本是否一致、安装是否完整。 |

<a id="table1089051917356"></a>
**表 2**  透传RUNTIME的返回码列表

| 返回码 | 含义 | 可能原因及解决方法 |
| --- | --- | --- |
| #define  ACL_RT_SUCCESS  0 | 执行成功。 | - |
| #define  ACL_ERROR_RT_PARAM_INVALID  107000 | 参数校验失败。 | 请检查接口入参是否正确。 |
| #define  ACL_ERROR_RT_INVALID_DEVICEID  107001 | 无效的Device ID。 | 请检查Device ID是否合法。 |
| #define  ACL_ERROR_RT_CONTEXT_NULL  107002 | context为空。 | 请检查是否调用aclrtSetCurrentContext或aclrtSetDevice。 |
| #define  ACL_ERROR_RT_STREAM_CONTEXT  107003 | stream不在当前context内。 | 请检查stream所在的context与当前context是否一致。 |
| #define  ACL_ERROR_RT_MODEL_CONTEXT  107004 | model不在当前context内。 | 请检查加载的模型与当前context是否一致。 |
| #define  ACL_ERROR_RT_STREAM_MODEL  107005 | stream不在当前model内。 | 请检查stream是否绑定过该模型。 |
| #define  ACL_ERROR_RT_EVENT_TIMESTAMP_INVALID  107006 | event时间戳无效。 | 请检查event是否创建。 |
| #define  ACL_ERROR_RT_EVENT_TIMESTAMP_REVERSAL  107007 | event时间戳反转。 | 请检查event是否创建。 |
| #define  ACL_ERROR_RT_ADDR_UNALIGNED  107008 | 内存地址未对齐。 | 请检查所申请的内存地址是否对齐。 |
| #define  ACL_ERROR_RT_FILE_OPEN  107009 | 打开文件失败。 | 请检查文件是否存在。 |
| #define  ACL_ERROR_RT_FILE_WRITE  107010 | 写文件失败。 | 请检查文件是否存在或者是否具备写权限。 |
| #define  ACL_ERROR_RT_STREAM_SUBSCRIBE  107011 | stream未订阅或重复订阅。 | 请检查当前stream是否订阅或重复订阅。 |
| #define  ACL_ERROR_RT_THREAD_SUBSCRIBE  107012 | 线程未订阅或重复订阅。 | 请检查当前线程是否订阅或重复订阅。 |
| #define  ACL_ERROR_RT_GROUP_NOT_SET  107013 | 未设置Group。 | 请检查是否已调用aclrtSetGroup接口。 |
| #define  ACL_ERROR_RT_GROUP_NOT_CREATE  107014 | 未创建对应的Group。 | 请检查调用接口时设置的Group ID是否在支持的范围内，Group ID的取值范围：[0, (Group数量-1)]，用户可调用aclrtGetGroupCount接口获取Group数量。 |
| #define  ACL_ERROR_RT_STREAM_NO_CB_REG  107015 | 该callback对应的stream未注册到线程。 | 请检查stream是否已经注册到线程，检查是否调用aclrtSubscribeReport接口。 |
| #define  ACL_ERROR_RT_INVALID_MEMORY_TYPE  107016 | 无效的内存类型。 | 请检查内存类型是否合法。 |
| #define  ACL_ERROR_RT_INVALID_HANDLE  107017 | 无效的资源句柄。 | 检查对应输入和使用的参数是否正确. |
| #define  ACL_ERROR_RT_INVALID_MALLOC_TYPE  107018 | 申请使用的内存类型不正确。 | 检查对应输入和使用的内存类型是否正确。 |
| #define  ACL_ERROR_RT_WAIT_TIMEOUT  107019 | 等待超时。 | 请尝试重新执行下发任务的接口。 |
| #define  ACL_ERROR_RT_TASK_TIMEOUT  107020 | 执行任务超时。 | 请排查业务编排是否合理或者设置合理的超时时间。 |
| #define  ACL_ERROR_RT_SYSPARAMOPT_NOT_SET  107021 | 获取当前Context中的系统参数值失败。 | 未设置当前Context中的系统参数值，请参见aclrtCtxSetSysParamOpt。 |
| #define  ACL_ERROR_RT_DEVICE_TASK_ABORT  107022 | Device上的任务丢弃操作与其它操作冲突。 | 该错误码是由于调用aclrtDeviceTaskAbort接口停止Device上的任务与其它接口操作冲突，用户需排查代码逻辑，等待aclrtDeviceTaskAbort接口执行完成后，才执行其它操作。 |
| #define  ACL_ERROR_RT_STREAM_ABORT  107023 | 正在清除Stream上的任务。 | 正在清除指定Stream上的任务，不支持同步等待该Stream上的任务执行。 |
| #define  ACL_ERROR_RT_CAPTURE_DEPENDENCY  107024 | 基于捕获方式构建模型运行实例时，event wait任务没有对应的event record任务。 | 调用aclrtRecordEvent接口增加event record任务。 |
| #define  ACL_ERROR_RT_STREAM_UNJOINED  107025 | 跨流捕获场景下，子流的最后一个任务不是event record任务，或者子流的最后一个event record任务没有对应的event wait任务，或者子流没有返回到主流。 | - 子流的最后一个任务不是event record任务。在报错的子流最后下发一个event record任务（调用aclrtRecordEvent接口）。<br>  - 子流的最后一个event record任务没有对应的event wait任务。在非报错的Stream上下发一个event wait任务（调用aclrtStreamWaitEvent接口）。<br>  - 子流没有返回到主流。通过合理下发event record和event wait任务，使子流返回到主流。 |
| #define  ACL_ERROR_RT_MODEL_CAPTURED  107026 | 模型已经处于捕获状态。 | 先调用aclmdlRICaptureEnd接口结束捕获，再执行对应的操作。 |
| #define  ACL_ERROR_RT_STREAM_CAPTURED  107027 | Stream已经处于捕获状态。 | 先调用aclmdlRICaptureEnd接口结束捕获，再执行对应的操作。 |
| #define  ACL_ERROR_RT_EVENT_CAPTURED  107028 | Event已经处于捕获状态。 | 先调用aclmdlRICaptureEnd接口结束捕获，再执行对应的操作。 |
| #define  ACL_ERROR_RT_STREAM_NOT_CAPTURED  107029 | Stream不在捕获状态。 | 请检查是否已调用aclmdlRICaptureBegin开始捕获Stream上下发的任务。 |
| #define  ACL_ERROR_RT_CAPTURE_MODE_NOT_SUPPORT  107030 | 当前的捕获模式不支持该操作。 | 不同捕获模式支持的操作范围不同，请参见aclmdlRICaptureThreadExchangeMode接口中的说明，并切换到正确的捕获模式。 |
| #define  ACL_ERROR_RT_STREAM_CAPTURE_IMPLICIT  107031 | 捕获场景下不允许使用默认Stream。 | 请尝试使用其他Stream替代默认Stream。 |
| #define  ACL_ERROR_STREAM_CAPTURE_CONFLICT  107032 | Event与Stream所在的模型运行实例不一致。 | 请检查同时在调用aclmdlRICaptureBegin操作的多个Stream是否通过Event建立关联关系。 |
| #define  ACL_ERROR_STREAM_TASK_GROUP_STATUS  107033 | 任务组状态异常。 | 造成该错误的原因可能如下，请排查。<br><br>  - 调用aclmdlRICaptureTaskGrpBegin对同一Stream重复开启任务组记录；<br>  - 调用aclmdlRICaptureTaskUpdateBegin对同一任务组同时进行更新；<br>  - aclmdlRICaptureTaskGrpBegin未与aclmdlRICaptureTaskGrpEnd配对使用；<br>  - aclmdlRICaptureTaskUpdateBegin未与aclmdlRICaptureTaskUpdateEnd配对使用；<br>  - 使用同一Stream同时进行记录和更新任务组操作。 |
| #define  ACL_ERROR_STREAM_TASK_GROUP_INTR  107034 | 任务组记录过程中断。 | 该错误的原因是记录任务组时将任务提交到了未开启任务组记录的捕获流上。<br>建议先调用aclmdlRICaptureTaskGrpBegin接口开启任务组记录，再提交任务。 |
| #define  ACL_ERROR_RT_STREAM_CAPTURE_UNMATCHED  107036 | 捕获过程中发现不匹配的操作，没有调用aclmdlRICaptureBegin接口开始捕获Stream上的任务。 | 请检查代码逻辑，先调用aclmdlRICaptureBegin接口开始捕获Stream上的任务，再调用aclmdlRICaptureEnd接口结束捕获。 |
| #define  ACL_ERROR_RT_MODEL_RUNNING  107037 | 当前模型正在执行，不能销毁。 | 请检查代码逻辑，在模型执行完成后，再销毁模型。 |
| #define  ACL_ERROR_RT_STREAM_CAPTURE_WRONG_THREAD  107038 | aclmdlRICaptureEnd与aclmdlRICaptureBegin不在同一个线程中。 | 在aclmdlRICaptureBegin接口中，如果将mode设置为非ACL_MODEL_RI_CAPTURE_MODE_RELAXED的值，则aclmdlRICaptureEnd接口和aclmdlRICaptureBegin接口必须位于同一线程中。 |
| #define  ACL_ERROR_RT_INSUFFICIENT_INPUT_ARRAY  107039 | 数组空间不足，数组大小小于实际所需数组大小。 | 调整输入的数组大小。 |
| #define  ACL_ERROR_RT_MODEL_UPDATE_FAILED  107040 | 模型未完全捕获、模型正在执行中，或参数更新失败导致模型更新失败。 | 确保模型已成功捕获、执行完成或参数更新成功。 |
| #define  ACL_ERROR_RT_CAPTURE_MODE_BLOCK_ASYNC  107041 | 当前的捕获模式不支持异步转同步操作。 | 不同捕获模式支持的操作范围不同，请参见aclmdlRICaptureThreadExchangeMode接口中的说明，并切换到正确的捕获模式。 |
| #define  ACL_ERROR_RT_SYMBOL_NOT_FOUND  107042 | 符号未找到。 | 请检查全局变量名称是否与算子二进制中的全局变量名称一致。 |
| #define  ACL_ERROR_RT_INVALID_SYMBOL  107043 | 无效的符号。 | 请检查变量名是否在Device代码中声明 |
| #define  ACL_ERROR_RT_INVALID_DEVICE_FUNCTION  107044 | 无效的核函数符号。 | 请检查核函数是否在Device代码中声明。 |
| #define  ACL_ERROR_RT_SUB_ACLGRAPH_IS_CAPTURING  107045 | 结束当前Stream捕获时，关联的子图仍处于捕获状态。 | 先调用aclmdlRICaptureEnd接口结束子图捕获，再执行对应的操作。 |
| #define  ACL_ERROR_RT_STREAM_STOPPED  107046 | Stream处于停止状态。 | 请在同步或销毁前调用[aclrtStreamAbort](06_stream_management.md#aclrtStreamAbort)清理任务并恢复Stream；满足[aclrtDeviceTaskAbort](13_exception_handling.md#aclrtDeviceTaskAbort)接口使用约束时，也可进行设备级清理恢复。 |
| #define ACL_ERROR_RT_FEATURE_NOT_SUPPORT 207000 | 特性不支持。 | 当前硬件或驱动版本不支持该特性，请升级Ascend HDK驱动版本或更换实现方式。 |
| #define ACL_ERROR_RT_MEMORY_ALLOCATION 207001 | 内存申请失败。 | 请检查硬件环境上的存储剩余情况。 |
| #define ACL_ERROR_RT_MEMORY_FREE 207002 | 内存释放失败。 | 请检查是否存在重复释放、释放了非aclrtMalloc 系列接口申请的地址、或指针被改写的情况。 |
| #define  ACL_ERROR_RT_AICORE_OVER_FLOW  207003 | AI Core算子运算溢出。 | 请检查对应的AI Core算子运算是否有溢出，可以根据dump数据找到对应溢出的算子，再定位具体的算子问题。 |
| #define  ACL_ERROR_RT_NO_DEVICE  207004 | Device不可用。 | 请检查Device是否正常运行。 |
| #define  ACL_ERROR_RT_RESOURCE_ALLOC_FAIL  207005 | 资源申请失败。 | 请检查Stream等资源的使用情况，及时释放不用的资源。 |
| #define  ACL_ERROR_RT_NO_PERMISSION  207006 | 没有操作权限。 | 请检查运行应用的用户权限是否正确。 |
| #define  ACL_ERROR_RT_NO_EVENT_RESOURCE  207007 | Event资源不足。 | 请参考aclrtCreateEvent接口处的说明检查Event数量是否符合要求。 |
| #define  ACL_ERROR_RT_NO_STREAM_RESOURCE  207008 | Stream资源不足。 | 请参考aclrtCreateStream接口处的说明检查Stream数量是否符合要求。 |
| #define  ACL_ERROR_RT_NO_NOTIFY_RESOURCE  207009 | 系统内部Notify资源不足。 | 媒体数据处理的并发任务太多或模型推理时消耗资源太多，建议尝试减少并发任务或卸载部分模型。 |
| #define  ACL_ERROR_RT_NO_MODEL_RESOURCE  207010 | 模型资源不足。 | 建议卸载部分模型。 |
| #define  ACL_ERROR_RT_NO_CDQ_RESOURCE  207011 | Runtime内部资源不足。 | 队列资源已达到上限。请销毁不再使用的队列后再创建新队列，或减少并发使用的队列数量。 |
| #define  ACL_ERROR_RT_OVER_LIMIT  207012 | 队列数目超出上限。 | 请销毁不需要的队列之后再创建新的队列。 |
| #define  ACL_ERROR_RT_QUEUE_EMPTY  207013 | 队列为空。 | 不能从空队列中获取数据，请先向队列中添加数据，再获取。 |
| #define  ACL_ERROR_RT_QUEUE_FULL  207014 | 队列已满。 | 不能向已满的队列中添加数据，请先从队列中获取数据，再添加。 |
| #define  ACL_ERROR_RT_REPEATED_INIT  207015 | 队列重复初始化。 | 建议初始化一次队列即可，不要重复初始化。 |
| #define ACL_ERROR_RT_AIVEC_OVER_FLOW 207016 | AI Vector算子运算溢出。 | 请根据日志定位溢出算子，检查输入值和中间结果是否超出计算类型的表示范围，必要时调整输入值或计算类型。 |
| #define ACL_ERROR_RT_OVER_FLOW 207017 | AI CPU或SDMA任务执行时发生溢出。 | 对于AI CPU任务，请检查并修正异常输入。若SDMA任务对数据求和，请检查累加后的结果是否超出数据类型的表示范围。 |
| #define ACL_ERROR_RT_DEVICE_OOM 207018 | Device侧内存耗尽。 | 排查Device上的内存使用情况，并根据Device上的内存规格合理规划内存的使用。 |
| #define ACL_ERROR_RT_FEATURE_NOT_SUPPORT_UPDATE_OP 207019 | 当前驱动版本不支持更新该算子。 | 请检查驱动版本，并获取匹配的驱动版本，并参考相应版本的文档进行安装、升级。 |
| #define ACL_ERROR_RT_TIMEOUT 207020 | Driver执行超时。 | 若导入跨设备队列超时，请在对端成功导出队列后重试。若附加队列超时，请确认本端已成功导入该队列。 |
| #define  ACL_ERROR_RT_LINK_TYPE_NOT_SUPPORTED  207021 | 指定的连接类型不支持。 | 排查使用的连接类型硬件是否支持。 |
| #define ACL_ERROR_RT_INTERNAL_ERROR 507000 | Runtime模块内部错误。 | 请检查驱动与Device是否正常、运行用户是否有Device访问权限。 |
| #define ACL_ERROR_RT_TS_ERROR 507001 | Device上的task scheduler模块内部错误。 | Device内部资源不足，请减少并发任务或降低模型规模。 |
| #define ACL_ERROR_RT_STREAM_TASK_FULL 507002 | Stream上的任务数量满。 | 请先调用同步等待接口（例如aclrtSynchronizeStream）等待已下发任务执行完成后，再下发新任务；也可以将任务拆分到多个 Stream上。 |
| #define ACL_ERROR_RT_STREAM_TASK_EMPTY 507003 | Stream上的任务数量为空。 | 请检查是否在下发任务前就对Stream执行了同步、查询类操作。 |
| #define ACL_ERROR_RT_STREAM_NOT_COMPLETE 507004 | Stream上的任务未全部执行完成。 | Stream上还有未执行完成的任务，这属于状态通知，不是故障。请等待任务执行完成后再进行操作。 |
| #define ACL_ERROR_RT_END_OF_SEQUENCE 507005 | AI CPU上的任务执行完成。 | AI CPU上的任务序列已执行结束（模型执行到结束标记，或数据队列已结束），属于正常的状态通知。 |
| #define ACL_ERROR_RT_EVENT_NOT_COMPLETE 507006 | Event未完成。 | 请先调用Event同步操作（例如aclrtSynchronizeEvent）等待Event完成，然后再操作Event。 |
| #define ACL_ERROR_RT_CONTEXT_RELEASE_ERROR 507007 | Context释放失败。 | 请检查销毁Context前，该Context下的Stream、Event、Notify、模型等资源是否已全部销毁。 |
| #define ACL_ERROR_RT_SOC_VERSION 507008 | 获取soc version失败。 | 请检查Device是否正常运行、运行应用程序的用户权限是否正确。 |
| #define ACL_ERROR_RT_TASK_TYPE_NOT_SUPPORT 507009 | 不支持的任务类型。 | 请确认应用程序中指定的硬件版本与实际运行的硬件版本是否一致。 |
| #define ACL_ERROR_RT_LOST_HEARTBEAT 507010 | task scheduler丢失心跳。 | 请检查Device是否正常运行、驱动与固件版本是否配套、Host与Device之间的物理连接是否正常，必要时重启Device或主机后重试。 |
| #define ACL_ERROR_RT_MODEL_EXECUTE 507011 | 模型执行失败。 | 请根据日志检查执行超时或异常的算子。 |
| #define  ACL_ERROR_RT_REPORT_TIMEOUT  507012 | 获取task scheduler的消息失败。 | 排查接口的超时时间设置是否过短，适当增长超时时间。如果增长超时时间后，依然有超时报错，再排查日志。 |
| #define ACL_ERROR_RT_SYS_DMA 507013 | system dma（Direct Memory Access）硬件执行错误。 | 请检查参与数据搬运的Host侧、Device侧内存地址是否有效，拷贝长度是否正确，地址是否满足对齐要求。 |
| #define ACL_ERROR_RT_AICORE_TIMEOUT 507014 | AI Core执行超时。 | 请根据日志检查异常算子的输入Shape是否过大，或算子逻辑是否过于复杂，从而导致执行时间过长。 |
| #define ACL_ERROR_RT_AICORE_EXCEPTION 507015 | AI Core执行异常。 | 请根据日志检查出错算子的输入Shape、数据类型、取值是否符合算子约束。 |
| #define ACL_ERROR_RT_AICORE_TRAP_EXCEPTION 507016 | AI Core trap执行异常。 | 请根据日志检查出错算子的输入与实现。 |
| #define ACL_ERROR_RT_AICPU_TIMEOUT 507017 | AI CPU执行超时。 | 请检查以下情况：<br>请适当调大算子执行的超时时间。<br>请检查算子的输入/输出Shape是否过大导致执行缓慢，可以减小Shape。<br>如果日志提示Device内存不足（OOM），请释放不使用的内存。 |
| #define ACL_ERROR_RT_AICPU_EXCEPTION 507018 | AI CPU执行异常。 | 请根据日志检查出错算子的输入与实现。 |
| #define ACL_ERROR_RT_AICPU_DATADUMP_RSP_ERR 507019 | AI CPU执行数据Dump后未给task scheduler返回响应。 | 请先关闭Dump功能重试，确认问题是否与Dump相关。 |
| #define ACL_ERROR_RT_AICPU_MODEL_RSP_ERR 507020 | AI CPU执行模型后未给task scheduler返回响应。 | 请检查Device是否正常运行。 |
| #define ACL_ERROR_RT_PROFILING_ERROR 507021 | Profiling功能执行异常。 | 请检查是否有其它进程正在采集Profiling数据，停止后再重试。 |
| #define ACL_ERROR_RT_IPC_ERROR 507022 | 进程间通信异常。 | 请检查对端进程是否仍在运行，以及进程间通信相关的接口（例如如aclrtIpcMemGetExportKey/aclrtIpcMemImportByKey）是否成对、正确地调用。 |
| #define ACL_ERROR_RT_MODEL_ABORT_NORMAL 507023 | 模型退出。 | <br>在调用aclmdlRIAbort、aclrtDeviceTaskAbort 等中止接口后（或模型已被中止时），再对相应的Stream做同步，会返回本返回码，属于正常的状态通知。请检查代码逻辑：模型中止后不需要再对该Stream做同步，或将本返回码按预期处理。 |
| #define ACL_ERROR_RT_KERNEL_UNREGISTERING 507024 | 算子正在去注册。 | 请检查是否存在多个线程并发操作：一个线程正在注销Kernel，另一个线程仍在查询或下发该Kernel。请确保不再引用该Kernel之后，再去注册。 |
| #define ACL_ERROR_RT_RINGBUFFER_NOT_INIT 507025 | ringbuffer（环形缓冲区）功能未初始化。 | 请检查是否在ringbuffer初始化完成之前，就调用了读写接口。 |
| #define ACL_ERROR_RT_RINGBUFFER_NO_DATA 507026 | ringbuffer（环形缓冲区）没有数据。 | 请确认生产端已经向ringbuffer写入数据后，再从消费端读取。 |
| #define ACL_ERROR_RT_KERNEL_LOOKUP 507027 | Runtime内部的Kernel未注册。 | 请检查以下情况：<br>请确认已先加载算子二进制，并已注册 Kernel。<br>请确认注册时使用的函数名称与下发时使用的一致。<br>按tilingKey查找时，请确认该tilingKey在算子二进制中存在。 |
| #define ACL_ERROR_RT_KERNEL_DUPLICATE 507028 | 重复注册Runtime内部的Kernel。 | 请检查是否对同一个函数重复调用了注册接口，或算子二进制文件中是否存在重名的Kernel。 |
| #define ACL_ERROR_RT_DEBUG_REGISTER_FAIL 507029 | debug功能注册失败。 | 请检查是否已有其它调试进程注册了该Device的debug功能（同一时间只允许一个进程注册）。 |
| #define ACL_ERROR_RT_DEBUG_UNREGISTER_FAIL 507030 | debug功能去注册失败。 | 请检查是否没有注册就调用了去注册接口，注册与去注册是否成对调用。 |
| #define ACL_ERROR_RT_LABEL_CONTEXT 507031 | 标签不在当前Context内。 | 请检查创建标签（aclrtCreateLabel）与使用标签（aclrtSetLabel 等）的接口是否在同一个Context下调用，并确认当前Context（aclrtSetCurrentContext）设置正确。 |
| #define ACL_ERROR_RT_PROGRAM_USE_OUT 507032 | 注册的program数量超过限制。 | 请检查以下情况：<br>简化模型，或降低动态Batch档次。<br>模型较大时，建议一个进程只打开一个Device。<br>避免同一算子在不同模型中反复注册。<br>确保注册的算子数不超过最大规格。 |
| #define ACL_ERROR_RT_DEV_SETUP_ERROR 507033 | Device启动失败。 | 请检查以下情况：<br>检查Device是否正常运行。<br>检查驱动、固件与CANN版本是否配套。<br>确认没有其他进程并发复位该Device。 |
| #define ACL_ERROR_RT_VECTOR_CORE_TIMEOUT 507034 | vector core执行超时。 | 请根据日志检查异常算子的输入Shape是否过大，或算子逻辑是否过于复杂，从而导致执行时间过长。 |
| #define ACL_ERROR_RT_VECTOR_CORE_EXCEPTION 507035 | vector core执行异常。 | 请根据日志检查出错算子的输入Shape、数据类型、取值是否符合算子约束。 |
| #define ACL_ERROR_RT_VECTOR_CORE_TRAP_EXCEPTION 507036 | vector core trap执行异常。 | 请根据日志检查出错算子的输入与实现。 |
| #define ACL_ERROR_RT_CDQ_BATCH_ABNORMAL 507037 | Runtime内部资源申请异常。 | 请尝试减少并发任务、队列的数量后重试。 |
| #define ACL_ERROR_RT_DIE_MODE_CHANGE_ERROR 507038 | die模式修改异常，不能修改die模式。 | die模式设置后不能再变更，请检查是否对同一进程重复设置了不同的die模式；如需使用另一种die模式，请在新进程中重新设置。 |
| #define ACL_ERROR_RT_DIE_SET_ERROR 507039 | 单die模式不能指定die。 | 请检查调用接口时是否传入了die id；单die模式下不应指定die id。 |
| #define ACL_ERROR_RT_INVALID_DIEID 507040 | 指定die id错误。 | 请确认die id的取值在有效范围内（从0开始，小于设备上的die数量）。 |
| #define ACL_ERROR_RT_DIE_MODE_NOT_SET 507041 | die模式没有设置。 | 请先设置die模式，再执行需要指定die的操作。 |
| #define ACL_ERROR_RT_AICORE_TRAP_READ_OVERFLOW 507042 | AI Core trap读越界异常。 | 请根据日志检查算子的输入输出地址与大小。 |
| #define ACL_ERROR_RT_AICORE_TRAP_WRITE_OVERFLOW 507043 | AI Core trap写越界异常。 | 请根据日志检查算子的输出地址与大小。 |
| #define ACL_ERROR_RT_VECTOR_CORE_TRAP_READ_OVERFLOW 507044 | Vector Core trap读越界异常。 | 请根据日志检查算子的输入输出地址与大小。 |
| #define ACL_ERROR_RT_VECTOR_CORE_TRAP_WRITE_OVERFLOW 507045 | Vector Core trap写越界异常。 | 请根据日志检查算子的输出地址与大小。 |
| #define ACL_ERROR_RT_STREAM_SYNC_TIMEOUT 507046 | 在指定的超时等待事件中，指定的Stream中所有任务还没有执行完成。 | 请检查以下情况：<br>如果任务本身耗时较长，请调大超时时间（例如aclrtSynchronizeStreamWithTimeout）。<br>如果是算子任务耗时过长，请根据日志检查异常算子的输入Shape是否过大，或算子逻辑是否过于复杂，从而导致执行时间过长。 |
| #define ACL_ERROR_RT_EVENT_SYNC_TIMEOUT 507047 | 在指定的Event同步等待中，超过指定时间，该Event还没有执行完。 | 请检查以下情况：<br>检查最后一次Event Record之前提交的任务是否存在执行错误或未完成的依赖。<br>可以通过aclrtSynchronizeEventWithTimeout延长等待时间。<br>对于进程间通信的Event，请确认对端进程及其Device是否仍在运行。 |
| #define ACL_ERROR_RT_FFTS_PLUS_TIMEOUT 507048 | 内部任务执行超时。 | 请根据日志检查超时的任务，如果任务本身耗时较长，可以调大超时时间。 |
| #define ACL_ERROR_RT_FFTS_PLUS_EXCEPTION 507049 | 内部任务执行异常。 | 请根据日志排查出错的任务信息。 |
| #define ACL_ERROR_RT_FFTS_PLUS_TRAP_EXCEPTION 507050 | 内部任务trap异常。 | 请根据日志排查出错的任务信息。 |
| #define ACL_ERROR_RT_SEND_MSG 507051 | 数据入队过程中消息发送失败。 | 请检查Device是否正常运行、驱动与固件版本是否配套、Host与Device之间的物理连接是否正常，必要时重启Device或主机后重试。 |
| #define ACL_ERROR_RT_COPY_DATA 507052 | 数据入队过程中内存拷贝失败。 | 请检查参与拷贝的Host内存地址是否有效、长度是否正确（例如传入了非法指针，或内存已经被释放）。 |
| #define ACL_ERROR_RT_DEVICE_MEM_ERROR 507053 | 出现内存UCE（Uncorrectable error，指系统硬件不能直接处理恢复内存错误）的错误虚拟地址。 | 请参见aclrtGetMemUceInfo接口中的说明获取并修复内存UCE的错误虚拟地址。 |
| #define ACL_ERROR_RT_HBM_MULTI_BIT_ECC_ERROR 507054 | HBM多比特ECC故障。 | 请参见《[故障处理](https://gitcode.com/cann/docs/blob/master/docs/zh/troubleshooting/00_troubleshooting.md)》中“HBM比特ECC故障”章节处理。如果故障影响业务或反复出现，可尝试下电重启。 |
| #define ACL_ERROR_RT_SUSPECT_DEVICE_MEM_ERROR 507055 | 多进程、多Device场景下，可能出现内存UCE错误。 | 由于当前Device访问的对端Device内存发生故障，用户需排查对端Device进程的错误信息。 |
| #define ACL_ERROR_RT_LINK_ERROR 507056 | 多Device场景下，两个Device之间的通信断链。 | 建议重试，若依然报错，则需检查两个Device之间的通信链路。 |
| #define ACL_ERROR_RT_SUSPECT_REMOTE_ERROR 507057 | 多进程、多Device场景下，对端Device内存可能出现故障，或者当前Device内存访问越界。 | 用户需排查对端Device进程的错误信息或当前Device的内存访问情况。 |
| #define ACL_ERROR_RT_DRV_INTERNAL_ERROR 507899 | Driver模块内部错误。 | 请检查以下情况：<br>驱动、固件版本与CANN版本是否配套。<br>运行应用程序的用户是否有Device访问权限。<br>内核态日志（dmesg）中是否有驱动报错。 |
| #define ACL_ERROR_RT_AICPU_INTERNAL_ERROR 507900 | AI CPU模块内部错误。 | 请根据日志排查出错的任务信息。 |
| #define ACL_ERROR_RT_SOCKET_CLOSE 507901 | 内部HDC（Host Device Communication）会话连接断开。 | 请检查Device是否正常运行， Device恢复后，需要重新创建Context并重新加载模型。 |
| #define ACL_ERROR_RT_AICPU_INFO_LOAD_RSP_ERR 507902 | AI CPU调度处理失败。 | 请检查驱动、固件版本是否与CANN版本配套。 |
| #define ACL_ERROR_RT_STREAM_CAPTURE_INVALIDATED 507903 | 模型捕获异常。 | 请查看日志中该错误之前的报错（捕获过程中存在不允许的操作，或底层接口调用失败），修正后调用aclmdlRICaptureEnd结束本次捕获，再重新开始捕获。 |
| #define ACL_ERROR_RT_COMM_OP_RETRY_FAIL 507904 | 通信算子重执行失败 | 检查节点之间的网络配置和通信链路是否正常，对端节点是否异常 |
| #define ACL_ERROR_SNAPSHOT_LOCK_TIMEOUT 507905 | 调用aclrtSnapShotProcessLock接口超时。 | 请检查进程是否处于可加锁的状态（通过aclrtSnapshotProcessGetState查询），以及是否有其他快照操作尚未完成，可以稍后重试。 |
| #define ACL_ERROR_SNAPSHOT_LOCK_FAILED 507906 | 锁定当前进程失败。 | 请确认调用aclrtSnapShotProcessLock时进程处于正常运行状态，并且没有并发调用快照接口。 |
| #define ACL_ERROR_SNAPSHOT_UNLOCK_FAILED 507907 | 解锁当前进程失败。 | 请确认调用aclrtSnapShotProcessUnlock之前，进程已经处于加锁或已备份的状态。 |
| #define ACL_ERROR_SNAPSHOT_BACKUP_FAILED 507908 | 备份快照进程失败。 | 请确认已经先调用aclrtSnapShotProcessLock成功加锁，再调用aclrtSnapShotProcessBackup。 |
| #define ACL_ERROR_SNAPSHOT_RESTORE_FAILED 507909 | 恢复快照进程失败。 | 请确认已经成功完成备份（通过aclrtSnapshotProcessGetState查询），再调用aclrtSnapShotProcessRestore。 |
| #define ACL_ERROR_HOST_MEMORY_ALREADY_REGISTERED 507910 | Host内存已经被注册。 | 请确认该地址范围是否已注册且尚未注销；如需重新注册，请先调用aclrtHostUnregister注销。 |
| #define ACL_ERROR_HOST_MEMORY_NOT_REGISTERED 507911 | 待取消注册的Host内存未曾注册。 | 请确认传入aclrtHostUnregister的地址与调用aclrtHostRegister注册时的地址一致，并且没有重复注销。 |
| #define ACL_ERROR_SNAPSHOT_CALLBACK_FAILED 507912 | 快照某个阶段，执行回调函数失败。 | 回调函数由用户注册，请检查回调函数的实现是否能正常执行并返回成功。 |
| #define ACL_ERROR_SNAPSHOT_REGISTER_CALLBACK_FAILED<br>507913 | 注册回调函数失败。 | 同一条快照阶段不允许重复注册同一个回调函数，请检查是否对同一个阶段重复调用了aclrtSnapShotCallbackRegister。 |
| #define ACL_ERROR_RT_L3_PORT_ERROR 507914 | L3端口错误。 | 请检查Device之间的互联链路是否正常、对端Device是否在线。 |
| #define ACL_ERROR_RT_CCU_TIMEOUT 507915 | CCU（Collective Communication Unit，集合通信处理器）执行超时。 | 请检查参与集合通信的对端进程是否已启动并完成初始化、节点之间的网络是否正常、各参与方的通信操作是否匹配（是否有进程没有参与本次集合通信）。 |
| #define ACL_ERROR_RT_CCU_EXCEPTION 507916 | CCU（Collective Communication Unit，集合通信处理器）执行异常。 | 请在日志中检索ccu exception相关信息，检查集合通信算子的参数是否正确、对端进程是否异常退出。 |
| #define  ACL_ERROR_UB_MEMORY_ALREADY_REGISTERED  507917 | UB（Unified Bus）内存已经被注册。 | 请检查内存是否被重复注册。 |
