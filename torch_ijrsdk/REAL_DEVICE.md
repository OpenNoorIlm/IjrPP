# The real ijrsdk device (PrivateUse1 backend)

`device.py` implements `ijrsdk` as a Python wrapper subclass.  Its own report
concluded that a wrapper cannot be a real device: a `PrivateUse1` backend
needs C++ pieces that pure Python cannot register - an allocator, a
`DeviceGuardImplInterface` and aten kernels for tensor creation.  This is
that layer, plus a Python module that wires it up.

## Verdict

Judged against the current SDK and hardware, not against what a CUDA-class
backend would be.

| item | verdict | evidence / what is left |
| --- | --- | --- |
| a real `PrivateUse1` device | **complete** | allocator, device guard, hooks, generator, `empty`/`as_strided`/`_copy_from`/`resize_`; `test_creation`, `test_views`, `test_copy_from_and_resize`, `test_resize` |
| aten kernel coverage | **complete for the bridge's op set** | every op `torch_ext` exports is mapped to a C++ PrivateUse1 kernel (`test_aten_coverage`); `_copy_from_and_resize` and the RNG stay Python glue; unregistered ops use the fallback |
| dtypes | **complete** for f32/f64/f16/bf16 | half computes in f32 with the dtype kept end to end (`test_half_dtypes`, `test_float64`); no native half kernels - SDK-side |
| autograd | **complete** | normal PyTorch autograd above the kernels; gradients checked against CPU for f32, f64 and half |
| device RNG | **complete for the device generator** | seed, state round-trip, independence from the CPU generator (`test_device_rng`); `torch.manual_seed` does not seed the device - documented |
| view aliasing | **complete except dtype-reinterpreting views** | see "Fallback view aliasing" |
| performance, torch layer | **complete** | C++ kernels plus the bulk ABI: small ops 8-13 us, large elementwise 6.6-15.8x faster than before the bulk path |
| GPU backend | **complete inside the SDK's envelope** | correct at every size thanks to the envelope guards; real GPU memory and bigger GPU kernels are SDK/hardware work |
| f64 | **complete, CPU kernels only** | correct everywhere; the AMD backend has no f64 kernels yet |
| nn layers and demos | **complete** | `nn.Linear`/`MLP`, train/adam demos, attention demo checked against aten |
| real training | **complete** | a full MLP + `CrossEntropyLoss` + Adam run on the device matches cpu at every step (gradients, loss curve, final parameters, 100% accuracy) - `test_training` |
| training-loss kernels | **complete** | `_log_softmax`(+backward, any dimension), comparisons, where/select, gather and `nll_loss`/`nll_loss2d`/`nll_loss_nd` forward/backward with or without a `weight` tensor are native for f32, f64 and half (`test_loss_ops`) |
| optimizer kernels | **complete for Adam** | `threshold_backward` (+`grad_input`) and the in-place `add_`/`mul_`/`div_`/`addcmul_`/`addcdiv_`/`lerp_` are native (f32/f64 direct, half converts back), so an Adam step is all device kernels (`test_inplace_ops`, `test_training`) |
| matmul speed | **out of scope** | kernel-bound in the SDK (16.7M inner iterations at 256x256); borrowing its inputs measured no gain |

Out of scope here because they are SDK-side or hardware-side: matmul kernel
speed, real GPU memory, AMD f64 kernels, native half kernels, and a larger GPU
compute envelope.

## Files

| file | what it is |
| --- | --- |
| `csrc/ijr_device.cpp` | PyTorch C++ extension: `c10::Allocator`, `DeviceGuardImplInterface`, `PrivateUse1HooksInterface`, `GeneratorImpl`, the glue kernels (`empty.memory_format`, `empty_strided`, `as_strided`, `_copy_from`, `resize_`) and the compute kernels (add, sub, mul, div, mul.Scalar, relu, sqrt, exp, neg, log, abs, tanh, sigmoid, maximum, minimum, clamp, sum, _softmax, dot, mm, mv, lt/le/gt/ge/eq/ne, where, _log_softmax, _log_softmax_backward_data, nll_loss_forward, nll_loss_backward, nll_loss2d_forward, nll_loss2d_backward, threshold_backward (+grad_input), add_/mul_/div_ (+div_ rounding modes), addcmul_, addcdiv_, lerp_) |
| `real_device.py` | loads the extension (`torch.utils.cpp_extension.load`), renames PrivateUse1 to `ijrsdk`, registers `torch.ijrsdk`, registers the IjrSDK-backed aten kernels and a generic fallback |
| `test_real_device.py` | the test (`make torch-real-device-test`) |
| `bench_real_device.py` | device vs cpu timings (`python -m torch_ijrsdk.bench_real_device`) |
| `attention_demo.py` | attention forward/backward through the op sets, checked against aten (`make torch-attention-demo`) |

