# Esched 事件调度拆分案例

按当前源码说明三个阶段的验收方法。实际批次以调用依赖为准。

## 1. 建框架

从 `src/runtime/api/api_c_esched.cc` 提取入口，与公开声明逐项对照。按业务分组核对 9 个接口。

| 分组 | C 入口 |
| --- | --- |
| 设备与组 | `rtEschedAttachDevice`、`rtEschedDettachDevice`、`rtEschedCreateGrp` |
| 订阅与等待 | `rtEschedSubscribeEvent`、`rtEschedWaitEvent` |
| 提交与应答 | `rtEschedSubmitEvent`、`rtEschedSubmitEventSync`、`rtEschedAckEvent` |
| 查询 | `rtEschedQueryInfo` |

保留 Dettach 的 ABI 拼写。对照 `api_esched.hpp` 与 `api_impl_esched.hpp` 建立抽象接口和实现。将创建、销毁函数放在 `api_impl_esched.cc`，在 `src/runtime/cmake/runtime_api_modules.cmake` 中关联 Esched 与该文件。先验证 Runtime 初始化、失败回滚和销毁，保持原有产品能力。

## 2. 切路由

以 `rtEschedAttachDevice` 为例，检查 `ApiEsched::Instance()` 获取模块后，`ApiImplEsched::EschedAttachDevice` 对设备号和当前上下文的处理，再核对驱动收到的实参。同步提交还需核对回复缓冲区，查询接口需保留 `RT_FEATURE_DRIVER_ESCHED_QUERY_INFO` 判断。

结合 `rt_utest_api_esched_route.cc` 验证真实路由。按 [验证矩阵](risk-and-validation.md) 补齐线程标志与错误路径测试。

## 3. 清旧链

按成员名检查 Api、ApiImpl、ApiError 和 ApiDecorator，确认没有剩余调用者后再删除旧声明和转发。对比迁移前后的导出符号与签名。产品裁剪另见 [Esched 隔离案例](../../runtime-api-component-isolation/references/esched-case.md)。
