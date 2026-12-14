# The real ijrsdk device (PrivateUse1 backend)

`device.py` implements `ijrsdk` as a Python wrapper subclass.  Its own report
concluded that a wrapper cannot be a real device: a `PrivateUse1` backend
needs C++ pieces that pure Python cannot register - an allocator, a
`DeviceGuardImplInterface` and aten kernels for tensor creation.  This is
that layer, plus a Python module that wires it up.

## Files

| file | what it is |
| --- | --- |
| `csrc/ijr_device.cpp` | C++17/C++20 PyTorch extension: `c10::Allocator`, `DeviceGuardImplInterface`, `PrivateUse1HooksInterface`, `empty.memory_format`, `empty_strided`, `as_strided`, `_copy_from` |
| `real_device.py` | loads the extension (`torch.utils.cpp_extension.load`), renames PrivateUse1 to `ijrsdk`, registers `torch.ijrsdk`, registers the IjrSDK-backed aten kernels and a generic fallback |
| `test_real_device.py` | the test (`make torch-real-device-test`) |

## What the C++ layer registers

* **Allocator** (`IjrAllocator`): registered with `c10::SetAllocator(
  DeviceType::PrivateUse1, ...)`.  It hands out host memory (`malloc`), because
  IjrSDK's GPU path is driver-level and does not expose device memory to the
  host yet.  `torch.empty(2, 3, device="ijrsdk")` therefore gets a real,
  non-zero `data_ptr()`.
* **Device guard** (`IjrDeviceGuardImpl`): `C10_REGISTER_GUARD_IMPL(PrivateUse1,
  ...)`; one device (index 0), one default stream.
* **Hooks** (`IjrHooks`): `at::RegisterPrivateUse1HooksInterface` - the
  autograd engine refuses to run without it.
* **Kernels**: `empty.memory_format` and `empty_strided` (via
  `at::detail::empty_generic_symint` / `empty_strided_symint_generic`), plus
  `as_strided` (views share storage) and `_copy_from` (cpu <-> device copies,
  which is what `clone`, `copy_`, `.to()` and `.cpu()` funnel into).

## What the Python layer registers

`torch.utils.rename_privateuse1_backend("ijrsdk")`, a `torch.ijrsdk` device
module (`is_available`, `device_count`, `current_device`, ...), and
`aten` kernels for the ops of `torch_ext.py`:

| torch_ext op | aten kernel | IjrSDK entry point |
| --- | --- | --- |
| `matmul` | `mm`, `matmul` | `ijrsdk_matmul` |
| `vecadd` | `add.Tensor` | `ijrsdk_vecadd` |
| `mul` | `mul.Tensor` | `ijrsdk_mul` |
| `sub` | `sub.Tensor` | `ijrsdk_sub` |
| `div` | `div.Tensor` | `ijrsdk_div` |
| `neg` | `neg` | `ijrsdk_neg` |
| `exp` | `exp` | `ijrsdk_exp` |
| `sqrt` | `sqrt` | `ijrsdk_sqrt` |
| `log` | `log` | `ijrsdk_log` |
| `relu` | `relu` | `ijrsdk_relu` |
| `sum` | `sum` | `ijrsdk_sum` |
| `softmax` | `softmax.int` | `ijrsdk_softmax` |
| `dot` | `dot` | `ijrsdk_dot` |

`scale` has no aten equivalent and stays a `torch.ops.torch_ijrsdk` op.

The kernels write straight into the device tensor's memory (the pointers go to
`libijrsdk.so`), and autograd is the normal PyTorch autograd above them - the
backward graph redispatches into the same kernels.

Every other aten op falls through to a fallback that runs the CPU kernel on a
zero-copy CPU alias of the device memory (the memory is host memory today) and
copies the result back to the device.  This keeps the device usable while it
has no native kernel set - it is a stopgap, not a backend.

## What works

Verified by `make torch-real-device-test` (torch 2.15.0+cpu, Python 3.14):

```
ok  test_creation        # torch.empty(2, 3, device="ijrsdk"): ijrsdk:0, data_ptr != 0,
                         #   empty_strided, dtype, distinct allocations
ok  test_fill            # fill_, zero_, torch.ones
ok  test_ijrsdk_matmul    # mm routed to ijrsdk_matmul (ROUTE_LOG), correct values,
                         #   non-contiguous operands materialized first
ok  test_ijrsdk_add      # add routed to ijrsdk_vecadd, broadcasting
ok  test_autograd        # matmul/elementwise grads match CPU autograd, .grad on device
ok  test_cpu_roundtrip   # .cpu() / .to() both ways, grad through the cpu copy
ok  test_views           # t() shares storage, contiguous() of a view
```

Beyond the test: `nn.Linear` forward/backward, SGD and Adam updates match the CPU
bit for bit (same seed), `max`/`min`/`sort`, `cat`, `view`/`reshape`/slicing,
`torch.arange`, `.to(dtype)`, and `torch.tensor(..., device="ijrsdk")` all work.

## What is still missing

* **GPU memory.**  The allocator is host-backed.  When IjrSDK exposes
  amdgpu device memory (allocation + host<->device copy), `IjrAllocator` is the
  only piece that changes: allocate device memory, and the `_copy_from`
  kernel / fallback CPU alias become real transfers.  Everything else
  (dispatch, autograd, kernels) already treats the tensor as an `ijrsdk`
  tensor.
* **A native kernel set.**  Unregistered aten ops go through the CPU-alias
  fallback (correct values, but it copies and cannot preserve view aliasing
  between fallback outputs and their inputs).  Registering more kernels - in
  C++ or by extending the `_KERNELS` table - removes ops from that path.
* **Composite-implicit ops** (`matmul`, `softmax.int`, ...) are deliberately
  not overridden: their decomposition is their autograd formula.  Their
  primitives (`mm`, `mv`, `_softmax`, ...) are the IjrSDK-backed kernels.
* **Device generators.**  `torch.randn(..., device="ijrsdk")` happens to work
  through the fallback today, but a proper `GeneratorImpl` for PrivateUse1 is
  not registered, so RNG state is really CPU state.
* **`_copy_from_and_resize` / non-contiguous `resize_`** on device tensors are
  not implemented (`resize_` handles contiguous output tensors only).

## Build notes

The extension is compiled by `torch.utils.cpp_extension.load` with the
installed torch's headers and the system `g++`; pybind11 comes from
`torch/include/pybind11`, so no network access is needed.  Torch 2.15 requires
C++20 (`torch/extension.h` rejects C++17), so the extension is built as C++20
even though nothing here needs more than C++17.  Build artifacts live in the
torch extension cache (`IJRSDK_TORCH_BUILD_DIR` relocates them).

## Does it replace device.py?

It replaces its *role*: `real_device.py` is the honest backend - tensors are
real `PrivateUse1` tensors with storage and a data pointer, and ops dispatch
through libijrsdk.  `device.py` remains useful as a pure-Python reference that
needs no compiler or IjrSDK bridge.  Both claim the PrivateUse1 key, so they
cannot be imported in the same process.
