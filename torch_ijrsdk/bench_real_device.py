"""bench_real_device.py - device vs cpu timings for a few routed ops.

Run with a torch-enabled python:

    python -m torch_ijrsdk.bench_real_device

The device's memory is host memory and the IjrSDK CPU kernels are scalar
loops over Tensor get/set, so these numbers describe the current cost of the
device path (Python kernel + ctypes bridge + Ijr loop), not its potential.
"""

import time

import torch

import torch_ijrsdk.real_device  # noqa: F401  (sets the ijrsdk backend up)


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
    dev_t = bench(lambda: op(*dev_args), iters=iters)
    print("%-22s cpu %9.3f ms   device %9.3f ms   x%8.1f"
          % (name, cpu_t * 1e3, dev_t * 1e3, dev_t / cpu_t), flush=True)
    return cpu_t, dev_t


def main():
    torch.manual_seed(0)
    a = torch.randn(128, 128)
    b = torch.randn(128, 128)
    run("matmul f32 128x128", (a, b), torch.matmul)

    a64, b64 = a.double(), b.double()
    run("matmul f64 128x128", (a64, b64), torch.matmul)

    x = torch.randn(65536)
    y = torch.randn(65536)
    run("add f32 64k", (x, y), torch.add)
    run("mul f32 64k", (x, y), torch.mul)
    run("relu f32 64k", (x,), torch.relu)
    run("exp f32 64k", (x,), torch.exp)

    x64, y64 = x.double(), y.double()
    run("add f64 64k", (x64, y64), torch.add)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