## What the C++ layer registers

* **Allocator** (`IjrAllocator`): registered with `c10::SetAllocator(
  DeviceType::PrivateUse1, ...)`.  It hands out 64-byte aligned host memory,
  because IjrSDK's GPU path is driver-level and does not expose device memory
  to the host yet.  `torch.empty(2, 3, device="ijrsdk")` therefore gets a real,
  non-zero `data_ptr()`.
* **Device guard** (`IjrDeviceGuardImpl`): `C10_REGISTER_GUARD_IMPL(PrivateUse1,
  ...)`; one device (index 0), one default stream.
* **Hooks** (`IjrHooks`): `at::RegisterPrivateUse1HooksInterface` - the
  autograd engine and `torch.Generator` consult it; it supplies the default
  and new device generators.
* **Generator** (`IjrGeneratorImpl`): a `c10::GeneratorImpl` over
  `std::mt19937_64`.  The RNG state belongs to the device backend (it is *not*
  the CPU generator): it is seeded through `torch.ijrsdk.manual_seed_all`,
  saved/restored through `torch.ijrsdk.get_rng_state`/`set_rng_state`, and
  consumed by `aten::uniform_`/`aten::normal_` kernels.  The engine runs on the
  host for now - IjrSDK has no device-side RNG to call - but the state is
  per-device and independent of the CPU one.
