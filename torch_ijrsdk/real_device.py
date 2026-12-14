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
    backend needs for views and for moving data between cpu and the device;
  * a device ``GeneratorImpl`` (``IjrGeneratorImpl``) so ``torch.rand`` /
    ``torch.randn`` consume device RNG state that ``torch.ijrsdk`` can seed and
    save/restore, independently of the CPU generator.

On the Python side it renames PrivateUse1 to ``ijrsdk``, registers the
``torch.ijrsdk`` device module, routes the IjrSDK-backed aten ops
(``mm``, ``add``, ``mul``, ...) to the kernels in ``libijrsdk.so`` (the same
ones ``torch_ijrsdk.torch_ext`` wraps) - float32, float64 where the bridge
exports it and float16/bfloat16 computed in float32 - and installs a fallback
that runs any other aten op
through a CPU alias of the device memory while the device has no native
kernels of its own.

Requires ``libijrsdk.so`` next to this package (``make torchsdk-bridge``).

``torch.ijrsdk.set_backend("gpu")`` (or ``real_device.set_backend("gpu")``)
switches IjrSDK's compute to the AMD GPU backend - the device, its allocator
and the PrivateUse1 kernels do not change, only the kernels libijrsdk runs
internally.  ``torch.ijrsdk.backend()`` / ``backend_name()`` query it.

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
_ext = None
_lib = None
_fallback_lib = None
_ijr_mod = None


# --------------------------------------------------------------- extension

def _load_extension():
    """Build (if needed) and load the C++ device layer."""
    from torch.utils.cpp_extension import load

    global _ext
    kwargs = {}
    build_dir = os.environ.get("IJRSDK_TORCH_BUILD_DIR")
    if build_dir:
        kwargs["build_directory"] = build_dir
    _ext = load(
        name="ijr_torch_device",
        sources=[_CSRC],
        extra_cflags=["-O2"],
        **kwargs,
    )
    return _ext


# ------------------------------------------------------------- device module

class _IjrSdkModule:
    """The minimal ``torch.ijrsdk`` backend module.

    The RNG state lives in the C++ device generator (``_ext``), so seeding and
    state round-trips are independent of the CPU generator.
    """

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
        _ext.manual_seed_all(int(seed))

    def initial_seed(self):
        return _ext.initial_seed()

    def get_rng_state(self, device=None):
        return _ext.get_rng_state()

    def set_rng_state(self, state, device=None):
        _ext.set_rng_state(state)

    def set_backend(self, which):
        """torch.ijrsdk.set_backend("cpu" | "gpu") - the IjrSDK compute backend."""
        return set_backend(which)

    def backend(self):
        """torch.ijrsdk.backend() - 0 = cpu, 1 = gpu."""
        return backend()

    def backend_name(self):
        """torch.ijrsdk.backend_name() - "cpu" or "gpu"."""
        return backend_name()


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


def set_backend(which):
    """Select the IjrSDK compute backend: ``"cpu"``/0 or ``"gpu"``/1.

    This only changes which kernels libijrsdk runs inside (the bridge picks
    the CPU or the AMD GPU ``Device``); the device's tensors, allocator and
    the PrivateUse1 kernels are unchanged, so every op keeps calling the same
    C ABI.  ``"gpu"`` needs a usable AMD GPU (``/dev/dri``); ops raise
    RuntimeError if it is not there.  The f64 bridge entry points stay on the
    CPU ``Device64`` kernels either way.
    """
    if which in ("cpu", 0):
        value = 0
    elif which in ("gpu", 1):
        value = 1
    else:
        raise ValueError('backend must be "cpu"/0 or "gpu"/1, got %r' % (which,))
    status = _ijr().set_backend(value)
    if status != 0:
        raise RuntimeError("ijrsdk_set_backend(%d) failed: %d" % (value, status))
    return value


def backend():
    """The current IjrSDK compute backend: 0 = cpu, 1 = gpu."""
    return _ijr().backend()


def backend_name():
    """The current IjrSDK compute backend as ``"cpu"`` or ``"gpu"``."""
    return "cpu" if backend() == 0 else "gpu"


def _log(name):
    if ROUTE_LOG is not None:
        ROUTE_LOG.append(name)


def _status(status, name):
    if status != 0:
        raise RuntimeError("ijrsdk %s failed with status %d" % (name, status))


# bridge entry point name -> ctypes function, resolved once
_FNS = {}


def _fn(name):
    f = _FNS.get(name)
    if f is None:
        f = _FNS[name] = getattr(_ijr().lib, name)
    return f


