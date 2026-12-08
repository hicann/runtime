# host_register

This directory focuses on topics related to Host memory registration, page locking, and high-performance data transfer.

## Sample List

- [0_simple_zero_copy](./0_simple_zero_copy/README_en.md): Performs and verifies single-Device vector addition through mapped host memory.
- [1_registered_batch_add](./1_registered_batch_add/README_en.md): Registers Host buffers once, processes and verifies two batches, and unregisters the buffers.

## Key Points

- Usage of registered memory on the Host side.
- Considerations when working with asynchronous copy and stream synchronization.
- Performance optimization approaches in the Host/Device transfer path.

## Prerequisites

- [../../1_basic_features/memory/](../../1_basic_features/memory/README_en.md): Basic memory transfer samples.
- [../memory_pool/README_en.md](../memory_pool/README_en.md): Advanced memory allocation and deallocation methods.
