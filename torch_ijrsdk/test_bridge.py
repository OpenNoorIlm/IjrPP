"""test_bridge.py - the IjrSDK C ABI from Python (no torch needed).

Builds nothing itself: run `make torchsdk-bridge` first, or set
IJRSDK_LIB to libijrsdk.so.
"""

import ctypes

import torch_ijrsdk as ti

F = ctypes.c_float
D = ctypes.c_double


def check(name, got, want, tol=0.001):
    for i in range(len(want)):
        if abs(got[i] - want[i]) > tol:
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
    # the f64 entry points (double buffers, CPU kernels)
    ad = (D * 4)(1.0, 2.0, 3.0, 4.0)
    bd = (D * 4)(1.0, 0.0, 0.0, 1.0)
    if check("matmul64", ti.matmul64(ad, bd, 2, 2, 2), [1.0, 2.0, 3.0, 4.0], 0.000000000001) != 0: return 14
    if check("vecadd64", ti.vecadd64(ad, ad, 4), [2.0, 4.0, 6.0, 8.0], 0.000000000001) != 0: return 15
    if check("mul64", ti.mul64(ad, ad, 4), [1.0, 4.0, 9.0, 16.0], 0.000000000001) != 0: return 16
    if check("sub64", ti.sub64(ad, ad, 4), [0.0, 0.0, 0.0, 0.0], 0.000000000001) != 0: return 17
    if check("div64", ti.div64(ad, ad, 4), [1.0, 1.0, 1.0, 1.0], 0.000000000001) != 0: return 18
    if check("sqrt64", ti.sqrt64((D * 2)(4.0, 9.0), 2), [2.0, 3.0], 0.000000000001) != 0: return 19
    if check("exp64", ti.exp64((D * 2)(0.0, 1.0), 2), [1.0, 2.718281828459045], 0.000000000001) != 0: return 20
    if check("neg64", ti.neg64(ad, 4), [-1.0, -2.0, -3.0, -4.0], 0.000000000001) != 0: return 21
    if check("log64", ti.log64((D * 2)(1.0, 2.718281828459045), 2), [0.0, 1.0], 0.000000000001) != 0: return 22
    if check("relu64", ti.relu64((D * 3)(-1.0, 0.5, 2.0), 3), [0.0, 0.5, 2.0], 0.000000000001) != 0: return 23
    if check("scale64", ti.scale64(ad, 4, 2.0), [2.0, 4.0, 6.0, 8.0], 0.000000000001) != 0: return 24
    if check("softmax64", ti.softmax64((D * 2)(0.0, 0.0), 2), [0.5, 0.5], 0.000000000001) != 0: return 25
    if abs(ti.dot64(ad, ad, 4) - 30.0) > 0.000000000001: return 26
    if abs(ti.tsum64(ad, 4) - 10.0) > 0.000000000001: return 27
    if check("abs64", ti.abs64((D * 3)(-1.5, 0.0, 2.5), 3), [1.5, 0.0, 2.5], 0.000000000001) != 0: return 28
    if check("max64", ti.max64(ad, (D * 4)(2.0, 1.0, 4.0, 3.0), 4), [2.0, 2.0, 4.0, 4.0], 0.000000000001) != 0: return 29
    if check("min64", ti.min64(ad, (D * 4)(2.0, 1.0, 4.0, 3.0), 4), [1.0, 1.0, 3.0, 3.0], 0.000000000001) != 0: return 30
    # the bulk entry point: same kernels, no Tensor copies
    c = (F * 4)()
    if check("bulk add", ti.bulk(0, a, a, c, 4), [2.0, 4.0, 6.0, 8.0]) != 0: return 31
    if check("bulk relu", ti.bulk(6, (F * 3)(-1.0, 0.5, 2.0), None, c, 3),
             [0.0, 0.5, 2.0]) != 0: return 32
    s = (F * 1)()
    ti.bulk(15, a, None, s, 4)
    if abs(s[0] - 10.0) > 0.001: return 33
    ti.bulk(14, a, a, s, 4)
    if abs(s[0] - 30.0) > 0.001: return 34
    cd = (D * 4)()
    if check("bulk add64", ti.bulk_f64(0, ad, ad, cd, 4),
             [2.0, 4.0, 6.0, 8.0], 0.000000000001) != 0: return 37
    sd = (D * 1)()
    ti.bulk_f64(15, ad, None, sd, 4)
    if abs(sd[0] - 10.0) > 0.000000000001: return 38
    try:
        ti.bulk(99, a, a, c, 4)
        return 35
    except RuntimeError:
        pass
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
