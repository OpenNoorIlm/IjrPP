"""torch_ijrsdk - a PyTorch backend over IjrSDK.

Torch stays Torch. This package loads the IjrSDK shared library
(libijrsdk.so, built from bridge.ijr written in Ijr++) and registers
Torch ops that dispatch their compute to it - the same shape as
torch_vulkan or torch_xla, just with IjrSDK underneath instead of
Vulkan/XLA.

The SDK kernels are pure Ijr++: the CPU backend always works, and the
GPU backend talks to the AMD driver directly (no Vulkan, no ROCm).
"""

import ctypes
import os

_HERE = os.path.dirname(os.path.abspath(__file__))
_LIB_PATH = os.environ.get("IJRSDK_LIB", os.path.join(_HERE, "libijrsdk.so"))

F = ctypes.c_float
PF = ctypes.POINTER(ctypes.c_float)
D = ctypes.c_double
PD = ctypes.POINTER(ctypes.c_double)

lib = ctypes.CDLL(_LIB_PATH)
# Pointer arguments are declared c_void_p: ctypes then accepts a tensor's
# integer data_ptr() directly (no ctypes.cast object per operand - the hot
# path in real_device.py), as well as ctypes arrays and POINTER instances.
lib.ijrsdk_abi_version.restype = ctypes.c_int
lib.ijrsdk_matmul.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
lib.ijrsdk_matmul.restype = ctypes.c_int
lib.ijrsdk_vecadd.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_vecadd.restype = ctypes.c_int
lib.ijrsdk_softmax.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_softmax.restype = ctypes.c_int
lib.ijrsdk_sub.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sub.restype = ctypes.c_int
lib.ijrsdk_sqrt.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sqrt.restype = ctypes.c_int
lib.ijrsdk_log.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_log.restype = ctypes.c_int
lib.ijrsdk_div.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_div.restype = ctypes.c_int
lib.ijrsdk_neg.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_neg.restype = ctypes.c_int
lib.ijrsdk_exp.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_exp.restype = ctypes.c_int
lib.ijrsdk_mul.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_mul.restype = ctypes.c_int
lib.ijrsdk_relu.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_relu.restype = ctypes.c_int
lib.ijrsdk_scale.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, F]
lib.ijrsdk_scale.restype = ctypes.c_int
lib.ijrsdk_abs.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_abs.restype = ctypes.c_int
lib.ijrsdk_max.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_max.restype = ctypes.c_int
lib.ijrsdk_min.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_min.restype = ctypes.c_int
lib.ijrsdk_tanh.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_tanh.restype = ctypes.c_int
lib.ijrsdk_sigmoid.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sigmoid.restype = ctypes.c_int
lib.ijrsdk_dot.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_dot.restype = F
lib.ijrsdk_sum.argtypes = [ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sum.restype = F
lib.ijrsdk_matmul_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
lib.ijrsdk_matmul_f64.restype = ctypes.c_int
lib.ijrsdk_vecadd_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_vecadd_f64.restype = ctypes.c_int
lib.ijrsdk_mul_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_mul_f64.restype = ctypes.c_int
lib.ijrsdk_sub_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sub_f64.restype = ctypes.c_int
lib.ijrsdk_div_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_div_f64.restype = ctypes.c_int
lib.ijrsdk_sqrt_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sqrt_f64.restype = ctypes.c_int
lib.ijrsdk_exp_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_exp_f64.restype = ctypes.c_int
lib.ijrsdk_neg_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_neg_f64.restype = ctypes.c_int
lib.ijrsdk_log_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_log_f64.restype = ctypes.c_int
lib.ijrsdk_relu_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_relu_f64.restype = ctypes.c_int
lib.ijrsdk_softmax_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_softmax_f64.restype = ctypes.c_int
lib.ijrsdk_scale_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, D]
lib.ijrsdk_scale_f64.restype = ctypes.c_int
lib.ijrsdk_dot_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_dot_f64.restype = ctypes.c_double
lib.ijrsdk_sum_f64.argtypes = [ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_sum_f64.restype = ctypes.c_double
lib.ijrsdk_abs_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_abs_f64.restype = ctypes.c_int
lib.ijrsdk_max_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_max_f64.restype = ctypes.c_int
lib.ijrsdk_min_f64.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_min_f64.restype = ctypes.c_int
lib.ijrsdk_bulk.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_bulk.restype = ctypes.c_int
lib.ijrsdk_bulk_f64.argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
lib.ijrsdk_bulk_f64.restype = ctypes.c_int
lib.ijrsdk_set_backend.argtypes = [ctypes.c_int]
lib.ijrsdk_set_backend.restype = ctypes.c_int
lib.ijrsdk_backend.restype = ctypes.c_int

ABI_VERSION = lib.ijrsdk_abi_version()


def _fptr(buf):
    """A float pointer for a ctypes array or a Torch tensor (CPU, float32)."""
    if hasattr(buf, "data_ptr"):          # torch.Tensor
        return ctypes.cast(buf.data_ptr(), PF)
    return ctypes.cast(buf, PF)


def _dptr(buf):
    """A double pointer for a ctypes array or a Torch tensor (CPU, float64)."""
    if hasattr(buf, "data_ptr"):          # torch.Tensor
        return ctypes.cast(buf.data_ptr(), PD)
    return ctypes.cast(buf, PD)


def matmul(a, b, rows, inner, cols):
    """C = A @ B through IjrSDK; returns a flat ctypes float array."""
    c = (F * (rows * cols))()
    st = lib.ijrsdk_matmul(_fptr(a), _fptr(b), c, rows, inner, cols)
    if st != 0:
        raise RuntimeError("ijrsdk_matmul failed: %d" % st)
    return c


def vecadd(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_vecadd(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_vecadd failed: %d" % st)
    return c


def softmax(a, n):
    c = (F * n)()
    st = lib.ijrsdk_softmax(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_softmax failed: %d" % st)
    return c


def bulk(kind, a, b, c, n):
    """Run one SDK op from raw buffers, without the Tensor copies.

    kind: 0 add, 1 mul, 2 sub, 3 div, 4 max, 5 min, 6 relu, 7 exp, 8 neg,
    9 sqrt, 10 log, 11 abs, 12 tanh, 13 sigmoid, 14 dot, 15 sum (see
    bridge.ijr).  ``a``/``b``/``c`` are ctypes arrays or tensors and ``c``
    receives the result (a reduction writes ``c[0]``).  Returns ``c``.
    """
    st = lib.ijrsdk_bulk(kind,
                         _fptr(a) if a is not None else None,
                         _fptr(b) if b is not None else None,
                         _fptr(c), n)
    if st != 0:
        raise RuntimeError("ijrsdk_bulk failed: %d" % st)
    return c


def bulk_f64(kind, a, b, c, n):
    """The double-precision twin of ``bulk`` (same kind numbers)."""
    st = lib.ijrsdk_bulk_f64(kind,
                             _dptr(a) if a is not None else None,
                             _dptr(b) if b is not None else None,
                             _dptr(c), n)
    if st != 0:
        raise RuntimeError("ijrsdk_bulk_f64 failed: %d" % st)
    return c


def set_backend(which):
    """0 = CPU (default), 1 = GPU (the AMD backend). Returns the status."""
    return lib.ijrsdk_set_backend(which)


def backend():
    return lib.ijrsdk_backend()


def sub(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_sub(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_sub failed: %d" % st)
    return c


def sqrt(a, n):
    c = (F * n)()
    st = lib.ijrsdk_sqrt(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_sqrt failed: %d" % st)
    return c


def log(a, n):
    c = (F * n)()
    st = lib.ijrsdk_log(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_log failed: %d" % st)
    return c


def div(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_div(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_div failed: %d" % st)
    return c


def neg(a, n):
    c = (F * n)()
    st = lib.ijrsdk_neg(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_neg failed: %d" % st)
    return c


def exp(a, n):
    c = (F * n)()
    st = lib.ijrsdk_exp(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_exp failed: %d" % st)
    return c


def mul(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_mul(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_mul failed: %d" % st)
    return c


def relu(a, n):
    c = (F * n)()
    st = lib.ijrsdk_relu(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_relu failed: %d" % st)
    return c


def scale(a, n, s):
    c = (F * n)()
    st = lib.ijrsdk_scale(_fptr(a), c, n, s)
    if st != 0:
        raise RuntimeError("ijrsdk_scale failed: %d" % st)
    return c


def abs(a, n):
    c = (F * n)()
    st = lib.ijrsdk_abs(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_abs failed: %d" % st)
    return c


def max(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_max(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_max failed: %d" % st)
    return c


def min(a, b, n):
    c = (F * n)()
    st = lib.ijrsdk_min(_fptr(a), _fptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_min failed: %d" % st)
    return c


def tanh(a, n):
    c = (F * n)()
    st = lib.ijrsdk_tanh(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_tanh failed: %d" % st)
    return c


def sigmoid(a, n):
    c = (F * n)()
    st = lib.ijrsdk_sigmoid(_fptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_sigmoid failed: %d" % st)
    return c


def dot(a, b, n):
    return lib.ijrsdk_dot(_fptr(a), _fptr(b), n)


def tsum(a, n):
    return lib.ijrsdk_sum(_fptr(a), n)


# ---- f64 (double) variants: same calls, double buffers ----

def matmul64(a, b, rows, inner, cols):
    """C = A @ B in double precision; returns a flat ctypes double array."""
    c = (D * (rows * cols))()
    st = lib.ijrsdk_matmul_f64(_dptr(a), _dptr(b), c, rows, inner, cols)
    if st != 0:
        raise RuntimeError("ijrsdk_matmul_f64 failed: %d" % st)
    return c


def vecadd64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_vecadd_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_vecadd_f64 failed: %d" % st)
    return c


def mul64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_mul_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_mul_f64 failed: %d" % st)
    return c


def sub64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_sub_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_sub_f64 failed: %d" % st)
    return c


def div64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_div_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_div_f64 failed: %d" % st)
    return c


def sqrt64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_sqrt_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_sqrt_f64 failed: %d" % st)
    return c


def exp64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_exp_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_exp_f64 failed: %d" % st)
    return c


def neg64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_neg_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_neg_f64 failed: %d" % st)
    return c


def log64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_log_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_log_f64 failed: %d" % st)
    return c


def relu64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_relu_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_relu_f64 failed: %d" % st)
    return c


def softmax64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_softmax_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_softmax_f64 failed: %d" % st)
    return c


def scale64(a, n, s):
    c = (D * n)()
    st = lib.ijrsdk_scale_f64(_dptr(a), c, n, s)
    if st != 0:
        raise RuntimeError("ijrsdk_scale_f64 failed: %d" % st)
    return c


def dot64(a, b, n):
    return lib.ijrsdk_dot_f64(_dptr(a), _dptr(b), n)


def tsum64(a, n):
    return lib.ijrsdk_sum_f64(_dptr(a), n)


def abs64(a, n):
    c = (D * n)()
    st = lib.ijrsdk_abs_f64(_dptr(a), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_abs_f64 failed: %d" % st)
    return c


def max64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_max_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_max_f64 failed: %d" % st)
    return c


def min64(a, b, n):
    c = (D * n)()
    st = lib.ijrsdk_min_f64(_dptr(a), _dptr(b), c, n)
    if st != 0:
        raise RuntimeError("ijrsdk_min_f64 failed: %d" % st)
    return c


# ---- the Torch extension (registered when torch is importable) ----
try:
    import torch
except ImportError:
    torch = None
if torch is not None and not hasattr(torch, "autograd"):
    # a namespace directory named torch (not PyTorch)
    torch = None

if torch is not None:
    import torch_ijrsdk.torch_ext as ext
    register = ext.register
else:
    def register():
        raise RuntimeError("torch is not installed")