def _ptr(t):
    """The address of ``t``'s data for the bridge.

    The C ABI takes pointers, and its ctypes argtypes are ``c_void_p``, so the
    integer address is passed straight through - no ``ctypes.cast`` object per
    operand (that was the largest per-op cost in the Python kernel).
    """
    return t.data_ptr()


# The dtypes the IjrSDK bridge can compute.  float16/bfloat16 have no kernels
# of their own: they run through the float32 ones with a cast on each side.
_LOWP = (torch.float16, torch.bfloat16)
_FLOAT_DTYPES = (torch.float32, torch.float64) + _LOWP


def _work_dtype(dtype):
    """The dtype the IjrSDK kernel runs in for an input of ``dtype``."""
    return torch.float32 if dtype in _LOWP else dtype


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


def _cast(t, dtype):
    """Cast a device tensor through its cpu alias (no dispatch recursion).

    Used to feed half tensors to the float32 IjrSDK kernels and to convert
    their results back; it is a no-op when the dtype already matches.
    """
    if t.dtype == dtype:
        return t
    out = torch.empty_like(t, dtype=dtype)
    _cpu_alias(out).copy_(_cpu_alias(t))
    return out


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


def _shares_storage(y, alias):
    """Does the CPU tensor ``y`` view the same memory as ``alias``?"""
    try:
        return y.untyped_storage().data_ptr() == alias.untyped_storage().data_ptr()
    except (RuntimeError, AttributeError):
        return False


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
                # a view of an input alias becomes a view of the original
                # device tensor, so writes through it reach the same memory
                for alias, original in pairs:
                    if y.dtype == original.dtype and _shares_storage(y, alias):
                        offset = (y.storage_offset() - alias.storage_offset()
                                  + original.storage_offset())
                        return original.as_strided(
                            y.size(), y.stride(), offset)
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

# The bridge exports f64 entry points for these ops (ABI 2); the rest are
# float32 only and fall back to the generic path for double tensors.
_F64_BINARY = {"ijrsdk_vecadd", "ijrsdk_mul", "ijrsdk_sub", "ijrsdk_div",
               "ijrsdk_max", "ijrsdk_min"}
_F64_UNARY = {"ijrsdk_sqrt", "ijrsdk_exp", "ijrsdk_neg", "ijrsdk_log",
              "ijrsdk_relu", "ijrsdk_abs"}


def _same_float_dtype(*ts):
    dt = ts[0].dtype
    if dt not in _FLOAT_DTYPES:
        return False
    return all(t.dtype == dt for t in ts)


def _bridge(func, dtype):
    """The bridge entry point for ``func`` at ``dtype``, or None.

    f64 uses the ``*_f64`` exports where they exist; f32 and the half dtypes
    (computed in f32) use the f32 entry point.
    """
    if dtype == torch.float64:
        return func + "_f64" if func in _F64_BINARY | _F64_UNARY else None
    return func


def _mm_impl(aten_op, a, b):
    if _same_float_dtype(a, b) and a.dim() == 2 and b.dim() == 2 \
            and a.shape[1] == b.shape[0]:
        dt = a.dtype
        w = _work_dtype(dt)
        a, b = _cast(a.contiguous(), w), _cast(b.contiguous(), w)
        out = torch.empty((a.shape[0], b.shape[1]), dtype=w, device=a.device)
        func = "ijrsdk_matmul_f64" if w == torch.float64 else "ijrsdk_matmul"
        _status(_fn(func)(_ptr(a), _ptr(b), _ptr(out),
                          a.shape[0], a.shape[1], b.shape[1]), "matmul")
        _log("matmul")
        return _cast(out, dt)
    return _generic(aten_op, (a, b), {})


def _mm(a, b):
    return _mm_impl(torch.ops.aten.mm.default, a, b)


def _mv(a, b):
    if _same_float_dtype(a, b) and a.dim() == 2 and b.dim() == 1 \
            and a.shape[1] == b.shape[0]:
        dt = a.dtype
        w = _work_dtype(dt)
        a, b = _cast(a.contiguous(), w), _cast(b.contiguous(), w)
        out = torch.empty(a.shape[0], dtype=w, device=a.device)
        func = "ijrsdk_matmul_f64" if w == torch.float64 else "ijrsdk_matmul"
        # a (N, M) @ b (M,) is the N x 1 matmul, whose output is contiguous
        _status(_fn(func)(_ptr(a), _ptr(b), _ptr(out),
                          a.shape[0], a.shape[1], 1), "matmul")
        _log("matmul")
        return _cast(out, dt)
    return _generic(torch.ops.aten.mv.default, (a, b), {})


