# IjrSDK

AI compute for Ijr++, written entirely in Ijr++.

## Rules

1. **Only Ijr++.** Every source file here is `.ijr` / `.rsijr`. No C, C++,
   Python, GLSL or assembly source. The C++ that Ijr++ emits is a backend
   artifact, like machine code.
2. **Missing features are added to Ijr++ natively.** If a kernel needs a
   capability the language does not have (bitwise operators, `$volatile`,
   MMIO, syscalls, a `$kernel` construct), it is added to the language with
   Ijr++ syntax and documented in `LANG.md` - never by pasting another
   language into the source.

## What it is

A portable AI-compute API - Device, Tensor and kernels - with backends
behind one interface. It replaces Vulkan at the layer developers touch:
you describe buffers and dispatches, not 600 lines of API boilerplate.

```
sdk/sdk.ijr        core API + CPU/SIMD backends (pure Ijr++)
sdk/sdk_test.ijr   end-to-end test (make sdk-test)
sdk/ai_demo.ijr    a tiny model trained on the SDK (make sdk-test)
sdk/ai_1k.ijr      a ~1K parameter MLP: train, grow to ~2K and fine-tune, run (make ai-1k)
sdk/amd_probe.ijr  kernel-driver device probe (make amd-probe)
sdk/amd_mem.ijr    GPU memory: GEM + VA mapping (make amd-mem)
sdk/amd_cs.ijr     GPU command submission + fence (make amd-cs)
sdk/amd_dispatch.ijr  first compute dispatch + shader (make amd-compute)
sdk/amd_vecadd.ijr    lane-parallel GPU vecadd (make amd-vecadd)
sdk/amd_gpu.ijr       reusable AMD GPU backend: GpuVecadd / GpuVecaddT (make amd-gpu)
```

## API (M0)

```ijr
Device d = Device::open()        ` best available backend (cpu today)
Device s = Device::open("simd")  ` switchable modes: cpu | simd | gpu
Device g = Device::open("gpu")   ` GPU mode (compute is the M2 bring-up)
d.set_mode("simd")              ` switch at runtime
Tensor a = d.tensor(4)            ` allocate 4 floats
a.set(0, 1.5)
a.get(0)

d.vecadd(a, b, c)                 ` c = a + b
d.scale(a, 2.0, c)                ` c = a * 2
d.relu(a, c)
d.dot(a, b)                      ` dot product
d.sum(a)
d.matmul(a, b, rows, inner, cols)
d.softmax(a)
```

Errors are Ijr error values: `ERROR class SdkError` with `else` arms and
`@Risk` functions.

## Double precision (f64)

`Tensor64` / `Device64` are the IEEE-double siblings of `Tensor` / `Device`
(`array[double]`), with the same op names: `vecadd`, `sub`, `mul`, `div`,
`scale`, `neg`, `abs`, `max`, `min`, `exp`, `sqrt`, `log`, `relu`, `sum`,
`dot`, `matmul`, `softmax`.

The f64 path is **CPU-only**. gfx90c does have f64 ALU instructions
(`v_add_f64`, `v_mul_f64`, `v_fma_f64` assemble for it), but the AMD GPU
backend in this tree runs the 32-bit float kernels over dword lanes, so no
f64 kernel is lowered to the GPU yet.

## Backend contract

A backend implements the `Device` compute methods:

- `name() -> str`
- `tensor(n) -> Tensor`
- `vecadd`, `scale`, `relu`, `dot`, `sum`, `matmul`, `softmax`

The CPU backend is pure Ijr++ and always available. The `simd` backend uses
`ijr::SIMD` accumulators (native width with `--simd-sdk amd|intel|arm|riscv`).
The `gpu` backend exists as a mode and reports a clear error until the M2
bring-up lands - `sdk/amd_probe.ijr` (`make amd-probe`) already queries the
amdgpu kernel driver directly: device id, family, CUs, VRAM/GTT, with no
Vulkan and no ROCm user space.

## Roadmap

- **M0 - core + CPU backend** (done): API, Tensor, kernels, tests.
- **M1 - native systems layer**: bitwise operators (done), `$volatile`
  (done), MMIO helpers, `syscall`/`ioctl` builtins, `--freestanding`.
- **M2 - AMD kernel-interface bring-up**: device info probe (done),
  GEM allocation + CPU mapping + GPU VA mapping (done, `sdk/amd_mem.ijr`),
  PM4 IB submission + fence wait (done, `sdk/amd_cs.ijr`), compute dispatch
  with a first shader (done, `sdk/amd_dispatch.ijr` - the shader writes a
  value into GPU memory) and a lane-parallel GPU vecadd (done,
  `sdk/amd_vecadd.ijr` - 64/64 elements correct across the wavefront).
  No Vulkan, no ROCm user space.
  Note: dispatches are submitted to the GFX ring (as RADV does for
  compute); the compute rings accept the IB but did not launch waves on
  this hardware during bring-up.
- **M3 - `$kernel` compiler**: an Ijr++ kernel subset lowered to
  GCN/RDNA ISA. GPU execution is SIMD by nature (wavefronts), so
  `SIMD::T` operations and `$lane`/`$workgroup` map straight onto
  vector lanes - the same code that runs on the SIMD CPU backend.
- **M4 - real AI kernels on the GPU**: tiled matmul, softmax, layernorm,
  attention-lite, scheduler/allocator.
- **M5 - more vendors**: separate backends for NVIDIA/Intel kernel
  interfaces behind the same SDK API.

## Test

```sh
make sdk-test                 # core test + the AI demo
./ijr-interpreter --run sdk/ai_demo.ijr   # train the demo in the fast interpreter
```
