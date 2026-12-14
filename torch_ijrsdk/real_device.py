"""torch_ijrsdk.real_device - the ijrsdk device as a real PrivateUse1 backend.

This is the C++-backed counterpart of :mod:`torch_ijrsdk.device`.  Instead of a
Tensor wrapper subclass, it registers an actual backend for
``DeviceType::PrivateUse1``:

  * a ``c10::Allocator`` (C++, ``csrc/ijr_device.cpp``) - the device's storage
    is host memory for now, because IjrSDK's GPU path is driver-level and does
    not expose device memory to the host yet;
  * a ``c10::impl::DeviceGuardImplInterface`` for the device;
  * the ``aten::empty.memory_format`` / ``aten::empty_strided`` kernels, so
    ``torch.empty(2, 3, device="ijrsdk")`` produces a real tensor with a real
    (non-zero) data pointer;
  * ``aten::as_strided`` and ``aten::_copy_from``, the generic glue every
    backend needs for views and for moving data between cpu and the device.

On the Python side it renames PrivateUse1 to ``ijrsdk``, registers the
``torch.ijrsdk`` device module, routes the IjrSDK-backed aten ops
(``mm``, ``add``, ``mul``, ...) to the kernels in ``libijrsdk.so`` (the same
ones ``torch_ijrsdk.torch_ext`` wraps), and installs a fallback that runs any
other aten op through a CPU alias of the device memory while the device has no
native kernels of its own.

Requires ``libijrsdk.so`` next to this package (``make torchsdk-bridge``).

Note: do not import this module and :mod:`torch_ijrsdk.device` in the same
process - both claim the PrivateUse1 backend.
"""

import ctypes
import os

import torch

DEVICE_NAME = "ijrsdk"
# Set once PrivateUse1 has been renamed (see setup()).
DEVICE = None

# When not None, every op routed to IjrSDK is appended here (for tests).
ROUTE_LOG = None

_HERE = os.path.dirname(os.path.abspath(__file__))
_CSRC = os.path.join(_HERE, "csrc", "ijr_device.cpp")

_setup_done = False
_lib = None
_fallback_lib = None
_ijr_mod = None


# --------------------------------------------------------------- extension

def _load_extension():
    """Build (if needed) and load the C++ device layer."""
    from torch.utils.cpp_extension import load

    kwargs = {}
    build_dir = os.environ.get("IJRSDK_TORCH_BUILD_DIR")
    if build_dir:
        kwargs["build_directory"] = build_dir
    return load(
        name="ijr_torch_device",
        sources=[_CSRC],
        extra_cflags=["-O2"],
        **kwargs,
    )


# ------------------------------------------------------------- device module

class _IjrSdkModule:
    """The minimal ``torch.ijrsdk`` backend module."""

    def is_available(self):
        return True

    def is_initialized(self):
        return True

    def device_count(self):
        return 1

    def current_device(self):
        return 0

    def _is_in_bad_fork(self):
        return False

    def manual_seed_all(self, seed):
        pass

    def get_rng_state(self, device=None):
        return torch.empty(0, dtype=torch.uint8)

    def set_rng_state(self, state, device=None):
        pass


def _setup_device_name():
    global DEVICE
    current = torch._C._get_privateuse1_backend_name()
    if current == "privateuseone":
        torch.utils.rename_privateuse1_backend(DEVICE_NAME)
    elif current != DEVICE_NAME:
        raise RuntimeError(
            "the PrivateUse1 backend is already named %r in this process; "
            "the ijrsdk device needs it to be %r" % (current, DEVICE_NAME))
    if getattr(torch, DEVICE_NAME, None) is None:
        torch._register_device_module(DEVICE_NAME, _IjrSdkModule())
    DEVICE = torch.device(DEVICE_NAME + ":0")


# ------------------------------------------------------------------ helpers

def _ijr():
    """The torch_ijrsdk module (ctypes bindings to libijrsdk.so)."""
    global _ijr_mod
    if _ijr_mod is None:
        import torch_ijrsdk
        _ijr_mod = torch_ijrsdk
    return _ijr_mod


def _log(name):
    if ROUTE_LOG is not None:
        ROUTE_LOG.append(name)


def _status(status, name):
    if status != 0:
        raise RuntimeError("ijrsdk %s failed with status %d" % (name, status))


def _ptr(t):
    return ctypes.cast(t.data_ptr(), _ijr().PF)