* **Kernels**: `empty.memory_format` and `empty_strided` (via
  `at::detail::empty_generic_symint` / `empty_strided_symint_generic`),
  `as_strided` (views share storage; a missing `storage_offset` keeps the
  input's, like ATen, so views of a slice stay correct), `_copy_from`
  (cpu <-> device copies, which `clone`, `copy_`, `.to()` and `.cpu()` funnel
  into) and `resize_`
  (reallocates through the device allocator; same-shape calls keep strides
  like ATen).
* **Compute kernels**: `add.Tensor`, `sub.Tensor`, `mul.Tensor`,
  `div.Tensor`, `mul.Scalar`, `relu`, `sqrt`, `exp`, `neg`, `log`, `abs`,
  `tanh`, `sigmoid`, `maximum`, `minimum`, `clamp`, `sum`, `_softmax`, `dot`,
  `mm` and `mv` are C++ functions that call the `ijrsdk_*` C ABI directly
  (`clamp` composes the `maximum`/`minimum` kernels; the
  extension links `libijrsdk.so`).  The call is dispatcher -> C++ -> IjrSDK,
  with no Python hop.  They cover f32/f64, the half dtypes (computed in f32),
  broadcasting, and the same cpu-alias stopgap for anything the C ABI cannot
  express (another dtype, a mixed device, `alpha != 1`, a reduction dtype).
  The extension keeps per-op counters (`route_counts()` / `reset_routes()` in
  `real_device.py`) for the tests.
* **Training-loss kernels**: `lt/le/gt/ge/eq/ne.Tensor`, `where.self` (and
  the two scalar forms), `_log_softmax`, `_log_softmax_backward_data`,
  `nll_loss_forward`, `nll_loss_backward`, `nll_loss2d_forward` and
  `nll_loss2d_backward` are PrivateUse1 kernels too, so `CrossEntropyLoss`
  (forward and backward) runs on the device instead of the fallback.  They
  are backed by IjrSDK entries - `ijrsdk_cmp`, `ijrsdk_select`,
  `ijrsdk_log_softmax`, `ijrsdk_log_softmax_backward`, `ijrsdk_gather1` and
  `ijrsdk_gather_vec` and their f64 twins (ABI 7, in `bridge.ijr`),
  implemented as `Device`/`Device64` kernels in `sdk/sdk.ijr`.  `log_softmax` is the stable
  `x - max - log(sum(exp(x - max)))`; for any dimension the tensor is moved
  so that `dim` is last, the rows x cols kernel runs, and the shape is moved
  back (the move is a view or a copy, the compute is the kernel).
  `nll_loss` is built from gather-by-index, comparison, select and the
  existing sum/neg/scale kernels, and its backward from the one-hot (`eq`)
  and `where` kernels; a `weight` tensor is gathered per row and folded into
  the loss and gradient.  `nll_loss2d` reshapes `[N, C, H, W]` to
  `[N*H*W, C]` and reuses the same kernels.  The
  comparison/select/gather/log-softmax entries run on the CPU kernels: the
  AMD GPU path is a wave prototype whose `$kernel` -> ISA lowering
  (`sdk/gen_kernels.ijr`, `matchKernel`/`matchSoftmax`/`matchReduce` in
  `src/codegen/codegen.cpp`) only emits a fixed op set - arithmetic, relu,
  exp/log/sqrt/abs/tanh/sigmoid, floor/ceil/round, lane ops, softmax,
  reductions and matmul.  A comparison used as a value, or a select over
  three arrays, is not one of those patterns, and the dispatch machinery
  passes only two input buffers (`select` needs cond, a and b).  `gather`
  needs a data-dependent load address, which the lowering cannot express,
  and `log_softmax` needs a per-row max + logsumexp reduction (and two
  scalars, rows and cols, where a kernel gets one) that `matchSoftmax` does
  not match; its backward has two inputs.  Giving them shaders is compiler
  work in `codegen.cpp`, not a bridge change.  The memory is host memory,
  so the caller's buffers are still used in place.
* **Optimizer kernels**: `threshold_backward` (relu backward: `cmp` + `select`)
  and the in-place `add_`/`mul_`/`div_` (`Tensor` and `Scalar`), `addcmul_`,
  `addcdiv_` and `lerp_` write the SDK result back into the tensor's own
  storage, so Adam's whole update is device kernels.  `addcmul_`/`addcdiv_`
  take tensor operands and a scalar `value` - that is the only aten overload
  (`addcmul_.Scalar` does not exist; the only aten ops named
  `_foreach_addcmul_.Scalar`/`_foreach_addcdiv_.Scalar` decompose into these
  and route here), while `lerp_` has both the Tensor and Scalar weight
  overloads.
  They are native for a contiguous f32/f64 tensor; half converts back and
  stays on the fallback.  A python-number operand (`add_(eps)`) is promoted
  to a device constant first.
* **Bulk dispatch**: `ijrsdk_bulk(kind, float* a, float* b, float* c, n)` and
  `ijrsdk_bulk_f64(kind, double* a, double* b, double* c, n)` in `bridge.ijr`
  run the same ops on *borrowed views* of the caller's buffers
  (`Tensor::borrow` / `Tensor64::borrow`, no-copy factories in
  `sdk/sdk.ijr`) instead of copying them into an owned tensor and the result
  back out.  The C++ kernels use them for every f32/f64 op with a bulk kind
  (half rides the f32 path through its f32 copy); the f32 GPU branch
  dispatches from the raw pointers through `GpuMapUserptr` when the op fits
  the GPU envelope (the f64 backend is CPU-only).

## What the Python layer registers

`torch.utils.rename_privateuse1_backend("ijrsdk")`, a `torch.ijrsdk` device
module (`is_available`, `device_count`, `current_device`,
`manual_seed_all`, `get_rng_state`, `set_rng_state`, `set_backend`,
`backend`, `backend_name`, ...), and the two `aten` kernels that are not
compute: `_copy_from_and_resize` (the out=/resize glue) and `uniform_` /
`normal_` (the device RNG, whose state lives in the C++ generator).  Every
compute op of `torch_ext.py` is a C++ kernel now.

`torch.ijrsdk.set_backend("gpu")` (or `"cpu"`) selects IjrSDK's compute
backend: it only changes the kernels `libijrsdk.so` runs internally (the
bridge picks the CPU or the AMD GPU `Device`), while the device's tensors,
allocator and every PrivateUse1 kernel stay exactly the same - the C ABI does
not change.  `torch.ijrsdk.backend()` returns 0/1 and `backend_name()`
`"cpu"`/`"gpu"`.  `"gpu"` needs a usable AMD GPU (`/dev/dri`); ops raise
RuntimeError if it is not there.  The f64 bridge entry points are unaffected:
they run on `Device64`, which is CPU-only.

| torch_ext op | aten kernel | IjrSDK entry point (f32 / f64) |
| --- | --- | --- |
| `matmul` | `mm`, `mv` | `ijrsdk_matmul` / `ijrsdk_matmul_f64` |
| `vecadd` | `add.Tensor` | `ijrsdk_vecadd` / `ijrsdk_vecadd_f64` |
| `mul` | `mul.Tensor` | `ijrsdk_mul` / `ijrsdk_mul_f64` |
| `sub` | `sub.Tensor` | `ijrsdk_sub` / `ijrsdk_sub_f64` |
| `div` | `div.Tensor` | `ijrsdk_div` / `ijrsdk_div_f64` |
| `sqrt` | `sqrt` | `ijrsdk_sqrt` / `ijrsdk_sqrt_f64` |
| `exp` | `exp` | `ijrsdk_exp` / `ijrsdk_exp_f64` |
| `neg` | `neg` | `ijrsdk_neg` / `ijrsdk_neg_f64` |
| `relu` | `relu` | `ijrsdk_relu` / `ijrsdk_relu_f64` |
| `log` | `log` | `ijrsdk_log` / `ijrsdk_log_f64` |
| `sum` | `sum` | `ijrsdk_sum` / `ijrsdk_sum_f64` |
| `softmax` | `_softmax` | `ijrsdk_softmax` / `ijrsdk_softmax_f64` |
| `dot` | `dot` | `ijrsdk_dot` / `ijrsdk_dot_f64` |
| `abs` | `abs` | `ijrsdk_abs` / `ijrsdk_abs_f64` |
| `max` | `maximum` | `ijrsdk_max` / `ijrsdk_max_f64` |
| `min` | `minimum` | `ijrsdk_min` / `ijrsdk_min_f64` |
| `scale` | `mul.Scalar` | `ijrsdk_scale` / `ijrsdk_scale_f64` |
| `tanh` | `tanh` | `ijrsdk_tanh` (f32 only) |
| `sigmoid` | `sigmoid` | `ijrsdk_sigmoid` (f32 only) |

The op -> aten mapping is `real_device.IJRSDK_ATEN_COVERAGE`, and
`test_aten_coverage` checks it against `torch_ext.OPS` (every exported op is
mapped) and against the dispatcher (every mapped aten kernel has a
PrivateUse1 implementation).

`matmul` and `softmax.int` are CompositeImplicitAutograd and are deliberately
not overridden: their decomposition *is* their autograd formula, so the
IjrSDK routing lives on their primitives (`mm`, `mv`, `_softmax`).

The bridge exports f64 entry points for every op above except `tanh` and
`sigmoid` (`*_f64`, ABI 4), so float64 tensors are routed through IjrSDK
exactly like float32 ones.  `Device64` has no f64 tanh/sigmoid kernels, so
those two stay float32-only in the bridge; float64 tensors still work for them
through the generic fallback.

`float16` and `bfloat16` are supported too: IjrSDK has no half kernels, so the
kernel converts the operands to float32, runs the f32 entry point and converts
the result back (the same in `torch_ext`).  The dtype is preserved end to end
- including autograd, which saves the original half tensors and returns half
gradients - and every op above is routed this way; the generic fallback also
handles half tensors (ATen has half CPU kernels).  The extra cast costs two
copies per op, so half precision is about convenience and memory, not speed.

The kernels write straight into the device tensor's memory (the pointers go to
`libijrsdk.so`), and autograd is the normal PyTorch autograd above them - the
backward graph redispatches into the same kernels.

