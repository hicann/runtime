# 22. 错误上报接口

本章节描述错误上报接口，用于注册和上报各类预定义与自定义的错误信息。

- [使用须知](#使用须知)
- [`int32_t ReportInnerErrMsg(const char_t *file_name, const char_t *func, uint32_t line, const char *error_code, const char_t *format, ...)`](#ReportInnerErrMsg)：用于上报CANN预定义好的内部错误信息，同时也会上报调用处的一些信息，如文件名、函数名以及行号。
- [`int32_t ReportPredefinedErrMsg(const char *error_code, ...)`](#ReportPredefinedErrMsg)：用于上报CANN预定义好的用户类错误信息。
- [`int32_t ReportUserDefinedErrMsg(const char *error_code, const char *format, ...)`](#ReportUserDefinedErrMsg)：用于开发者上报自定义错误码，推荐使用U码段，比如EU0001。
- [`int32_t RegisterFormatErrorMessage(const char *error_msg, size_t error_msg_len)`](#RegisterFormatErrorMessage)：按照规定的json格式，调用本接口给CANN注册预定义的错误码信息后，再调用ReportPredefinedErrMsg接口上报错误码。

<a id="使用须知"></a>

## 使用须知

该部分接口仅在定制开发CANN组件及自定义算子开发场景下使用。本文介绍这部分接口的功能、参数等，仅为了便于您了解这部分接口在CANN开放代码中的作用，进而更好地使用或修改CANN开放代码。

错误上报接口头文件和库文件路径：

- include的头文件所在路径（该头文件中的接口，其命名空间为ge）：${INSTALL_DIR}/include/base/err_msg.h
- 依赖的库文件所在路径：${INSTALL_DIR}/lib64/liberror_manager.so

${INSTALL_DIR}请替换为CANN软件安装后文件存储路径。以root用户安装为例，安装后文件默认存储路径为：/usr/local/Ascend/cann。

<br>
<br>
<br>

<a class="method_anchor" id="ReportInnerErrMsg"></a>

## ReportInnerErrMsg

```text
int32_t ReportInnerErrMsg(const char_t *file_name, const char_t *func, uint32_t line, const char *error_code, const char_t *format, ...)
```

### 产品支持情况

<!-- npu="960" id5005 -->
- Ascend 960DT系列产品：支持
<!-- end id5005 -->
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
<!-- npu="IPV350" id7 -->
- IPV350：不支持
<!-- end id7 -->
<!-- npu="5162A" id5001 -->
- Hisilicon5162A：不支持
<!-- end id5001 -->
<!-- @ref: runtime/res/docs/zh/api_ref/22_error_reporting_APIs_res.md#id1 -->

### 函数功能

用于上报CANN预定义好的内部错误信息，同时也会上报调用处的一些信息，如文件名、函数名以及行号。

当使用该接口时，如果用户提供的格式化字符串长度超过1024（包括末尾的\0），接口将返回错误码-1，表示失败。例如，如果格式化字符串为“Error:%s”，且传入的字符串长度为1000，加上“Error:”和末尾的“\0”，总长度为1007，接口调用成功。然而，如果传入的字符串长度为1020，加上“Error:”和末尾的“\0”，总长度变为1027，超过1024，接口调用失败。

针对该接口，还提供了封装该接口的宏REPORT_INNER_ERR_MSG，宏定义如下：

```text
#define REPORT_INNER_ERR_MSG(error_code, format, ...) \
    (void)ge::ReportInnerErrMsg(__FILE__, __FUNCTION__, __LINE__, (error_code), (format), ##__VA_ARGS__)
```

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | --- | --- |
| file_name | 输入 | 文件名，表示用户在哪个文件中调用ReportInnerErrMsg接口，固定配置为\_\_FILE\_\_。 |
| func | 输入 | 函数名，表示用户在哪个函数中调用ReportInnerErrMsg接口，固定配置为\_\_FUNCTION\_\_。 |
| line | 输入 | 行号，表示用户在哪一行中调用ReportInnerErrMsg接口，固定配置为\_\_LINE\_\_。 |
| error_code | 输入 | CANN预定义好的内部错误。<br>错误码以6位字符形式体现，例如E19999，其中，第1位表示级别，分为E、W、I，分别表示错误、告警、提示类；第2位表示模块；后4位表示错误码，9000~9999为内部错误码。 |
| format | 输入 | 错误信息。<br>在调用格式化函数时，format中参数的类型、个数必须与实际参数类型、个数保持一致。 |
| ... | 输入 | format中的可变参数，根据错误信息添加。 |

### 返回值

- 0：成功。
- -1：失败。

<br>
<br>
<br>

<a class="method_anchor" id="ReportPredefinedErrMsg"></a>

## ReportPredefinedErrMsg

- 不带参数的错误码信息：

    ```c
    int32_t ReportPredefinedErrMsg(const char *error_code)
    ```

- 带参数的错误码信息：

    ```c
    int32_t ReportPredefinedErrMsg(const char *error_code, const std::vector<const char *> &key, const std::vector<const char *> &value)
    ```

### 产品支持情况

<!-- npu="960" id5006 -->
- Ascend 960DT系列产品：支持
<!-- end id5006 -->
<!-- npu="950" id8 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id8 -->
<!-- npu="A3" id9 -->
- Atlas A3系列产品：支持
<!-- end id9 -->
<!-- npu="910b" id10 -->
- Atlas A2系列产品：支持
<!-- end id10 -->
<!-- npu="310b" id11 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id11 -->
<!-- npu="310p" id12 -->
- Atlas推理系列产品：支持
<!-- end id12 -->
<!-- npu="910" id13 -->
- Atlas训练系列产品：支持
<!-- end id13 -->
<!-- npu="IPV350" id14 -->
- IPV350：不支持
<!-- end id14 -->
<!-- npu="5162A" id5002 -->
- Hisilicon5162A：不支持
<!-- end id5002 -->
<!-- @ref: runtime/res/docs/zh/api_ref/22_error_reporting_APIs_res.md#id2 -->

### 函数功能

用于上报CANN预定义好的用户类错误信息。

针对该接口，还提供了封装该接口的宏**REPORT_PREDEFINED_ERR_MSG**，宏定义如下：

```text
#define REPORT_PREDEFINED_ERRMSG_CHOOSER(_1, _2, _3, NAME, ...) NAME
#define REPORT_PREDEFINED_ERRMSG_1PARAMS(error_code) error_message::ReportPredefinedErrMsg(error_code)
#define REPORT_PREDEFINED_ERRMSG_3PARAMS(error_code, key, value)                                                       \
  error_message::ReportPredefinedErrMsg((error_code), (key), (value))
#define REPORT_PREDEFINED_ERR_MSG(...)                                                                                 \
  REPORT_PREDEFINED_ERRMSG_CHOOSER(__VA_ARGS__, REPORT_PREDEFINED_ERRMSG_3PARAMS, ,                                    \
                                   REPORT_PREDEFINED_ERRMSG_1PARAMS)(__VA_ARGS__)
```

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | --- | --- |
| error_code | 输入 | 错误码以6位字符形式体现，例如E10001，其中，第1位表示级别，分为E、W、I，分别表示错误、告警、提示类；第2位表示模块；后4位表示错误码，0000~8999为用户类错误。<br>CANN预定义好的用户类错误可参见《[故障处理](https://gitcode.com/cann/docs/blob/master/docs/zh/troubleshooting/00_troubleshooting.md)》中的错误码参考。 |
| key | 输入 | 预定义的参数。<br>每个错误码支持的参数可查看error_code.json文件中的Arglist字段。 |
| value | 输入 | 参数key中参数对应的实际值。<br>这些实际值会替换error_code.json文件中ErrMessage字段的占位符，得到最终的错误码信息。 |

### 返回值

- 0：成功。
- -1：失败。

<br>
<br>
<br>

<a class="method_anchor" id="ReportUserDefinedErrMsg"></a>

## ReportUserDefinedErrMsg

```c
int32_t ReportUserDefinedErrMsg(const char *error_code, const char *format, ...)
```

### 产品支持情况

<!-- npu="960" id5007 -->
- Ascend 960DT系列产品：支持
<!-- end id5007 -->
<!-- npu="950" id15 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id15 -->
<!-- npu="A3" id16 -->
- Atlas A3系列产品：支持
<!-- end id16 -->
<!-- npu="910b" id17 -->
- Atlas A2系列产品：支持
<!-- end id17 -->
<!-- npu="310b" id18 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id18 -->
<!-- npu="310p" id19 -->
- Atlas推理系列产品：支持
<!-- end id19 -->
<!-- npu="910" id20 -->
- Atlas训练系列产品：支持
<!-- end id20 -->
<!-- npu="IPV350" id21 -->
- IPV350：不支持
<!-- end id21 -->
<!-- npu="5162A" id5003 -->
- Hisilicon5162A：不支持
<!-- end id5003 -->
<!-- @ref: runtime/res/docs/zh/api_ref/22_error_reporting_APIs_res.md#id3 -->

### 函数功能

用于开发者上报自定义错误码，推荐使用U码段，比如EU0001。

推荐是6位字符形式，对于像空格、非6位字符、以8888或9999结尾等不推荐的形式，函数内部会以错误码EU0000进行上报。

当使用该接口时，如果用户提供的格式化字符串长度超过1024（包括末尾的\0），接口将返回错误码-1，表示失败。例如，如果格式化字符串为“Error:%s”，且传入的字符串长度为1000，加上"Error:"和末尾的"\0"，总长度为1007，接口调用成功。然而，如果传入的字符串长度为1020，加上"Error:"和末尾的"\0"，总长度变为1027，超过1024，接口调用失败。

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | --- | --- |
| error_code | 输入 | 用户自定义的错误码。 |
| format | 输入 | 错误码对应的错误信息。 |
| ... | 输入 | format中的可变参数，表示format中占位符对应的变量值。 |

### 返回值

- 0：成功。
- -1：失败。

<br>
<br>
<br>

<a class="method_anchor" id="RegisterFormatErrorMessage"></a>

## RegisterFormatErrorMessage

```c
int32_t RegisterFormatErrorMessage(const char *error_msg, size_t error_msg_len)
```

### 产品支持情况

<!-- npu="960" id5008 -->
- Ascend 960DT系列产品：支持
<!-- end id5008 -->
<!-- npu="950" id22 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id22 -->
<!-- npu="A3" id23 -->
- Atlas A3系列产品：支持
<!-- end id23 -->
<!-- npu="910b" id24 -->
- Atlas A2系列产品：支持
<!-- end id24 -->
<!-- npu="310b" id25 -->
- Atlas 200I/500 A2推理产品：支持
<!-- end id25 -->
<!-- npu="310p" id26 -->
- Atlas推理系列产品：支持
<!-- end id26 -->
<!-- npu="910" id27 -->
- Atlas训练系列产品：支持
<!-- end id27 -->
<!-- npu="IPV350" id28 -->
- IPV350：不支持
<!-- end id28 -->
<!-- npu="5162A" id5004 -->
- Hisilicon5162A：不支持
<!-- end id5004 -->
<!-- @ref: runtime/res/docs/zh/api_ref/22_error_reporting_APIs_res.md#id4 -->

### 函数功能

按照规定的json格式，调用本接口给CANN注册预定义的错误码信息后，再调用[ReportPredefinedErrMsg](#ReportPredefinedErrMsg)接口上报错误码。

同时为了方便使用，封装了宏**REG_FORMAT_ERROR_MSG**，用户可直接使用该宏注册，该宏直接定义静态变量，进程加载时就会完成注册。

```text
#define REG_FORMAT_ERROR_MSG(error_msg, error_msg_len) \
  REG_FORMAT_ERROR_MSG_UNIQ_HELPER((error_msg), (error_msg_len), __COUNTER__)
#define REG_FORMAT_ERROR_MSG_UNIQ_HELPER(error_msg, error_msg_len, counter) \
  REG_FORMAT_ERROR_MSG_UNIQ((error_msg), (error_msg_len), counter)
#define REG_FORMAT_ERROR_MSG_UNIQ(error_msg, error_msg_len, counter) \
  static const auto register_error_msg_##counter ATTRIBUTE_USED = []() -> int32_t { \
    return error_message::RegisterFormatErrorMessage((error_msg), (error_msg_len)); \
  }()
```

### 参数说明

| 参数名 | 输入/输出 | 说明 |
| --- | --- | --- |
| error_msg | 输入 | 错误码信息，可一次注册多个错误码。<br>错误码信息需按json格式组织，示例请参见[调用示例](#调用示例)。 |
| error_msg_len | 输入 | error_msg长度，不包含末尾的'\0'。 |

### 返回值

- 0：成功。
- -1：失败。

<a id="调用示例"></a>

### 调用示例

error_msg错误码信息需按照json格式组织，error_info_list是一个包含错误信息对象的数组，至少需要包含一个元素，其中各字段含义如下：

- errClass：错误分类。
- errTitle：错误标题。
- ErrCode：错误码。注意不要与当前已有的错误码重复，已有的错误码请参见《[故障处理](https://gitcode.com/cann/docs/blob/master/docs/zh/troubleshooting/00_troubleshooting.md)》中的错误码参考。
- ErrMessage：错误消息，可以包含格式化占位符(%s)。
- Arglist：参数列表，用于说明ErrMessage中占位符对应的参数，参数列表长度与ErrMessage里格式化占位符个数必须相等。
- suggestion：建议信息，包含：
    - Possible Cause：可能的原因。
    - Solution：解决方法。

```text
#include <string>
#include "base/err_msg.h"

const std::string error_msg = R"(
{
    "error_info_list":
    [
        {
            "errClass": "GE Errors",
            "errTitle": "Invalid_Dynamic_Shape_Argument",
            "ErrCode": "E10018",
            "ErrMessage": "Value [%s] for shape [%s] is invalid. When [--dynamic_batch_size] is included, only batch size N can be -1 in [--input_shape].",
            "Arglist": "shape,index",
            "suggestion": {
                "Possible Cause": "When [--dynamic_batch_size] is included, only batch size N can be -1 in the shape.",
                "Solution": "Try again with a valid [--input_shape] argument. Make sure that non-batch size axes are not -1."
            }
        },
        {
           "errClass": "GE Errors",
           "errTitle": "Invalid_--input_shape_Argument",
           "ErrCode": "E10019",
           "ErrMessage": "When [--dynamic_image_size] is included, only the height and width axes can be -1 in [--input_shape].",
           "Arglist": "",
           "suggestion": {
                "Possible Cause": "When [--dynamic_image_size] is included, only the height and width axes can be -1 in the shape.",
                "Solution": "Try again with a valid [--input_shape] argument. Make sure that axes other than height and width are not -1."
            }
        }
    ]
}
)";

REG_FORMAT_ERROR_MSG(error_msg.c_str(), error_msg.size());
```
