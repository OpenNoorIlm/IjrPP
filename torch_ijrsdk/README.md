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