def _cpu_alias(t):
    """A CPU tensor over the same bytes as the device tensor ``t``.

    The device's memory is host memory, so this is a zero-copy view.  The
    alias does not own the memory; ``t`` must outlive it.
    """
    if t.device.type == "cpu":
        return t
    storage = t.untyped_storage()
    nbytes = storage.nbytes()
    if nbytes == 0:
        return torch.empty(t.size(), dtype=t.dtype)
    buf = (ctypes.c_ubyte * nbytes).from_address(storage.data_ptr())
    flat = torch.frombuffer(buf, dtype=t.dtype,
                            count=nbytes // t.element_size())
    return flat.as_strided(t.size(), t.stride(), t.storage_offset())


def _move_to_device(y):
    """Give a CPU result of a fallback kernel its device identity back."""
    if isinstance(y, torch.Tensor) and y.device.type == "cpu":
        out = torch.empty_strided(y.size(), y.stride(), dtype=y.dtype,
                                  device=DEVICE)
        _cpu_alias(out).copy_(y)
        return out
    if isinstance(y, (tuple, list)):
        return type(y)(_move_to_device(i) for i in y)
    return y


def _generic(op, args, kwargs):
    """Run ``op`` through a CPU alias of every device tensor."""
    aliases = {}
    back = {}
    pairs = []
    original_device = kwargs.get("device")

    def to_cpu(x):
        if isinstance(x, torch.Tensor) and x.device.type == DEVICE_NAME:
            key = id(x)
            if key not in aliases:
                alias = _cpu_alias(x)
                aliases[key] = alias
                back[id(alias)] = x
                pairs.append((alias, x))
            return aliases[key]
        if isinstance(x, torch.device) and x.type == DEVICE_NAME:
            # the CPU kernel must not redispatch back to the device
            return torch.device("cpu")
        if isinstance(x, (tuple, list)):
            return type(x)(to_cpu(i) for i in x)
        if isinstance(x, dict):
            return {k: to_cpu(v) for k, v in x.items()}
        return x

    cpu_args = tuple(to_cpu(a) for a in args)
    cpu_kwargs = {k: to_cpu(v) for k, v in kwargs.items()}
    with torch.no_grad():
        out = op(*cpu_args, **cpu_kwargs)

    # `out` kernels may resize their output; follow them on the device side
    for alias, original in pairs:
        if alias.size() != original.size() or \
                alias.data_ptr() != original.data_ptr():
            original.resize_(alias.size())
            _cpu_alias(original).copy_(alias)

    # an explicit cpu device request keeps the result on cpu
    if original_device is not None and torch.device(original_device).type == "cpu":
        return out

    def to_device(y):
        if isinstance(y, torch.Tensor):
            if id(y) in back:          # in-place / out= result
                return back[id(y)]
            if y.device.type == "cpu":
                return _move_to_device(y)
            return y
        if isinstance(y, (tuple, list)):
            converted = [to_device(i) for i in y]
            try:
                return type(y)(converted)      # structseq (torch.return_types.*)
            except TypeError:
                return type(y)(*converted)     # namedtuple
        return y

    return to_device(out)


def _fallback(op, *args, **kwargs):
    return _generic(op, args, kwargs)


# ------------------------------------------------------- IjrSDK-backed ops

def _float32(*ts):
    return all(t.dtype == torch.float32 for t in ts)


def _mm_impl(aten_op, a, b):
    if _float32(a, b) and a.dim() == 2 and b.dim() == 2 and a.shape[1] == b.shape[0]:
        a, b = a.contiguous(), b.contiguous()
        out = torch.empty((a.shape[0], b.shape[1]), dtype=a.dtype,
                          device=a.device)
        _status(_ijr().lib.ijrsdk_matmul(_ptr(a), _ptr(b), _ptr(out),
                                        a.shape[0], a.shape[1], b.shape[1]),
                "matmul")
        _log("matmul")
        return out
    return _generic(aten_op, (a, b), {})


def _mm(a, b):
    return _mm_impl(torch.ops.aten.mm.default, a, b)


def _mv(a, b):
    if _float32(a, b) and a.dim() == 2 and b.dim() == 1 and a.shape[1] == b.shape[0]:
        a, b = a.contiguous(), b.contiguous()
        out = torch.empty(a.shape[0], dtype=a.dtype, device=a.device)
        # a (N, M) @ b (M,) is the N x 1 matmul, whose output is contiguous
        _status(_ijr().lib.ijrsdk_matmul(_ptr(a), _ptr(b), _ptr(out),
                                        a.shape[0], a.shape[1], 1), "matmul")
        _log("matmul")
        return out
    return _generic(torch.ops.aten.mv.default, (a, b), {})


def _binary(name, func, aten):
    def impl(a, b, *args, **kwargs):
        if (isinstance(a, torch.Tensor) and isinstance(b, torch.Tensor)
                and _float32(a, b)):
            a2, b2 = torch.broadcast_tensors(a, b)
            a2, b2 = a2.contiguous(), b2.contiguous()
            out = torch.empty_like(a2)
            _status(getattr(_ijr().lib, func)(_ptr(a2), _ptr(b2), _ptr(out),
                                             a2.numel()), name)
            _log(name)
            return out
        return _generic(aten, (a, b) + args, dict(kwargs))
    return impl


def _unary(name, func, aten):
    def impl(a):
        if _float32(a):
            a = a.contiguous()
            out = torch.empty_like(a)
            _status(getattr(_ijr().lib, func)(_ptr(a), _ptr(out), a.numel()),
                    name)
            _log(name)
            return out
        return _generic(aten, (a,), {})
    return impl


def _add(a, b, alpha=1):
    if alpha != 1:
        return _generic(torch.ops.aten.add.Tensor, (a, b), {"alpha": alpha})
    return _binary("vecadd", "ijrsdk_vecadd", torch.ops.aten.add.Tensor)(a, b)


def _sub(a, b, alpha=1):
    if alpha != 1:
        return _generic(torch.ops.aten.sub.Tensor, (a, b), {"alpha": alpha})
    return _binary("sub", "ijrsdk_sub", torch.ops.aten.sub.Tensor)(a, b)


def _div(a, b, rounding_mode=None):
    if rounding_mode is not None:
        return _generic(torch.ops.aten.div.Tensor, (a, b),
                        {"rounding_mode": rounding_mode})
    return _binary("div", "ijrsdk_div", torch.ops.aten.div.Tensor)(a, b)


def _mul(a, b):
    return _binary("mul", "ijrsdk_mul", torch.ops.aten.mul.Tensor)(a, b)


def _sum(a, dtype=None):
    if _float32(a) and (dtype is None or dtype == torch.float32) and a.numel() > 0:
        a = a.contiguous()
        value = _ijr().lib.ijrsdk_sum(_ptr(a), a.numel())
        out = torch.empty((), dtype=torch.float32, device=a.device)
        _cpu_alias(out)[()] = value
        _log("sum")
        return out
    return _generic(torch.ops.aten.sum.default, (a,), {"dtype": dtype})


def _softmax(a, dim, half_to_float=False):
    if (not half_to_float and _float32(a) and a.dim() == 1
            and dim in (0, -1) and a.numel() > 0):
        a = a.contiguous()
        out = torch.empty_like(a)
        _status(_ijr().lib.ijrsdk_softmax(_ptr(a), _ptr(out), a.numel()),
                "softmax")
        _log("softmax")
        return out
    return _generic(torch.ops.aten._softmax.default, (a, dim, half_to_float), {})


def _dot(a, b):
    if _float32(a, b) and a.dim() == 1 and b.dim() == 1 and a.numel() == b.numel() and a.numel() > 0:
        a, b = a.contiguous(), b.contiguous()
        value = _ijr().lib.ijrsdk_dot(_ptr(a), _ptr(b), a.numel())
        out = torch.empty((), dtype=torch.float32, device=a.device)
        _cpu_alias(out)[()] = value
        _log("dot")
        return out
    return _generic(torch.ops.aten.dot.default, (a, b), {})


def _relu(a):
    return _unary("relu", "ijrsdk_relu", torch.ops.aten.relu.default)(a)


# ---------------------------------------------------------------- register

_KERNELS = {
    "mm": _mm,
    "mv": _mv,
    "add.Tensor": _add,
    "sub.Tensor": _sub,
    "div.Tensor": _div,
    "mul.Tensor": _mul,
    "neg": _unary("neg", "ijrsdk_neg", torch.ops.aten.neg.default),
    "exp": _unary("exp", "ijrsdk_exp", torch.ops.aten.exp.default),
    "sqrt": _unary("sqrt", "ijrsdk_sqrt", torch.ops.aten.sqrt.default),
    "log": _unary("log", "ijrsdk_log", torch.ops.aten.log.default),
    "relu": _relu,
    "sum": _sum,
    "_softmax": _softmax,
    "dot": _dot,
}


def _register_kernels():
    global _lib, _fallback_lib
    _lib = torch.library.Library("aten", "IMPL")
    for name, kernel in _KERNELS.items():
        _lib.impl(name, kernel, "PrivateUse1")
    # fallbacks are registered on the global ("_") namespace fragment
    _fallback_lib = torch.library.Library("_", "IMPL")
    _fallback_lib.fallback(_fallback, "PrivateUse1")


def setup():
    """Load the C++ device layer and register the ijrsdk backend."""
    global _setup_done
    if _setup_done:
        return
    _setup_device_name()
    _load_extension()
    _register_kernels()
    _setup_done = True


setup()