def _binary(name, func, aten):
    def impl(a, b, *args, **kwargs):
        if (isinstance(a, torch.Tensor) and isinstance(b, torch.Tensor)
                and _same_float_dtype(a, b)):
            bridge = _bridge(func, a.dtype)
            if bridge is not None:
                dt = a.dtype
                w = _work_dtype(dt)
                if a.shape != b.shape:   # broadcast_tensors is not free
                    a, b = torch.broadcast_tensors(a, b)
                a2, b2 = _cast(a.contiguous(), w), _cast(b.contiguous(), w)
                out = torch.empty_like(a2)
                _status(_fn(bridge)(
                    _ptr(a2), _ptr(b2), _ptr(out), a2.numel()), name)
                _log(name)
                return _cast(out, dt)
        return _generic(aten, (a, b) + args, dict(kwargs))
    return impl


def _unary(name, func, aten):
    def impl(a):
        if isinstance(a, torch.Tensor) and _same_float_dtype(a):
            bridge = _bridge(func, a.dtype)
            if bridge is not None:
                dt = a.dtype
                a = _cast(a.contiguous(), _work_dtype(dt))
                out = torch.empty_like(a)
                _status(_fn(bridge)(
                    _ptr(a), _ptr(out), a.numel()), name)
                _log(name)
                return _cast(out, dt)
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
    if _same_float_dtype(a) and (dtype is None or dtype == a.dtype) \
            and a.numel() > 0:
        dt = a.dtype
        a = _cast(a.contiguous(), _work_dtype(dt))
        func = "ijrsdk_sum_f64" if a.dtype == torch.float64 else "ijrsdk_sum"
        value = _fn(func)(_ptr(a), a.numel())
        out = torch.empty((), dtype=dt, device=a.device)
        _cpu_alias(out)[()] = value
        _log("sum")
        return out
    return _generic(torch.ops.aten.sum.default, (a,), {"dtype": dtype})


def _softmax(a, dim, half_to_float=False):
    if (not half_to_float and _same_float_dtype(a) and a.dim() == 1
            and dim in (0, -1) and a.numel() > 0):
        dt = a.dtype
        a = _cast(a.contiguous(), _work_dtype(dt))
        out = torch.empty_like(a)
        func = "ijrsdk_softmax_f64" if a.dtype == torch.float64 \
            else "ijrsdk_softmax"
        _status(_fn(func)(_ptr(a), _ptr(out), a.numel()),
                "softmax")
        _log("softmax")
        return _cast(out, dt)
    return _generic(torch.ops.aten._softmax.default, (a, dim, half_to_float), {})


def _dot(a, b):
    if _same_float_dtype(a, b) and a.dim() == 1 and b.dim() == 1 \
            and a.numel() == b.numel() and a.numel() > 0:
        dt = a.dtype
        w = _work_dtype(dt)
        a, b = _cast(a.contiguous(), w), _cast(b.contiguous(), w)
        func = "ijrsdk_dot_f64" if w == torch.float64 else "ijrsdk_dot"
        value = _fn(func)(_ptr(a), _ptr(b), a.numel())
        out = torch.empty((), dtype=dt, device=a.device)
        _cpu_alias(out)[()] = value
        _log("dot")
        return out
    return _generic(torch.ops.aten.dot.default, (a, b), {})


def _relu(a):
    return _unary("relu", "ijrsdk_relu", torch.ops.aten.relu.default)(a)


def _abs(a):
    return _unary("abs", "ijrsdk_abs", torch.ops.aten.abs.default)(a)


def _tanh(a):
    return _unary("tanh", "ijrsdk_tanh", torch.ops.aten.tanh.default)(a)


def _sigmoid(a):
    return _unary("sigmoid", "ijrsdk_sigmoid", torch.ops.aten.sigmoid.default)(a)


def _maximum(a, b):
    return _binary("max", "ijrsdk_max", torch.ops.aten.maximum.default)(a, b)


def _minimum(a, b):
    return _binary("min", "ijrsdk_min", torch.ops.aten.minimum.default)(a, b)


def _mul_scalar(a, other):
    """aten::mul.Scalar - the aten spelling of torch_ijrsdk.scale."""
    if (isinstance(a, torch.Tensor) and isinstance(other, (int, float))
            and not isinstance(other, bool) and _same_float_dtype(a)):
        dt = a.dtype
        w = _work_dtype(dt)
        a = _cast(a.contiguous(), w)
        out = torch.empty_like(a)
        func = "ijrsdk_scale_f64" if w == torch.float64 else "ijrsdk_scale"
        _status(_fn(func)(_ptr(a), _ptr(out), a.numel(), float(other)),
                "scale")
        _log("scale")
        return _cast(out, dt)
    return _generic(torch.ops.aten.mul.Scalar, (a, other), {})


