# 任务更新

Stream上的任务经捕获后生成模型运行实例，该实例通常需要多次执行。当模型中的部分任务或任务参数发生变化时，若重新捕获全部任务并生成新实例，会产生较大的重建开销。此时，可通过任务更新直接修改已有实例中的任务或任务参数，避免重新捕获任务和重建实例。

任务更新包括以下三种方式：

- **静态更新**：通过aclmdlRITaskSetParams设置任务参数后，在模型实例未处于执行状态时，调用aclmdlRIUpdate提交更新。
- **动态更新**：通过aclmdlRITaskSetParams设置任务参数后，无需调用aclmdlRIUpdate接口，在下一次调用aclmdlRIExecuteAsync接口时更新模型实例。适用于任务参数随执行批次变化的场景。
- **任务组更新**：在任务捕获阶段将待更新的任务标记为任务组，更新时在aclmdlRICaptureTaskUpdateBegin和aclmdlRICaptureTaskUpdateEnd接口之间重新下发更新后的任务。支持先完成更新再执行模型，也支持更新任务与模型中的其他任务并发执行。

对于同一个模型运行实例，多种更新方式混用会产生未定义行为。

各类任务可更新的参数及其取值约束，请参见[aclmdlRITaskParams](../api_ref/25-04_Structs.md#aclmdlRITaskParams)。跨类型更新时，还需满足更新后任务类型的参数约束。

## 静态更新

静态更新通过aclmdlRIUpdate将aclmdlRITaskSetParams缓存的任务参数提交到模型。
除参数更新外，可调用aclmdlRITaskDisable将支持的任务设置为disable状态，再调用aclmdlRIUpdate提交更新。被禁用的任务不再参与调度。任务在模型更新过程中被销毁后，原任务句柄失效，不能继续用于查询或设置。被禁用的任务不支持调用aclmdlRITaskEnable重新启用。

静态更新支持以下源任务及类型转换：

- Kernel任务（ACL_MODEL_RI_TASK_KERNEL）：仅支持被更新为Kernel（ACL_MODEL_RI_TASK_KERNEL）、Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。
- Event Record任务（ACL_MODEL_RI_TASK_EVENT_RECORD）：仅支持将recordFlag为ACL_EVENT_RECORD_DEFAULT的任务更新为Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。
- Event Wait任务（ACL_MODEL_RI_TASK_EVENT_WAIT）：仅支持将waitFlag为ACL_EVENT_WAIT_DEFAULT的任务更新为Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。
- Event Reset任务（ACL_MODEL_RI_TASK_EVENT_RESET）：仅支持被更新为Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。
- Value Write任务（ACL_MODEL_RI_TASK_VALUE_WRITE）：仅支持被更新为Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。
- Value Wait任务（ACL_MODEL_RI_TASK_VALUE_WAIT）：仅支持被更新为Value Write（ACL_MODEL_RI_TASK_VALUE_WRITE）或Value Wait（ACL_MODEL_RI_TASK_VALUE_WAIT）任务。

支持禁用以下任务：

- Kernel任务（ACL_MODEL_RI_TASK_KERNEL）和SIMT Kernel任务（ACL_MODEL_RI_TASK_SIMT_KERNEL）。
- Event Record任务（ACL_MODEL_RI_TASK_EVENT_RECORD）：仅支持recordFlag为非ACL_EVENT_RECORD_EXTERNAL的任务。
- Event Wait任务（ACL_MODEL_RI_TASK_EVENT_WAIT）：仅支持waitFlag为非ACL_EVENT_WAIT_EXTERNAL的任务。
- Event Reset任务（ACL_MODEL_RI_TASK_EVENT_RESET）。
- Value Write任务（ACL_MODEL_RI_TASK_VALUE_WRITE）和Value Wait任务（ACL_MODEL_RI_TASK_VALUE_WAIT）。

静态更新流程如下：

1. 调用aclmdlRIGetTasks获取模型运行实例中的所有任务，也可依次调用aclmdlRIGetStreams和aclmdlRIGetTasksByStream获取指定Stream中的任务。
2. 调用aclmdlRITaskGetType查询任务类型，结合aclmdlRITaskGetSeqId或任务参数识别目标任务。
3. 若需更新任务参数，调用aclmdlRITaskGetParams获取任务当前的参数，并根据更新后的任务类型填写aclmdlRITaskParams中的type及对应参数成员。仅禁用任务时可跳过此步骤。
4. 根据需要调用aclmdlRITaskSetParams设置任务参数，或调用aclmdlRITaskDisable禁用支持的任务。
5. 确保模型实例未处于执行状态后，调用aclmdlRIUpdate提交参数更新或禁用请求。通过静态更新移除的任务不能调用aclmdlRITaskEnable恢复，任务销毁后原句柄失效。
6. 调用aclmdlRIExecuteAsync执行更新后的模型实例，已移除的任务不再参与执行。

以下以修改Value Write任务的写入值为例，展示获取目标任务、设置参数及提交静态更新的流程。各批次执行完成后，调用aclmdlRITaskDisable和aclmdlRIUpdate移除该任务，再执行一次模型。移除后不再使用该任务的句柄。

```cpp
#include <cstdint>
#include <vector>
#include "acl/acl.h"

// modelRI：调用者已捕获的模型运行实例，其中仅有一个Value Write任务写入valueAddr。
// executeStream：该实例的执行Stream，此前的执行也应下发到此Stream。
// valueAddr：捕获时传入aclrtValueWrite的目标Device地址。
// values：各执行批次的写入值。
// 模型、Stream和Device内存由调用者创建、持有并释放，本函数不转移其所有权。
// 调用期间，调用者不得在其他线程或Stream上执行、更新或销毁该模型实例。
aclError UpdateValueWrite(aclmdlRI modelRI, aclrtStream executeStream,
                         void *valueAddr, const std::vector<uint64_t> &values)
{
    if (modelRI == nullptr || executeStream == nullptr || valueAddr == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    aclError ret = aclrtSynchronizeStream(executeStream);
    if (ret != ACL_SUCCESS) {
        return ret;
    }

    // 先查询任务数量，再获取任务列表；vector在函数退出时自动释放。
    uint32_t numTasks = 0;  // 模型运行实例中的任务数量。
    ret = aclmdlRIGetTasks(modelRI, nullptr, &numTasks);
    if (ret != ACL_SUCCESS) {
        return ret;
    }
    if (numTasks == 0) {
        return ACL_ERROR_INVALID_PARAM;
    }
    std::vector<aclmdlRITask> tasks(numTasks);  // 句柄归模型所有，无需单独销毁。
    ret = aclmdlRIGetTasks(modelRI, tasks.data(), &numTasks);
    if (ret != ACL_SUCCESS) {
        return ret;
    }

    aclmdlRITask task = nullptr;  // 待更新的目标任务。
    aclmdlRITaskParams updated = {};  // 待设置的参数，预留字段初始化为0。
    updated.type = ACL_MODEL_RI_TASK_VALUE_WRITE;
    for (uint32_t index = 0; index < numTasks; ++index) {
        aclmdlRITaskType type = {};  // 当前遍历任务的类型。
        ret = aclmdlRITaskGetType(tasks[index], &type);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        if (type != ACL_MODEL_RI_TASK_VALUE_WRITE) {
            continue;
        }
        aclmdlRITaskParams params = {};  // 当前遍历任务的参数。
        ret = aclmdlRITaskGetParams(tasks[index], &params);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        if (params.valueWriteTaskParams.devAddr == valueAddr) {
            task = tasks[index];
            updated.valueWriteTaskParams = params.valueWriteTaskParams;
            break;
        }
    }
    if (task == nullptr) {
        return ACL_ERROR_INVALID_PARAM;  // 未找到目标任务。
    }

    for (uint64_t value : values) {
        updated.valueWriteTaskParams.value = value;
        ret = aclmdlRITaskSetParams(task, &updated);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        ret = aclmdlRIUpdate(modelRI);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        ret = aclmdlRIExecuteAsync(modelRI, executeStream);
        // 即使下发失败，也尝试等待Stream，避免遗留已下发的异步任务。
        aclError syncRet = aclrtSynchronizeStream(executeStream);
        if (ret != ACL_SUCCESS || syncRet != ACL_SUCCESS) {
            return ret != ACL_SUCCESS ? ret : syncRet;
        }
    }
    // 各批次执行已同步完成，设置目标任务为禁用状态。
    ret = aclmdlRITaskDisable(task);
    if (ret != ACL_SUCCESS) {
        return ret;
    }
    // 提交静态更新，移除目标任务；成功后不再使用原任务句柄。
    ret = aclmdlRIUpdate(modelRI);
    if (ret != ACL_SUCCESS) {
        return ret;
    }
    // 再次执行模型，已移除的任务不再参与执行。
    ret = aclmdlRIExecuteAsync(modelRI, executeStream);
    aclError syncRet = aclrtSynchronizeStream(executeStream);
    return ret != ACL_SUCCESS ? ret : syncRet;
}
```

## 动态更新

动态更新的任务查询和参数设置流程与静态更新相同。每个执行批次依次调用aclmdlRITaskSetParams和aclmdlRIExecuteAsync，无需调用aclmdlRIUpdate。更新仅影响后续下发的模型执行，不影响已经下发的执行。

若任务已禁用，需调用aclmdlRITaskEnable成功后，再执行模型使新参数生效。

动态更新支持以下源任务及类型转换：

- Kernel任务（ACL_MODEL_RI_TASK_KERNEL）：仅支持被更新为Kernel（ACL_MODEL_RI_TASK_KERNEL）或SIMT Kernel（ACL_MODEL_RI_TASK_SIMT_KERNEL）任务。
- SIMT Kernel任务（ACL_MODEL_RI_TASK_SIMT_KERNEL）：仅支持被更新为SIMT Kernel（ACL_MODEL_RI_TASK_SIMT_KERNEL）或Kernel（ACL_MODEL_RI_TASK_KERNEL）任务。
- Event Record任务（ACL_MODEL_RI_TASK_EVENT_RECORD）：仅支持被更新为Event Record（ACL_MODEL_RI_TASK_EVENT_RECORD）任务，更新前后的recordFlag均须为ACL_EVENT_RECORD_EXTERNAL。
- Event Wait任务（ACL_MODEL_RI_TASK_EVENT_WAIT）仅支持更新为同类型任务。捕获时须通过aclrtStreamWaitEventWithFlag下发任务，且timeout为0。更新前后的waitFlag均须为ACL_EVENT_WAIT_EXTERNAL。
- Memcpy任务（ACL_MODEL_RI_TASK_MEMCPY）：仅支持将通过aclrtMemcpyAsync下发的任务更新为Memcpy（ACL_MODEL_RI_TASK_MEMCPY）任务。
- 内存初始化任务（ACL_MODEL_RI_TASK_MEMSET）：仅支持将通过aclrtMemsetAsync或aclrtMemsetD32Async下发的任务更新为同类型任务，更新前后elementSize须保持一致。具体约束请参见[aclmdlRIMemsetTaskParams](../api_ref/25-04_Structs.md#aclmdlRIMemsetTaskParams)。
- Host回调任务（ACL_MODEL_RI_TASK_HOST）：仅支持将通过aclrtLaunchHostFunc下发且不采用用户线程执行回调的任务更新为Host回调（ACL_MODEL_RI_TASK_HOST）任务。

以下任务支持禁用和启用：

- Kernel任务（ACL_MODEL_RI_TASK_KERNEL）：仅Kernel（ACL_MODEL_RI_TASK_KERNEL）或SIMT Kernel（ACL_MODEL_RI_TASK_SIMT_KERNEL）任务。
- Event Record任务（ACL_MODEL_RI_TASK_EVENT_RECORD）：仅支持普通Event任务，不支持recordFlag为ACL_EVENT_RECORD_EXTERNAL的任务。
- Event Wait任务（ACL_MODEL_RI_TASK_EVENT_WAIT）：仅支持普通Event任务，不支持waitFlag为ACL_EVENT_WAIT_EXTERNAL的任务。
- Event Reset任务（ACL_MODEL_RI_TASK_EVENT_RESET）。
- Memcpy任务（ACL_MODEL_RI_TASK_MEMCPY）：仅支持通过aclrtMemcpyAsync下发的任务。
- Host回调任务（ACL_MODEL_RI_TASK_HOST）：仅支持通过aclrtLaunchHostFunc下发且不采用用户线程执行回调的任务。
- 内存初始化任务（ACL_MODEL_RI_TASK_MEMSET）：仅支持通过aclrtMemsetAsync或aclrtMemsetD32Async下发的任务。

以下以修改Memcpy任务的目标地址为例，展示获取目标任务、设置参数及执行动态更新的流程。源内存及各批次目标缓冲区须保持有效，直至对应的模型执行结束。

示例中的Memcpy任务须满足上述禁用和启用的限制。对每个目标缓冲区，先禁用任务并缓存新目标地址，再执行一次模型以跳过该任务；随后启用任务并再次执行模型，应用新参数完成复制。

```cpp
#include <cstdint>
#include <vector>
#include "acl/acl.h"

// modelRI：调用者已捕获的模型运行实例，其中仅有一个Memcpy任务使用originalSrc和originalDst。
// executeStream：模型运行实例的执行Stream。
// originalSrc、originalDst：捕获时传入aclrtMemcpyAsync的源地址和目标地址。
// outputBuffers：各执行批次的目标地址，每块缓冲区的容量至少为原任务的count，
//                内存属性及所属Device与originalDst一致。
// 模型、Stream及所有缓冲区均由调用者管理，须保持有效直至模型执行结束。
// 调用期间，调用者不得在其他线程中操作该模型实例。
aclError UpdateMemcpy(aclmdlRI modelRI, aclrtStream executeStream,
                      const void *originalSrc, void *originalDst,
                      const std::vector<void *> &outputBuffers)
{
    if (modelRI == nullptr || executeStream == nullptr ||
        originalSrc == nullptr || originalDst == nullptr) {
        return ACL_ERROR_INVALID_PARAM;
    }
    for (void *dst : outputBuffers) {
        if (dst == nullptr) {
            return ACL_ERROR_INVALID_PARAM;
        }
    }

    // 先查询任务数量，再获取任务列表；vector在函数退出时自动释放。
    uint32_t numTasks = 0;  // 模型运行实例中的任务数量。
    aclError ret = aclmdlRIGetTasks(modelRI, nullptr, &numTasks);
    if (ret != ACL_SUCCESS) {
        return ret;
    }
    if (numTasks == 0) {
        return ACL_ERROR_INVALID_PARAM;
    }
    std::vector<aclmdlRITask> tasks(numTasks);  // 句柄归模型所有，无需单独销毁。
    ret = aclmdlRIGetTasks(modelRI, tasks.data(), &numTasks);
    if (ret != ACL_SUCCESS) {
        return ret;
    }

    aclmdlRITask task = nullptr;  // 待更新的目标任务。
    aclmdlRITaskParams updated = {};  // 待设置的参数，预留字段初始化为0。
    updated.type = ACL_MODEL_RI_TASK_MEMCPY;
    for (uint32_t index = 0; index < numTasks; ++index) {
        aclmdlRITaskType type = {};  // 当前遍历任务的类型。
        ret = aclmdlRITaskGetType(tasks[index], &type);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        if (type != ACL_MODEL_RI_TASK_MEMCPY) {
            continue;
        }
        aclmdlRITaskParams params = {};  // 当前遍历任务的参数。
        ret = aclmdlRITaskGetParams(tasks[index], &params);
        if (ret != ACL_SUCCESS) {
            return ret;
        }
        if (params.memcpyTaskParams.src == originalSrc &&
            params.memcpyTaskParams.dst == originalDst) {
            task = tasks[index];
            updated.memcpyTaskParams = params.memcpyTaskParams;
            break;
        }
    }
    if (task == nullptr) {
        return ACL_ERROR_INVALID_PARAM;  // 未找到目标任务。
    }

    for (void *dst : outputBuffers) {
        // 禁用目标任务，后续设置的新参数暂不应用。
        ret = aclmdlRITaskDisable(task);
        if (ret != ACL_SUCCESS) {
            break;
        }
        updated.memcpyTaskParams.dst = dst;
        ret = aclmdlRITaskSetParams(task, &updated);
        if (ret != ACL_SUCCESS) {
            break;
        }
        // 本次模型执行跳过目标Memcpy任务，新参数保持待处理。
        ret = aclmdlRIExecuteAsync(modelRI, executeStream);
        if (ret != ACL_SUCCESS) {
            break;
        }
        ret = aclmdlRITaskEnable(task);
        if (ret != ACL_SUCCESS) {
            break;
        }
        // 重新启用后，本次模型执行使用新目标地址完成复制。
        ret = aclmdlRIExecuteAsync(modelRI, executeStream);
        if (ret != ACL_SUCCESS) {
            break;
        }
    }
    // 正常完成或中途失败时，均等待此前下发的模型执行结束。
    aclError syncRet = aclrtSynchronizeStream(executeStream);
    return ret != ACL_SUCCESS ? ret : syncRet;
}
```

## 任务组更新

在aclmdlRICaptureBegin、aclmdlRICaptureEnd接口之间下发主流上需捕获的任务，通过aclmdlRICaptureTaskGrpBegin、aclmdlRICaptureTaskGrpEnd接口将待更新的任务标记为一个任务组并返回任务组handle，再在aclmdlRICaptureTaskUpdateBegin、aclmdlRICaptureTaskUpdateEnd接口之间重新下发更新后的任务。

该方式适用于少量单算子调用任务需要更新的场景，但更新任务比单独下发任务更耗时，并存在以下限制：

- aclmdlRICaptureTaskGrpBegin、aclmdlRICaptureTaskGrpEnd之间的任务数量和任务类型，必须与aclmdlRICaptureTaskUpdateBegin、aclmdlRICaptureTaskUpdateEnd之间的任务数量和任务类型一致。
- 跨Stream捕获任务时，在aclmdlRICaptureTaskGrpBegin、aclmdlRICaptureTaskGrpEnd之间，其他处于捕获状态的Stream上不能同时下发任务。
- 任务组类似临界资源，不支持多线程、多Stream并发更新，否则可能导致更新结果不符合预期。

**任务组更新支持以下执行方式：**

- **对于“先更新任务，再依次执行aclmdlRI实例中的任务”的场景，使用流程如下图所示：**

    ![](figures/ACL_Graph_task_update_2.png)

- **对于“更新任务与其他任务并发执行”的场景，使用流程如下图所示：**

    若模型运行实例中存在大量任务，为了提升性能，可使用可复用的同步Event实现更新任务与其他任务并发执行，并单独创建一个用于更新任务的Stream（下文称为UpdateStream）。首先调用aclrtCreateEventExWithFlag接口并设置flag为ACL\_EVENT\_SYNC，创建可复用的同步Event。然后，在UpdateStream上下发更新任务，并调用aclrtRecordEvent接口下发一个Event Record任务。在主流的任务捕获阶段，在待更新任务之前调用aclrtStreamWaitEventWithFlag接口并设置flag为ACL\_EVENT\_WAIT\_EXTERNAL，下发一个Event Wait任务，用于等待UpdateStream上的任务更新完成。使用aclrtCreateEventExWithFlag接口创建的Event可自然复用，无需调用aclrtResetEvent接口。

    ![](figures/ACL_Graph_task_update_3.png)

    - 以任务并发执行场景为例，以下是更新aclnnAdd算子输入参数的关键代码示例。

        ```c
        #include <stdio.h>
        #include <vector>
        #include "acl/acl.h"
        #include "aclnnop/aclnn_add.h"

        #define ACL_LOG(fmt, args...) fprintf(stdout, "[INFO]  " fmt "\n", ##args)

        int64_t GetShapeSize(const std::vector<int64_t> &shape)
        {
            int64_t shape_size = 1;
            for (auto i : shape) {
                shape_size *= i;
            }
            return shape_size;
        }

        int CreateAclTensor(const std::vector<int64_t> &shape, void **deviceAddr,
            aclDataType dataType, aclTensor **tensor)
        {
            auto size = GetShapeSize(shape) * sizeof(float);
            // 申请Device侧内存
            auto ret = aclrtMalloc(deviceAddr, size, ACL_MEM_MALLOC_HUGE_FIRST);
            // 计算连续tensor的stride
            std::vector<int64_t> strides(shape.size(), 1);
            for (int64_t i = shape.size() - 2; i >= 0; i--) {
                strides[i] = shape[i + 1] * strides[i + 1];
            }
            // 调用aclCreateTensor接口创建aclTensor
            *tensor = aclCreateTensor(shape.data(),
                shape.size(),
                dataType,
                strides.data(),
                0,
                aclFormat::ACL_FORMAT_ND,
                shape.data(),
                shape.size(),
                *deviceAddr);
            return 0;
        }

        int main()
        {
            int devID = 0;
            void *self_d = nullptr;
            void *other_d = nullptr;
            void *out_d = nullptr;
            void *outtmp_d = nullptr;
            aclTensor *self = nullptr;
            aclTensor *other = nullptr;
            aclScalar *alpha = nullptr;
            aclScalar *updatealpha = nullptr;
            aclTensor *out = nullptr;
            aclTensor *outtmp = nullptr;
            /* aclnnAdd: outtmp = self  +  other * alpha */
            float *self_h = nullptr;
            float *other_h = nullptr;
            std::vector<int64_t> shape = {4, 2};
            float *out_h = nullptr;
            float alphaValue = 1.1f;
            float updatealphaValue = 5.5f;
            uint64_t workspaceSize = 0;
            uint64_t workspaceSize1 = 0;
            uint64_t workspaceSize2 = 0;
            aclOpExecutor *executor2;
            aclOpExecutor *executor;
            aclOpExecutor *executor1;
            auto size = GetShapeSize(shape);

            // 初始化
            aclInit(NULL);
            // 指定计算设备
            aclrtSetDevice(devID);

            // 准备aclnnAdd算子的输入、输出参数
            CreateAclTensor(shape, &self_d, aclDataType::ACL_FLOAT, &self);
            CreateAclTensor(shape, &other_d, aclDataType::ACL_FLOAT, &other);
            alpha = aclCreateScalar(&alphaValue, aclDataType::ACL_FLOAT);
            updatealpha = aclCreateScalar(&updatealphaValue, aclDataType::ACL_FLOAT);
            CreateAclTensor(shape, &out_d, aclDataType::ACL_FLOAT, &out);
            CreateAclTensor(shape, &outtmp_d, aclDataType::ACL_FLOAT, &outtmp);

            // 调用aclnnAdd算子的第一段接口，获取算子计算所需的workspace大小以及包含了算子计算流程的执行器
            // 后续涉及多次调用aclnnAdd算子，此处需调用多次第一段接口，获取不同的aclOpExecutor
            // outtmp = self + alpha * other
            // 更新前：out = outtmp + alpha * other  更新后：out = outtmp + updatealpha * other
            aclnnAddGetWorkspaceSize(self, other, alpha, outtmp, &workspaceSize, &executor);
            void *workspaceAddr = nullptr;
            if (workspaceSize > 0) {
                aclrtMalloc(&workspaceAddr, workspaceSize, ACL_MEM_MALLOC_HUGE_FIRST);
            }
            // 更新前：out = outtmp + alpha * other
            aclnnAddGetWorkspaceSize(outtmp, other, alpha, out, &workspaceSize1, &executor1);
            void *workspaceAddr1 = nullptr;
            if (workspaceSize1 > 0) {
                aclrtMalloc(&workspaceAddr1, workspaceSize1, ACL_MEM_MALLOC_HUGE_FIRST);
            }
            // 更新后：out = outtmp + updatealpha * other
            aclnnAddGetWorkspaceSize(outtmp, other, updatealpha, out, &workspaceSize2, &executor2);
            void *workspaceAddr2 = nullptr;
            if (workspaceSize2 > 0) {
                aclrtMalloc(&workspaceAddr2, workspaceSize2, ACL_MEM_MALLOC_HUGE_FIRST);
            }

            // 使用aclrtMallocHost申请锁页内存
            aclrtMallocHost((void **)&self_h, size * sizeof(float));
            aclrtMallocHost((void **)&other_h, size * sizeof(float));
            aclrtMallocHost((void **)&out_h, size * sizeof(float));
            for (int i = 0; i < 8; i++) {
                self_h[i] = static_cast<float>(0);
                other_h[i] = static_cast<float>(1);
                out_h[i] = static_cast<float>(0);
            }

            aclmdlRI modelRI;
            aclrtStream stream1;
            aclrtCreateStream(&stream1);
            aclrtEvent event;

            // 创建可复用的同步Event
            aclrtCreateEventExWithFlag(&event, ACL_EVENT_SYNC);

            // ========开始捕获任务========
            aclmdlRICaptureBegin(stream1, ACL_MODEL_RI_CAPTURE_MODE_GLOBAL);
            // 异步拷贝，将aclnnAdd算子self输入的数据从Host侧传到Device侧
            aclrtMemcpyAsync(self_d, size * sizeof(float), self_h, size * sizeof(float), ACL_MEMCPY_HOST_TO_DEVICE, stream1);
            // 异步拷贝，将aclnnAdd算子other输入的数据从Host侧传到Device侧
            aclrtMemcpyAsync(other_d, size * sizeof(float), other_h, size * sizeof(float), ACL_MEMCPY_HOST_TO_DEVICE, stream1);
            // 执行aclnnAdd算子
            aclnnAdd(workspaceAddr, workspaceSize, executor, stream1);
            // 在主流stream1上，下发一个Event Wait任务，等待更新任务完成
            aclrtStreamWaitEventWithFlag(stream1, event, 0U, ACL_EVENT_WAIT_EXTERNAL);
            aclrtTaskGrp handle;
            // 标记要更新的任务
            aclmdlRICaptureTaskGrpBegin(stream1);
            aclnnAdd(workspaceAddr1, workspaceSize1, executor1, stream1);
            aclmdlRICaptureTaskGrpEnd(stream1, &handle);
            // 异步拷贝，将算子输出数据从Device侧传回Host侧
            aclrtMemcpyAsync(out_h, size * sizeof(float), out_d, size * sizeof(float), ACL_MEMCPY_DEVICE_TO_HOST, stream1);
            // ========结束捕获任务========
            aclmdlRICaptureEnd(stream1, &modelRI);

            aclrtStream updateStream;
            aclrtCreateStream(&updateStream);

            for (int i = 0; i < 2; i++) {
                ACL_LOG("execute model, loop: %d", i);
                aclmdlRIExecuteAsync(modelRI, stream1);
                // 开始更新任务，将aclnnAdd算子的alpha参数更新为updatealpha
                aclmdlRICaptureTaskUpdateBegin(updateStream, handle);
                if (i == 1) {
                    aclnnAdd(workspaceAddr2, workspaceSize2, executor2, updateStream);
                    ACL_LOG("update alpha value of aclnnAdd");
                }
                aclmdlRICaptureTaskUpdateEnd(updateStream);
                // 更新任务之后，在updateStream上，下发Event Record任务，用于通知主流stream1继续执行Event Wait之后的任务
                aclrtRecordEvent(event, updateStream);
                aclrtSynchronizeStream(updateStream);
                aclrtSynchronizeStream(stream1);
                ACL_LOG("%f %f %f %f %f %f %f %f\n",
                    out_h[0],
                    out_h[1],
                    out_h[2],
                    out_h[3],
                    out_h[4],
                    out_h[5],
                    out_h[6],
                    out_h[7]);
            }

            // 释放资源
            aclmdlRIDestroy(modelRI);
            aclDestroyTensor(self);
            aclDestroyTensor(other);
            aclDestroyTensor(out);
            aclDestroyTensor(outtmp);
            aclDestroyScalar(alpha);
            aclDestroyScalar(updatealpha);
            aclrtFree(self_d);
            aclrtFree(other_d);
            aclrtFree(out_d);
            aclrtFree(outtmp_d);
            aclrtDestroyStream(stream1);
            aclrtDestroyStream(updateStream);
            aclrtDestroyEvent(event);
            if (workspaceAddr != nullptr) {
                aclrtFree(workspaceAddr);
            }
            if (workspaceAddr1 != nullptr) {
                aclrtFree(workspaceAddr1);
            }
            if (workspaceAddr2 != nullptr) {
                aclrtFree(workspaceAddr2);
            }
            // 释放计算设备的资源
            aclrtResetDevice(devID);
            // 去初始化
            aclFinalize();
        }

        ```