Every other aten op falls through to a fallback that runs the CPU kernel on a
zero-copy CPU alias of the device memory (the memory is host memory today) and
gives the result its device identity back.  For a view output the fallback
returns a view of the original device tensor instead of a copy, so aliasing is
preserved (see below).  This keeps the device usable while it has no native
kernel set - it is a stopgap, not a backend.

## What works

Verified by `make torch-real-device-test` (torch 2.15.0+cpu, Python 3.14):

```
ok  test_creation        # torch.empty(2, 3, device="ijrsdk"): ijrsdk:0, data_ptr != 0,
                         #   empty_strided, dtype, distinct allocations
ok  test_fill            # fill_, zero_, torch.ones
ok  test_ijrsdk_matmul    # mm routed to ijrsdk_matmul (route counters), correct values,
                         #   non-contiguous operands materialized first
ok  test_ijrsdk_add      # add routed to ijrsdk_vecadd, broadcasting
ok  test_autograd        # matmul/elementwise grads match CPU autograd, .grad on device
ok  test_cpu_roundtrip   # .cpu() / .to() both ways, grad through the cpu copy
ok  test_views           # t() shares storage, contiguous() of a view
ok  test_fallback_views  # view() through the fallback aliases the base tensor
ok  test_copy_from_and_resize  # device tensor resized and filled from cpu, and back
ok  test_resize          # same-shape resize_ keeps strides, new shape is contiguous
ok  test_device_rng      # device generator: seed, state round-trip, independence
                         #   from CPU RNG, explicit torch.Generator(device="ijrsdk")
ok  test_float64         # every bridge op with an f64 export routed to *_f64
                         #   (route counters), correct values, f64 autograd
ok  test_half_dtypes     # float16/bfloat16: routed through the f32 kernels,
                         #   dtype kept for values, sums and autograd grads
ok  test_training        # a full MLP + CrossEntropyLoss + Adam run on the
                         #   device matches cpu at every step (gradients,
                         #   losses, final parameters, 100% accuracy), with
                         #   gradient clipping through the native clamp kernel
ok  test_loss_ops        # comparisons, where/select, log_softmax (fwd+bwd, any
                         #   dim, f32/f64/half) and nll_loss/nll_loss2d/
                         #   nll_loss_nd (all reductions, ignore_index,
                         #   weight), values and grads against cpu and the
                         #   native route counters; div_ rounding modes and
                         #   threshold_backward.grad_input
ok  test_inplace_ops     # add_/mul_/div_ (tensor and scalar, half too),
                         #   addcmul_, addcdiv_, lerp_ (tensor and scalar),
                         #   broadcasting; an Adam step matches cpu and
                         #   routes in place
ok  test_aten_coverage   # every op the extension exports is mapped to an aten
                         #   kernel that has a PrivateUse1 implementation
ok  test_gpu_backend     # IjrSDK gpu backend: matmul/elementwise/softmax values
                         #   and autograd still match cpu, ops still routed;
                         #   skipped when /dev/dri is missing
```

