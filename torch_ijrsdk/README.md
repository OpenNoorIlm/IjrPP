# torch_ijrsdk

A PyTorch backend extension over **IjrSDK** - the AI-compute SDK written in
Ijr++ that replaces Vulkan at the API layer and drives CPUs, SIMD and AMD
GPUs directly (no Vulkan, no ROCm, no CUDA).

Torch stays Torch. The compute of selected ops is dispatched to
`libijrsdk.so`, a shared library built from `bridge.ijr` (Ijr++ source,
C ABI). Torch keeps autograd, optimizers, data loading and everything else.

```
Python / Torch  ->  torch_ijrsdk ops  ->  libijrsdk.so (Ijr)  ->  IjrSDK
                                                                  |  CPU / SIMD
                                                                  |  AMD GPU (amdgpu driver)
```

## Build

```
make torchsdk-bridge     # build libijrsdk.so and run the ctypes test
make torch-ext-test      # the Torch-side ops (needs PyTorch: .venv)
```

The library is built with:

```
./ijr-compile torch_ijrsdk/bridge.ijr -o torch_ijrsdk/libijrsdk.so \
    --module-path sdk -Xcc -fPIC -Xcc -I/usr/include/libdrm --link -shared
```

## Use

```python
import torch
import torch_ijrsdk

torch_ijrsdk.register()          # register the ops
torch_ijrsdk.set_backend(1)       # 0 = CPU (default), 1 = AMD GPU

x = torch.randn(4, 2)
w = torch.randn(2, 8, requires_grad=True)
h = torch.ops.torch_ijrsdk.relu(torch.ops.torch_ijrsdk.matmul(x, w))
h.sum().backward()
```

Or the layers:

```python
from torch_ijrsdk import nn
net = nn.MLP([2, 8, 2])
loss = torch.nn.CrossEntropyLoss()(net(x), y)
loss.backward()
```

## Ops

| op | forward | backward |
| --- | --- | --- |
| `matmul(a, b)` | IjrSDK | IjrSDK (both operands) |
| `vecadd(a, b)` | IjrSDK | trivial |
| `relu(a)` | IjrSDK | mask |
| `mul(a, b)` | IjrSDK | `g*b`, `g*a` |
| `exp(a)` | IjrSDK | `g * out` |
| `div(a, b)` | IjrSDK | in Torch |
| `neg(a)` | IjrSDK | `-g` |
| `sub(a, b)` | IjrSDK | trivial |
| `sqrt(a)` | IjrSDK | `g / (2 * out)` |
| `log(a)` | IjrSDK | `g / a` |
| `scale(a, s)` | IjrSDK | `s * g` |
| `abs(a)` | IjrSDK | `g * sign(a)` |
| `max(a, b)` | IjrSDK | mask (ties split) |
| `min(a, b)` | IjrSDK | mask (ties split) |
| `tanh(a)` | IjrSDK | `g * (1 - out^2)` |
| `sigmoid(a)` | IjrSDK | `g * out * (1 - out)` |
| `softmax(a)` | IjrSDK | in Torch |
| `dot(a, b)` | IjrSDK | `g*b`, `g*a` |
| `sum(a)` | IjrSDK | broadcast `g` |

Every op accepts float32 and float16/bfloat16 tensors. The half dtypes are
computed in float32 (convert, run the f32 kernel, convert back) and autograd
keeps the original dtype for saved tensors and gradients. `matmul`, `vecadd`,
`mul`, `sub`, `div`, `sqrt` and `exp` also accept float64 (dispatched to the
`*_f64` bridge entry points, which run the double-precision CPU kernels), as
do the other ops with an f64 export; `tanh`/`sigmoid` have no f64 kernel. A
mix of dtypes is refused. Any other dtype raises `TypeError` (the bridge ABI
is typed `float*`/`double*`, so silently reinterpreting bytes is never done).

## The real device

`torch_ijrsdk.real_device` makes `ijrsdk` a real `PrivateUse1` device: a C++
extension provides the allocator, device guard, generator and the aten
kernels - the compute kernels call the IjrSDK C ABI directly, with the glue
kernels and a generic fallback for everything else.  `torch.ijrsdk` is the
device module (`set_backend`, `manual_seed_all`, `get_rng_state`, ...).  See
`REAL_DEVICE.md` for the design, the measurements and the detailed verdict.

```
make torch-real-device-test    # the device test
make torch-attention-demo      # attention fwd+bwd vs aten, cpu and device
```

## Status

| item | verdict |
| --- | --- |
| ops (19, autograd for all) | **complete** |
| dtypes f32/f64/f16/bf16 | **complete** (half computes in f32, dtype kept) |
| the `ijrsdk` device (PrivateUse1) | **complete**: allocator, guard, generator, kernels |
| aten coverage | **complete for the bridge's op set** |
| autograd | **complete** |
| real training (MLP + CrossEntropyLoss + Adam) | **complete**: matches cpu at every step (`test_training`) |
| loss kernels (log_softmax, nll_loss, comparisons, where) | **complete**: native PrivateUse1 kernels in f32/f64/half, any dim, nll_loss/nll_loss2d/nll_loss_nd with weight (`test_loss_ops`) |
| optimizer kernels (Adam's in-place ops, relu backward) | **complete**: native PrivateUse1 kernels, half included (`test_inplace_ops`) |
| device RNG | **complete for the device generator** (`torch.manual_seed` does not seed it - use `torch.ijrsdk.manual_seed_all`) |
| performance, torch layer | **complete**: C++ kernels plus the bulk ABI |
| GPU backend | **works inside the SDK's wave envelope**; real GPU memory is SDK-side |
| f64 | **correct, CPU kernels only** (the AMD backend is f32) |
| matmul speed, native half kernels | **out of scope** (SDK-side) |

Measured on this machine: small device ops 8-13 us; large elementwise ops
6.6-15.8x faster than before the bulk path (add 256k 8.78 -> 0.83 ms, f64 add
256k 15.60 -> 0.99 ms); matmul and exp are still dominated by the IjrSDK
kernels.  The full tables are in `REAL_DEVICE.md`.

## Demos

```
python -m torch_ijrsdk.train_demo          # XOR MLP, CPU
python -m torch_ijrsdk.train_demo --gpu    # the same compute on the AMD GPU
python -m torch_ijrsdk.adam_demo           # Adam written with the ops
python -m torch_ijrsdk.adam_demo --gpu     # the optimizer on the AMD GPU
python -m torch_ijrsdk.attention_demo      # attention fwd+bwd, checked vs aten
python -m torch_ijrsdk.attention_demo --device ijrsdk   # same on the device
```

The SDK kernels behind the ops are pure Ijr++ (`sdk/`), lowered to GCN ISA
by the Ijr++ compiler for the GPU.