_RANDOM_DTYPES = (torch.float32, torch.float64, torch.float16, torch.bfloat16)


def _with_generator(generator, kernel, a, *args):
    """Run a device RNG kernel with an explicit ijrsdk generator.

    The C++ generator behind the kernel is the device default, so the
    explicit generator's state is swapped in for the call and the advanced
    state is swapped back out afterwards.
    """
    default_state = _ext.get_rng_state()
    _ext.set_rng_state(generator.get_state())
    try:
        kernel(a, *args)
    finally:
        generator.set_state(_ext.get_rng_state())
        _ext.set_rng_state(default_state)


def _uniform_(a, from_=0.0, to=1.0, generator=None):
    """Device RNG for torch.rand: the state lives in the C++ generator."""
    eligible = a.dtype in _RANDOM_DTYPES and a.is_contiguous()
    if eligible and generator is None:
        _ext.uniform_(a, float(from_), float(to))
        return a
    if (eligible and generator is not None
            and generator.device.type == DEVICE_NAME):
        _with_generator(generator, _ext.uniform_, a, float(from_), float(to))
        return a
    return _generic(torch.ops.aten.uniform_.default, (a, from_, to),
                    {"generator": generator})


def _normal_(a, mean=0.0, std=1.0, generator=None):
    """Device RNG for torch.randn: the state lives in the C++ generator."""
    eligible = a.dtype in _RANDOM_DTYPES and a.is_contiguous()
    if eligible and generator is None:
        _ext.normal_(a, float(mean), float(std))
        return a
    if (eligible and generator is not None
            and generator.device.type == DEVICE_NAME):
        _with_generator(generator, _ext.normal_, a, float(mean), float(std))
        return a
    return _generic(torch.ops.aten.normal_.default, (a, mean, std),
                    {"generator": generator})


def _copy_from_and_resize(self, dst):
    """Resize ``dst`` to ``self`` and copy into it (any device combination)."""
    dst.resize_(self.size())
    _cpu_alias(dst).copy_(_cpu_alias(self))
    return dst


# ---------------------------------------------------------------- register

# Every op the extension exports (torch_ext.register) and the aten kernels
# that route it to IjrSDK on this device.  `matmul` and `softmax` are
# CompositeImplicitAutograd, so they are covered through their primitives.
# test_real_device.py checks this table against the extension and the
# dispatcher.
IJRSDK_ATEN_COVERAGE = {
    "matmul": ("mm", "mv"),
    "vecadd": ("add.Tensor",),
    "softmax": ("_softmax",),
    "relu": ("relu",),
    "mul": ("mul.Tensor", "mul.Scalar"),
    "exp": ("exp",),
    "div": ("div.Tensor",),
    "neg": ("neg",),
    "sub": ("sub.Tensor",),
    "sqrt": ("sqrt",),
    "log": ("log",),
    "scale": ("mul.Scalar",),
    "abs": ("abs",),
    "max": ("maximum",),
    "min": ("minimum",),
    "tanh": ("tanh",),
    "sigmoid": ("sigmoid",),
    "dot": ("dot",),
    "sum": ("sum",),
}

_KERNELS = {
    "mm": _mm,
    "mv": _mv,
    "add.Tensor": _add,
    "sub.Tensor": _sub,
    "div.Tensor": _div,
    "mul.Tensor": _mul,
    "mul.Scalar": _mul_scalar,
    "neg": _unary("neg", "ijrsdk_neg", torch.ops.aten.neg.default),
    "exp": _unary("exp", "ijrsdk_exp", torch.ops.aten.exp.default),
    "sqrt": _unary("sqrt", "ijrsdk_sqrt", torch.ops.aten.sqrt.default),
    "log": _unary("log", "ijrsdk_log", torch.ops.aten.log.default),
    "relu": _relu,
    "abs": _abs,
    "tanh": _tanh,
    "sigmoid": _sigmoid,
    "maximum": _maximum,
    "minimum": _minimum,
    "sum": _sum,
    "_softmax": _softmax,
    "dot": _dot,
    "_copy_from_and_resize": _copy_from_and_resize,
    "uniform_": _uniform_,
    "normal_": _normal_,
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
    _load_extension()
    _setup_device_name()
    _register_kernels()
    _setup_done = True


setup()