### Training routes and numbers

The C++ route counters for one training step of `test_training` (MLP +
`CrossEntropyLoss` + Adam), i.e. how many calls reached a native PrivateUse1
kernel instead of the fallback:

| kernel | per step | kernel | per step |
| --- | --- | --- | --- |
| `matmul` | 3 | `add_` | 4 |
| `relu` / `threshold_backward` | 1 / 1 | `mul_` | 4 |
| `log_softmax` / `_bwd` | 1 / 1 | `div_` | 4 |
| `gather` | 1 | `addcmul_` | 4 |
| `cmp` | 4 | `addcdiv_` | 4 |
| `select` | 5 | `lerp_` | 4 |
| `sum` | 2 | `mul` / `div` | 5 / 5 |
| `sub` | 4 | `scale` | 13 |
| `neg` | 1 | `sqrt` | 4 |

Accuracy against the cpu run: loss 1.624794 -> 0.006414 on both (max loss
diff 2.4e-07), final parameters max diff 2.1e-07, 100% accuracy on both.

The loss kernels, against the cpu result:

| check | f32 | f64 | half |
| --- | --- | --- | --- |
| `log_softmax` (any dim) | 4.8e-07 | 0 | 0 - 2.0e-03 |
| `log_softmax` backward | 3.3e-07 | 0 | - |
| `nll_loss` / `nll_loss2d`, all reductions, +/- weight | 0 | 0 | 0 (weighted mean grad 6.1e-05) |
| `nll_loss_nd` (3-D) | 1.2e-07 | - | - |

Half computes in f32 and converts back, so its error is half's own rounding.
The `div_` rounding-mode kernels (`trunc`/`floor`) are native too - the
quotient runs through the bulk div kernel and the rounding through the
floor/trunc bulk kinds (16-19, ABI 8) - and `threshold_backward.grad_input`
matches cpu.

Beyond the test: `nn.Linear` forward/backward, SGD and Adam updates match the
CPU bit for bit (same seed), `max`/`min`/`sort`, `cat`, `view`/`reshape`/
slicing, `torch.arange`, `.to(dtype)`, and `torch.tensor(..., device="ijrsdk")`
all work.

## Performance (honest numbers)

`python -m torch_ijrsdk.bench_real_device`, best of 10 after warmup (best of
200 for the small rows), on this machine (AMD Ryzen laptop with its AMD GPU,
torch 2.15 CPU build).  `device` is the ijrsdk device, timed with both IjrSDK
backends:

| op | cpu | device (IjrSDK cpu) | device (IjrSDK gpu) |
| --- | --- | --- | --- |
| matmul f32 256x256 | 0.280 ms | 52.108 ms | 52.008 ms |
| matmul f64 128x128 | 0.113 ms | 6.789 ms | 6.795 ms |
| add f32 256k | 0.033 ms | 0.828 ms | 0.795 ms |
| mul f32 256k | 0.033 ms | 2.867 ms | 2.850 ms |
| relu f32 256k | 0.033 ms | 0.572 ms | 0.572 ms |
| exp f32 256k | 0.185 ms | 20.484 ms | 20.500 ms |
| dot f32 256k | 0.023 ms | 0.480 ms | 0.476 ms |
| sum f32 256k | 0.025 ms | 0.472 ms | 0.473 ms |
| add f32 1k | 0.005 ms | 0.012 ms | 0.012 ms |
| relu f32 1k | 0.005 ms | 0.008 ms | 0.008 ms |
| add f64 64k | 0.032 ms | 0.253 ms | 0.252 ms |

Across these rows the device path is 8-190x slower than ATen's vectorized CPU
kernels: the elementwise f32/f64 ops and reductions are now within one order
of magnitude, while `matmul` and `exp` are still 100x+ because their SDK
kernels dominate (see below).  The 1k rows are only ~2x.  The GPU backend does
not change any of that yet.

