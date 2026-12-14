"""bench_real_device.py - device vs cpu timings for a few routed ops.

Run with a torch-enabled python:

    python -m torch_ijrsdk.bench_real_device

The device's memory is host memory and the IjrSDK CPU kernels are scalar
loops over Tensor get/set, so these numbers describe the current cost of the
device path (Python kernel + ctypes bridge + Ijr loop), not its potential.
The device is timed with both IjrSDK backends: cpu, and the AMD gpu when
/dev/dri is usable.  Small tensors may not gain from the gpu - the per-op
dispatch and the host<->device copies dominate there.
"""

import os
import time

import torch

import torch_ijrsdk.real_device as rd


def bench(fn, warmup=3, iters=10):
    """Best-of-N wall time in seconds (best-case, to cut scheduler noise)."""
    for _ in range(warmup):
        fn()
    best = float("inf")
    for _ in range(iters):
        t0 = time.perf_counter()
        fn()
        best = min(best, time.perf_counter() - t0)
    return best


def run(name, cpu_args, op, iters=10):
    dev_args = [t.to("ijrsdk") for t in cpu_args]
    cpu_t = bench(lambda: op(*cpu_args), iters=iters)

    rd.set_backend("cpu")
    dev_cpu_t = bench(lambda: op(*dev_args), iters=iters)

    dev_gpu_t = None
    if os.path.exists("/dev/dri"):
        try:
            rd.set_backend("gpu")
            op(*dev_args)          # initialize the GPU path before timing
            dev_gpu_t = bench(lambda: op(*dev_args), iters=iters)
        except RuntimeError as exc:
            print("  gpu backend unavailable: %s"
                  % str(exc).splitlines()[0][:80])
        finally:
            rd.set_backend("cpu")

    gpu_col = "         n/a" if dev_gpu_t is None else "%11.3f" % (dev_gpu_t * 1e3)
    print("%-22s cpu %8.3f   device-cpu %8.3f   device-gpu %s   (ms)"
          % (name, cpu_t * 1e3, dev_cpu_t * 1e3, gpu_col), flush=True)
    return cpu_t, dev_cpu_t, dev_gpu_t


def main():
    torch.manual_seed(0)

    a = torch.randn(256, 256)
    b = torch.randn(256, 256)
    run("matmul f32 256x256", (a, b), torch.matmul)

    a64, b64 = a[:128, :128].double(), b[:128, :128].double()
    run("matmul f64 128x128", (a64, b64), torch.matmul)

    x = torch.randn(262144)
    y = torch.randn(262144)
    run("add f32 256k", (x, y), torch.add)
    run("mul f32 256k", (x, y), torch.mul)
    run("relu f32 256k", (x,), torch.relu)
    run("exp f32 256k", (x,), torch.exp)

    # small tensors: the IjrSDK kernel is microseconds, so this is where the
    # torch-layer dispatch cost shows up
    for n in (16, 256, 1024):
        run("add f32 %d" % n, (x[:n], y[:n]), torch.add, iters=200)
        run("relu f32 %d" % n, (x[:n],), torch.relu, iters=200)

    # the other bridge ops, small enough that the dispatch cost is visible
    t, u = x[:256], y[:256]
    pos = (x[:256].abs() + 0.5)
    run("tanh f32 256", (t,), torch.tanh, iters=200)
    run("sigmoid f32 256", (t,), torch.sigmoid, iters=200)
    run("log f32 256", (pos,), torch.log, iters=200)
    run("abs f32 256", (t,), torch.abs, iters=200)
    run("maximum f32 256", (t, u), torch.maximum, iters=200)
    run("minimum f32 256", (t, u), torch.minimum, iters=200)
    run("sum f32 256", (t,), torch.sum, iters=200)
    run("softmax f32 256", (t,), lambda v: torch.softmax(v, 0), iters=200)
    run("dot f32 256", (t, u), torch.dot, iters=200)
    run("scale f32 256", (t,), lambda v: v * 2.5, iters=200)

    # the reductions and the 256k rows the bulk path targets
    run("dot f32 256k", (x, y), torch.dot)
    run("sum f32 256k", (x,), torch.sum)

    x64, y64 = x[:65536].double(), y[:65536].double()
    run("add f64 64k", (x64, y64), torch.add)
    x128, y128 = x[:131072].double(), y[:131072].double()
    run("add f64 128k", (x128, y128), torch.add)
    x256, y256 = x.double(), y.double()
    run("add f64 256k", (x256, y256), torch.add)
    run("sum f64 256k", (x256,), torch.sum)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
