# Esched 产品隔离案例

接口清单见 [Esched 拆分案例](../../runtime-api-module-split/references/esched-batches.md)。下面按构建目标检查同一组接口的实现选择。

## 1. 识别依赖

分别追踪 C 入口、模块工厂和 NpuDriver。检查哪些驱动方法仍被其他模块或虚表引用。arch5162 使用 `npu_driver_esched_stub.cc` 满足驱动层引用，公开 API 桩单独生成。

## 2. 核对注册

在 `src/runtime/cmake/runtime_api_modules.cmake` 中，Esched 对应 `api_impl_esched.cc`。CMake 按目标源列表选择工厂，在 `generated/api_modules/<target>/runtime_api_module_table.inc` 中生成条目。支持目标创建失败应传播初始化错误，裁剪目标不调用工厂。

| 配置文件 | 真实实现 | 验证重点 |
| --- | --- | --- |
| runtime.cmake | 保留 | 工厂注册和真实调用 |
| tiny.cmake | 保留 | 分别核对动态库和静态库的构建输入 |
| arch5162.cmake | 排除 | 模块表无 Esched，实例为空，公开符号保留 |

## 3. 验证产品隔离

在 arch5162 中保留 `api_c_esched.cc` 作为生成器输入，检查 `RUNTIME_GENERATED_API_STUB_SOURCE` 已加入目标。避免重复编译真实入口或手写同名桩。

对照 `rt_utest_esched_stub.cc` 检查全部 9 个入口返回 `ACL_ERROR_RT_FEATURE_NOT_SUPPORT`。在支持目标运行 `rt_utest_api_esched_route.cc` 的路由用例。按 [风险与验证矩阵](risk-and-validation.md) 汇总符号和体积变化。