### The torch-layer dispatch cost

The compute kernels `add`, `sub`, `mul`, `div`, `relu`, `sqrt`, `exp`, `neg`,
`mm` and `mv` were Python functions registered on PrivateUse1: every call
paid PyTorch's Python-kernel dispatch plus a `ctypes` round trip before
IjrSDK ran.  They are now C++ functions in the extension (`add_tensor`,
`sdk_binary`, ... in `csrc/ijr_device.cpp`) that call the `ijrsdk_*` C ABI on
the device storage directly - the extension links `libijrsdk.so`, so there is
no ctypes and no Python in the path.  The remaining ops stay Python.

Small rows, best of 200 (device, IjrSDK cpu backend), before -> after:

| op | Python kernel | C++ kernel |
| --- | --- | --- |
| add f32 16 | 20 us | 9 us |
| relu f32 16 | 17 us | 7 us |
| add f32 256 | 21 us | 9 us |
| relu f32 256 | 17 us | 7 us |
| add f32 1k | 22 us | 13 us |
| relu f32 1k | 21 us | 10 us |

That is 2-3x on small tensors.  The large rows do not move: >97% of their
time is the SDK's own kernel (a direct bridge call and the full op agree to
within 3% on the same buffers), which is why the large rows above are
unchanged.  What is left is the dispatcher -> C++ entry (~2-5 us) and then
IjrSDK.

The rest of the Python kernels (`log`, `abs`, `tanh`, `sigmoid`, `maximum`,
`minimum`, `sum`, `_softmax`, `dot`, `scale`) moved the same way afterwards.
256 elements, same script before/after:

| op | Python kernel | C++ kernel |
| --- | --- | --- |
| log | 36 us | 18 us |
| abs | 26 us | 9 us |
| tanh | 41 us | 31 us |
| sigmoid | 41 us | 30 us |
| maximum | 29 us | 10 us |
| minimum | 29 us | 10 us |
| sum | 45 us | 6 us |
| softmax | 60 us | 49 us |
| dot | 49 us | 9 us |
| scale | 16 us | 15 us |

The cheap kernels gain the most (abs/max/min/sum/dot 3-5x).  `tanh`,
`sigmoid` and `softmax` move least because their IjrSDK kernels dominate:
a direct C ABI call on the same 256 elements already costs 28.6, 28.0 and
32.7 us - the Python hop was a small part there.  `scale` was already cheap
(5.1 us in the C ABI) and hardly changes.

### The copy passes (this round)

The regular C ABI entry points copy each operand into an owned `Tensor` and
copy the result back (`BridgeIn`/`BridgeOut`), so a binary op is four element
passes.  The SDK now has no-copy views (`Tensor::slice`), and `Tensor` was
extended in this worktree with `Tensor::borrow(float*, int)` (a static factory
over foreign memory, the same `view`/`base` fields `slice` uses), so
`ijrsdk_bulk` can run the kernel straight on the caller's buffers.  The C++
aten kernels call it for f32; the GPU branch still goes through
`GpuMapUserptr` from the raw pointers.

256k elements, same script, device with the IjrSDK cpu backend:

| op | owned Tensor (before) | bulk views (after) |
| --- | --- | --- |
| add | 8.78 ms | 0.83 ms |
| relu | 5.10 ms | 0.57 ms |
| dot | 6.15 ms | 0.48 ms |
| sum | 3.10 ms | 0.47 ms |
| mul | 7.63 ms | 2.87 ms |
| exp | 24.10 ms | 20.48 ms |

Add/relu/dot/sum gain 6.6-12.8x: what is left is the one kernel pass.  `exp`
gains little because `sdk_exp` per element dominates, and `mul` gains less
than `add` because its SDK kernel is slower (measured in isolation after the
change: add 0.88 ms vs mul 2.92 ms for the same 256k elements - an SDK-side
difference, both are simple loops).

The f64 entry points got the same treatment (`Tensor64::borrow`,
`ijrsdk_bulk_f64`; the AMD backend is f32-only, so they always run the CPU f64
kernels, just on borrowed views):

| op | owned Tensor (before) | bulk views (after) |
| --- | --- | --- |
| add f64 64k | 3.46 ms | 0.25 ms |
| add f64 128k | 7.39 ms | 0.50 ms |
| add f64 256k | 15.60 ms | 0.99 ms |
| sum f64 256k | 5.72 ms | 0.47 ms |

That is 12-16x: the f64 `BridgeIn64`/`BridgeOut64` loop was the most expensive
copy path.  float16/bfloat16 already ride the f32 bulk path (they are cast to
f32 buffers, then `ijrsdk_bulk` runs), so nothing extra was needed there.

