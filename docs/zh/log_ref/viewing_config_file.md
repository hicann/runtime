# 查看日志配置文件

本节介绍Device侧的日志配置文件。该文件中记录了Device侧系统类日志的日志级别、日志输出路径、日志数量、单个日志文件大小等配置信息。

<!-- npu="960,950,A3,910b,910,310p,310b" id4 -->
对于Ascend EP标准形态，Host侧没有日志配置文件，且无Device侧的登录和修改日志配置文件的权限。一般情况下无需修改日志配置文件。
<!-- end id4 -->

## 整体配置说明
<!-- npu="310b,5162A" id1 -->
- 日志配置文件路径，存储在Device侧如下目录：
  <!-- npu="310b" id3 -->
  - Atlas 200I/500 A2推理产品：/etc/slog.conf
  <!-- end id3 -->
  <!-- npu="5162A" id2 -->
  - Hisilicon5162A：/etc/slog.conf
  <!-- end id2 -->
<!-- end id1 -->
- 多用户场景下，仅支持日志进程的运行用户修改配置文件。
- 用户在修改日志配置项时，请严格按照相关配置项说明表格中的要求，根据建议值或取值范围进行配置。不符合规范的配置可能引发系统异常。
- 手动修改Device侧配置文件后，需要重启slogd进程，使配置生效。重启日志进程方法请参见[重启日志进程](restarting_log_processes.md)。

## slog.conf文件配置项说明

### global_level

设置全局日志级别，仅支持调试日志。取值范围：

- 0：表示DEBUG级别。
- 1：表示INFO级别。
- 2：表示WARNING级别。
- 3：表示ERROR级别。
- 4：表示NULL级别，不输出日志。
- 其他值：非法值。

### enableEvent

设置是否开启Event日志。取值范围：

- 1:开启Event日志。
- 0:不开启Event日志。

### SLOG、IDEDD、DVPP……

设置Control CPU上各模块的日志级别。取值范围：

- 0：表示DEBUG级别。
- 1：表示INFO级别。
- 2：表示WARNING级别。
- 3：表示ERROR级别。
- 4：表示NULL级别，不输出日志。
- 5：无效值，模块日志级别取global_level设置的级别。
  - 模块日志级别为5，而全局日志级别为正常值（0、1、2、3），则模块日志级别跟随全局日志级别。
  - 模块日志级别为5，而全局日志级别为4，则模块日志不打印。
  - 模块日志级别为5，而全局日志级别为非法值，则模块日志级别为ERROR。

### TS、TSDUMP……

设置非Control CPU上各模块的日志级别。取值范围：

- 0：表示DEBUG级别。
- 1：表示INFO级别。
- 2：表示WARNING级别。
- 3：表示ERROR级别。
- 4：表示NULL级别，不输出日志。
- 5：无效值，模块日志级别取global_level设置的级别。
  - 模块日志级别为5，而全局日志级别为正常值（0、1、2、3），则模块跟随全局日志级别。
  - 模块日志级别为5，而全局日志级别为4，则模块日志不打印。
  - 模块日志级别为5，而全局日志级别为非法值，则模块日志级别为ERROR。

### DeviceOsMaxFileNum

“`debug/device-os`”目录下保存`device-os_*.log`日志文件的数量，当日志文件数目大于该数目时发生滚动，新日志覆盖最早的日志。

### DeviceOsMaxFileSize

“`debug/device-os`”目录下单个`device-os_*.log`日志文件的大小，当日志文件大小超过该值时，则生成新的日志文件。
您可以根据实际情况调整大小，如果设置值小于1MB，系统默认为1MB。

### DeviceOsNdebugMaxFileNum

“`run`”或“`security`”的“`device-os`”目录下保存`device-os_*.log`日志文件的数量，当日志文件数目大于该数目时发生滚动，新日志覆盖最早的日志。

### DeviceOsNdebugMaxFileSize

“`run`”或“`security`”的“`device-os`”目录下单个`device-os_*.log`日志文件的大小，如果日志文件大小超过该最大值，则生成新的日志文件。
您可以根据实际情况调整大小，如果设置值小于1MB，系统默认为1MB。

### DeviceMaxFileNum

“`device-id`”目录下保存`device-id_*.log`日志文件的数量，当日志文件数目大于该数目时发生滚动，新日志覆盖最早的日志。

### DeviceMaxFileSize

“`device-id`”目录下单个`device-id_*.log`日志文件的大小，当日志文件大小超过该值时，则生成新的日志文件。
您可以根据实际情况调整大小，如果设置值小于1MB，系统默认为1MB。

### DeviceAppDirNums

保存“`device-app-pid`”目录的数量。

### DeviceAppMaxFileNum

每个“`device-app-pid`”目录下保存`device-app-pid_*.log`日志文件的数量，当`device-app-pid_*.log`日志文件数目大于该数目时发生滚动，新日志覆盖最早的日志。

### DeviceAppMaxFileSize

每个“`device-app-pid`”目录下单个`device-app-pid_*.log`日志文件的大小，当`device-app-pid_*.log`日志文件大小超过该值时，则生成新的日志文件。

### SysLogBufSize

系统日志`device-os_*.log`缓冲区大小。

### AppLogBufSize

应用类日志`device-app-pid_*.log`缓冲区大小。

### logAgentFileDir

日志文件路径。如果修改该路径，需确保运行日志进程的用户对该路径有读写权限。
该路径最长支持255字节。如果输入超过255字节长度，系统截取路径的前255字节作为有效路径，日志保存至该截断路径下。

### permission_for_all

是否支持与slogd进程运行用户不同属组的其他用户启动APP后写日志。

- 0：不支持。
- 1：支持。
