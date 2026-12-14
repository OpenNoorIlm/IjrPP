"""test_bridge.py - the IjrSDK C ABI from Python (no torch needed).

Builds nothing itself: run `make torchsdk-bridge` first, or set
IJRSDK_LIB to libijrsdk.so.
"""

import ctypes

import torch_ijrsdk as ti

F = ctypes.c_float


def check(name, got, want):
    for i in range(len(want)):
        if abs(got[i] - want[i]) > 0.001:
            print(name, "mismatch at", i, ":", got[i], "!=", want[i])
            return 1
    return 0


def main():
    if ti.ABI_VERSION < 1:
        print("bad abi", ti.ABI_VERSION)
        return 1
    a = (F * 4)(1.0, 2.0, 3.0, 4.0)
    b = (F * 4)(1.0, 0.0, 0.0, 1.0)
    if check("matmul", ti.matmul(a, b, 2, 2, 2), [1.0, 2.0, 3.0, 4.0]) != 0: return 2
    if check("vecadd", ti.vecadd(a, a, 4), [2.0, 4.0, 6.0, 8.0]) != 0: return 3
    if check("softmax", ti.softmax((F * 2)(0.0, 0.0), 2), [0.5, 0.5]) != 0: return 4
    if abs(ti.dot(a, a, 4) - 30.0) > 0.001: return 5
    if abs(ti.tsum(a, 4) - 10.0) > 0.001: return 6
    if check("abs", ti.abs((F * 3)(-1.5, 0.0, 2.5), 3), [1.5, 0.0, 2.5]) != 0: return 9
    if check("max", ti.max(a, b, 4), [1.0, 2.0, 3.0, 4.0]) != 0: return 10
    if check("min", ti.min(a, b, 4), [1.0, 0.0, 0.0, 1.0]) != 0: return 11
    if check("tanh", ti.tanh((F * 2)(0.0, 1.0), 2), [0.0, 0.7615942]) != 0: return 12
    if check("sigmoid", ti.sigmoid((F * 2)(0.0, 1.0), 2), [0.5, 0.7310586]) != 0: return 13
    # the AMD GPU backend, when this machine has the device
    if ti.set_backend(1) == 0:
        try:
            if check("gpu matmul", ti.matmul(a, b, 2, 2, 2), [1.0, 2.0, 3.0, 4.0]) != 0: return 7
            if ti.backend() != 1: return 8
            print("gpu ok")
        except RuntimeError as e:
            print("gpu unavailable:", e)
        ti.set_backend(0)
    print("bridge ok (abi", ti.ABI_VERSION, ")")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