Matmul was tried too (a `ijrsdk_bulk_matmul` that borrows the inputs and
copies the kernel's result once): measured 53.5 ms before vs 58.7/62.2 ms
after, i.e. no gain, so it was reverted.  Matmul is 256^3 = 16.7M inner-loop
iterations - kernel-bound, not copy-bound - so removing two input copies does
not show.

### What the GPU backend can actually compute

The AMD GPU path is a wave-based prototype, not a general compute backend:

* elementwise kernels dispatch **one wave (64 lanes)**, with no loop over the
  rest of the buffer;
* the session buffers are **4 KiB** (1024 floats), shader, inputs and output;
* matmul runs **one lane per column**, so it needs `cols <= 64`.

Measured on this machine: with the gpu backend selected, `a + b` was correct
for n <= 64 and wrong beyond (`first_bad=64`), `exp` the same, and a 256x256
matmul produced NaN.  The bridge now checks that envelope
(`BridgeGpuElt`/`BridgeGpuMatmul`/`BridgeGpuSoftmax`/`BridgeGpuReduce` in
`bridge.ijr`) and runs the CPU kernels inside the same library outside it, so
the device is always correct - but the GPU is only used for tensors of up to
64 elements (up to ~32x32 for matmul).

Inside that envelope the GPU still loses to the CPU kernels: one GPU dispatch
costs ~0.1-0.3 ms against microseconds of compute (exp 64: 0.027 ms cpu vs
0.121 ms gpu; matmul 32x32: 0.098 ms vs 0.285 ms).  Making the GPU a net win
needs SDK-side work - a grid-stride loop in the elementwise kernels, a column
loop in matmul, larger session buffers - not a torch-layer change.

### What was optimized

**The copy passes (this round).**  `Tensor64::borrow` mirrors the f32
`Tensor::borrow`, and `ijrsdk_bulk_f64` exposes it to the f64 paths of the C++
aten kernels: f64 add is 12-16x faster at 64k-256k and f64 sum 12x (the tables
are in "The copy passes" above).  Half dtypes already used the f32 bulk path.
A bulk matmul was tried, measured no gain, and was reverted.

**The f32 copy passes (previous round).**  `Tensor::borrow` in `sdk/sdk.ijr`
let the bridge run kernels on the caller's memory, and `ijrsdk_bulk` exposed
that to the C++ aten kernels: add/relu/dot/sum 6.6-12.8x faster at 256k, mul
2.7x and exp 1.2x.

**The remaining kernels (previous round).**  `log`, `abs`, `tanh`, `sigmoid`,
`maximum`, `minimum`, `sum`, `_softmax`, `dot` and `mul.Scalar` are C++
kernels too now (numbers above), so `real_device.py` keeps only the
`_copy_from_and_resize` glue and the device RNG.  `ROUTE_LOG` went away with
the last Python compute kernel; the extension's `route_counts()` is the only
routing hook now.

**The first compute kernels (previous round).**  `add`, `sub`, `mul`, `div`, `relu`,
`sqrt`, `exp`, `neg`, `mm` and `mv` moved from Python kernels to C++ ones that
call the `ijrsdk_*` C ABI directly, which removes the Python-kernel dispatch
and the ctypes round trip: 2-3x on small tensors (the table is in "The
torch-layer dispatch cost" above), unchanged on large ones because they are
SDK-bound.  The move also needed the extension to link `libijrsdk.so`
(`extra_ldflags` with an rpath), and a C++ route counter
(`route_counts`/`reset_routes`) so the tests can still see which op routed.
What remains per small op: the dispatcher and the C++ entry (~2-5 us), then
the SDK kernel.

**The torch layer (previous round).**  Profiling the routed path first: a direct
bridge call and the full aten op were timed on the same buffers, and for the
large rows they are the same number - add 256k 7.42 ms bridge vs 7.60 ms op,
matmul 256x256 39.80 vs 39.85 - i.e. >97% of the time is inside libijrsdk,
which is why the table above did not move.  What *was* left in the Python
kernel showed up on small tensors, and two things dominated it:

* `ctypes.cast(data_ptr, PF/PD)` for every operand: ~2.3 us each, three per
  binary op.  The bridge's ctypes argtypes are now `c_void_p`, so the integer
  `data_ptr()` is passed straight in (ctypes arrays still convert too);
* `torch.broadcast_tensors(a, b)` on every binary op even when the shapes
  were already equal: ~4.6 us.  It now only runs when they differ.

The bridge functions are also resolved once instead of per call.  Best of
1000 single-op timings with the same script before/after (the machine has
~10% run-to-run noise, so the after numbers are the conservative second run):

| op | before | after |
| --- | --- | --- |
| add f32 16 | 31.9 us | 19.8 us |
| add f32 256 | 33.4 us | 21.0 us |
| add f32 1k | 38.2 us | 25.4 us |
| add f32 4k | 51.5 us | 38.6 us |
| relu f32 1k | 25.2 us | 19.9 us |

That was a 25-35% cut of the per-op cost for small tensors; the large rows
were unchanged because they are the SDK's scalar kernels.  The remaining
Python-kernel dispatch has since been removed for the hot ops (this round,
above).

**The bridge (previous round).**  The bridge no longer rebuilds `Tensor`
objects element by element for the GPU path: it dispatches straight from the
caller's buffers with `GpuMapUserptr` (zero-copy GEM userptr when page
aligned, one `memcpy` otherwise).  Measured before/after with the same script (at sizes that the
GPU only partially computes, so these are path timings, not speedups of a
correct result): matmul 256x256 12.1 -> 9.3 ms, add 256k 18.2 -> 8.6 ms,
mul 256k 18.9 -> 8.5 ms, relu 256k 9.3 -> 5.6 ms, exp 256k 8.7 -> 4.7 ms.
Since the GPU computes only part of those buffers, the final numbers above
are the correct ones (CPU kernels outside the envelope).

Page-aligning the allocator for userptr pinning was tried and rejected: the
submit fails (EPERM) and the pinned path measured slower (4.2 ms vs 0.14 ms
for a 64k add).  For the large ops Python dispatch overhead is negligible
(~0.1 ms of a 9-50 ms op); it only matters for small tensors, which is what
the torch-layer work above addresses.

## Fallback view aliasing - exact behaviour

The fallback maps each device argument to a CPU alias of the same memory and
runs the CPU kernel.  When converting results back:

* **preserved**: in-place and `out=` results (the alias is mapped back to the
  original tensor object), results that are exactly an input, and view
  results that share storage with an input alias (returned as
  `original.as_strided(...)`, so the base and the view stay one memory region -
  `t.view(6).fill_(9)` changes `t`, and the version counter is shared through
  the autograd view wrapper).
* **not preserved**: a view whose dtype differs from the base (e.g.
  `t.view(torch.int32)`) is copied - values are correct but writes no longer
  reach the base; this is a deliberate guard because the device view would
  otherwise reinterpret the element layout incorrectly.
* **not preserved**: aliasing between two *outputs* that does not go through
  an input (only possible for ops that return several views of a fresh
  temporary) - each output is converted independently.
* **edge case**: if a CPU kernel *resizes* an input alias, the fallback
  resizes the original tensor and copies the data back, but views of the
  original created before that call keep pointing at the old storage.

## What is still missing

* **GPU memory.**  The allocator is host-backed even when IjrSDK runs its
  kernels on the GPU: every op stages the data host<->device inside
  libijrsdk (which is why cheap elementwise ops lose on the GPU).  When
  IjrSDK exposes amdgpu device memory (allocation + host<->device copy),
  `IjrAllocator` and the copy path are the pieces that change; dispatch,
  autograd and kernels already treat the tensor as an `ijrsdk` tensor.  The
  CPU-alias fallback and the host-side RNG engine also stop being possible
  then.
* **A native kernel set.**  Unregistered aten ops go through the CPU-alias
  fallback (correct values, but it copies).  Every compute op the bridge
  exports is a C++ kernel now; what remains is that fallback, plus the SDK
  kernels themselves.
* **Matmul on the bulk path.**  Matmul was measured to gain nothing from
  borrowing its inputs: it is kernel-bound (16.7M inner iterations at
  256x256), not copy-bound.  A faster matmul kernel is SDK-side work.
* **Native half kernels.**  float16/bfloat16 run as convert-to-f32, kernel,
  convert-back.  Values are at least as accurate as ATen's half kernels (the
  accumulation is f32) but not bit-identical, and the two casts per op cost
  time and a temporary.
* **f64 acceleration.**  The bridge's `*_f64` entry points run on the CPU
  `Device64` kernels (IjrSDK's AMD backend for f64 is being brought up
  separately), so double tensors are correct but not GPU-accelerated.
  `tanh`/`sigmoid` have no f64 SDK kernel at all and use the generic fallback
  in f64.
* **`torch.manual_seed` does not seed the device** (use
  `torch.ijrsdk.manual_seed_all`); the device RNG engine is host-side.
* **Non-contiguous random fills** (`uniform_`/`normal_` on a non-contiguous
  tensor) go through the CPU fallback with a CPU generator.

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
