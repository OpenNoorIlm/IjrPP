"""torch_ijrsdk.device - a pure-Python ``ijrsdk`` device via a wrapper subclass.

There is no C++ backend here. ``IjrTensor`` is a ``torch.Tensor`` subclass made
with ``torch.Tensor._make_wrapper_subclass``: it owns no storage of its own,
its device identity is the PrivateUse1 device renamed to ``ijrsdk``, and its
data lives in an ordinary CPU tensor (``self._inner``).  Every aten op on an
``IjrTensor`` lands in ``__torch_dispatch__``, which

  * unwraps the arguments to their inner CPU tensors,
  * runs the op through ``torch.ops.torch_ijrsdk`` (the IjrSDK kernels) when
    the inner tensors are CPU float32 and the op has an IjrSDK equivalent,
  * otherwise falls back to the aten CPU implementation,
  * and re-wraps the outputs.

The PyTorch autograd engine runs on the wrapper tensors themselves (they are
real PrivateUse1 tensors from the dispatcher's point of view), so gradients,
``.grad`` accumulation, ``nn.Module`` parameters and optimizers all work; the
inner CPU tensors are pure data.  ``torch.utils.backend_registration``'s
Python PrivateUse1 hooks supply the device guard PyTorch's autograd needs.

Use ``IjrTensor.from_torch(t)`` to move a CPU tensor onto the device and
``t.to("cpu")`` / ``t.cpu()`` to get a plain CPU tensor back.

Requires a PyTorch build with the Python PrivateUse1 backend hooks
(``torch._C._acc`` and ``torch.utils.backend_registration``; torch >= 2.6).
"""

import torch

DEVICE_NAME = "ijrsdk"

# When not None, every op routed to IjrSDK is appended here (for tests).
ROUTE_LOG = None

_setup_done = False
_factories_registered = False
_factory_lib = None
_ijr_ops = None
_ijr_ops_failed = False


def _setup_backend():
    """Rename PrivateUse1 to ``ijrsdk`` and install Python device hooks."""
    global _setup_done
    if _setup_done:
        return
    current = torch._C._get_privateuse1_backend_name()
    if current == "privateuseone":
        from torch.utils.backend_registration import (
            _setup_privateuseone_for_python_backend,
        )
        _setup_privateuseone_for_python_backend(rename=DEVICE_NAME)
    elif current == DEVICE_NAME:
        from torch.utils.backend_registration import (
            _DummyBackendModule,
            _DummyDeviceGuard,
            _DummyPrivateUse1Hook,
        )
        if not hasattr(torch.Tensor, DEVICE_NAME):
            torch.utils.generate_methods_for_privateuse1_backend()
        if getattr(torch, DEVICE_NAME, None) is None:
            torch._register_device_module(DEVICE_NAME, _DummyBackendModule())
        torch._C._acc.register_python_privateuseone_hook(_DummyPrivateUse1Hook())
        torch._C._acc.register_python_privateuseone_device_guard(_DummyDeviceGuard())
    else:
        raise RuntimeError(
            "the PrivateUse1 backend is already named %r in this process; "
            "the ijrsdk device needs it to be %r" % (current, DEVICE_NAME))
    _setup_done = True


_setup_backend()

# The index must be explicit: autograd's ready queues are indexed by it and a
# device with index -1 trips an internal assertion in the engine.
DEVICE = torch.device(DEVICE_NAME + ":0")


def _register_factories():
    """Give the PrivateUse1 key a few allocation kernels.

    ``cpu_tensor.to("ijrsdk")`` has no wrapper argument yet, so it cannot reach
    the Python key and needs a PrivateUse1 kernel for the allocation it does
    internally.  We allocate ordinary CPU storage and hand out a wrapper.
    """
    global _factories_registered, _factory_lib
    if _factories_registered:
        return
    lib = torch.library.Library("aten", "IMPL")

    def _empty_strided(size, stride, dtype=None, layout=None, device=None,
                       pin_memory=False, requires_grad=False):
        inner = torch.empty_strided(tuple(size), tuple(stride),
                                    dtype=dtype or torch.get_default_dtype())
        return IjrTensor(inner, requires_grad=requires_grad)

    def _empty_memory_format(size, dtype=None, layout=None, device=None,
                             pin_memory=False, memory_format=None):
        inner = torch.empty(tuple(size), dtype=dtype or torch.get_default_dtype())
        if memory_format is not None:
            inner = inner.contiguous(memory_format=memory_format)
        return IjrTensor(inner)

    lib.impl("empty_strided", _empty_strided, "PrivateUse1")
    lib.impl("empty.memory_format", _empty_memory_format, "PrivateUse1")
    # the Library must stay alive or the registrations are dropped
    _factory_lib = lib
    _factories_registered = True


def _ijrsdk_ops():
    """The registered torch.ops.torch_ijrsdk namespace, or None."""
    global _ijr_ops, _ijr_ops_failed
    if _ijr_ops is not None:
        return _ijr_ops
    if _ijr_ops_failed:
        return None
    try:
        import torch_ijrsdk
        torch_ijrsdk.register()
        _ijr_ops = torch.ops.torch_ijrsdk
    except Exception:
        _ijr_ops_failed = True
        _ijr_ops = None
    return _ijr_ops


def _log_route(name):
    if ROUTE_LOG is not None:
        ROUTE_LOG.append(name)


def _all_f32_cpu(args, kwargs):
    def ok(x):
        if isinstance(x, torch.Tensor):
            return x.device.type == "cpu" and x.dtype == torch.float32
        if isinstance(x, (list, tuple)):
            return all(ok(i) for i in x)
        return True
    return ok(args) and all(ok(v) for v in kwargs.values())


def _ijrsdk_compute(func, args, kwargs):
    """Run ``func`` through the IjrSDK kernels if it has an equivalent.

    Returns the raw CPU result or None when the op is not covered.
    """
    ops = _ijrsdk_ops()
    if ops is None or not args or not isinstance(args[0], torch.Tensor):
        return None
    schema = getattr(func, "_schema", None)
    if schema is not None and schema.is_mutable:
        return None
    if kwargs.get("out") is not None:
        return None
    if not _all_f32_cpu(args, kwargs):
        return None
    aten = torch.ops.aten
    a = args[0]
    other = args[1] if len(args) > 1 else None
    two_tensors = isinstance(other, torch.Tensor)
    try:
        if func is aten.mm.default and a.dim() == 2:
            _log_route("matmul")
            # the bridge reads raw memory: views like t() must be materialized
            return ops.matmul(a.contiguous(), args[1].contiguous())
        if func is aten.matmul.default and a.dim() == 2 and args[1].dim() == 2:
            _log_route("matmul")
            return ops.matmul(a.contiguous(), args[1].contiguous())
        if func is aten.add.Tensor and two_tensors and kwargs.get("alpha", 1) == 1:
            _log_route("vecadd")
            return ops.vecadd(a, args[1])
        if func is aten.mul.Tensor and two_tensors:
            _log_route("mul")
            return ops.mul(a, args[1])
        if func is aten.sub.Tensor and two_tensors and kwargs.get("alpha", 1) == 1:
            _log_route("sub")
            return ops.sub(a, args[1])
        if func is aten.div.Tensor and two_tensors and kwargs.get("rounding_mode") is None:
            _log_route("div")
            return ops.div(a, args[1])
        if func is aten.neg.default:
            _log_route("neg")
            return ops.neg(a)
        if func is aten.exp.default:
            _log_route("exp")
            return ops.exp(a)
        if func is aten.sqrt.default:
            _log_route("sqrt")
            return ops.sqrt(a)
        if func is aten.log.default:
            _log_route("log")
            return ops.log(a)
        if func is aten.relu.default:
            _log_route("relu")
            return ops.relu(a)
        if func is aten.sum.default and not kwargs:
            _log_route("sum")
            return ops.sum(a)
        if func is aten._softmax.default and a.dim() == 1 and args[1] in (0, -1):
            _log_route("softmax")
            return ops.softmax(a)
        if func is aten.softmax.int and a.dim() == 1 and args[1] in (0, -1):
            _log_route("softmax")
            return ops.softmax(a)
        if func is aten.dot.default:
            _log_route("dot")
            return ops.dot(a, args[1])
    except TypeError:
        # e.g. a dtype mismatch inside the IjrSDK autograd.Function
        return None
    return None


class IjrTensor(torch.Tensor):
    """A tensor that reports ``ijrsdk`` as its device and stores data on CPU."""

    @staticmethod
    def __new__(cls, inner, requires_grad=False):
        return torch.Tensor._make_wrapper_subclass(
            cls, inner.size(), strides=inner.stride(),
            storage_offset=inner.storage_offset(), dtype=inner.dtype,
            layout=inner.layout, device=DEVICE, requires_grad=requires_grad)

    def __init__(self, inner, requires_grad=False):
        self._inner = inner

    @classmethod
    def from_torch(cls, t):
        """Put a CPU tensor on the ijrsdk device (returns IjrTensor)."""
        if isinstance(t, IjrTensor):
            return t
        if t.device.type != "cpu":
            raise ValueError("from_torch expects a CPU tensor, got %s" % t.device)
        return cls(t.detach(), requires_grad=t.requires_grad)

    def to_torch(self):
        """The plain CPU tensor holding this tensor's data."""
        return self._inner

    def numpy(self):
        if self.requires_grad:
            raise RuntimeError(
                "Can't call numpy() on Tensor that requires grad. "
                "Use tensor.detach().numpy() instead.")
        return self._inner.numpy()

    def tolist(self):
        return self._inner.tolist()

    def __array__(self, dtype=None, copy=None):
        arr = self.numpy()
        return arr if dtype is None else arr.astype(dtype)

    def __repr__(self):
        return "IjrTensor(device=ijrsdk, %r)" % (self._inner,)

    @classmethod
    def __torch_dispatch__(cls, func, types, args=(), kwargs=None):
        kwargs = kwargs or {}

        # remember which inner tensors belong to which outer tensor, so that
        # in-place / out= results are returned as the original objects
        identity = {}

        def collect(x):
            if isinstance(x, IjrTensor):
                identity[id(x._inner)] = x
            elif isinstance(x, torch.Tensor):
                identity[id(x)] = x
            elif isinstance(x, (list, tuple)):
                for i in x:
                    collect(i)
        collect(args)
        collect(kwargs.values())

        def unwrap(x):
            if isinstance(x, IjrTensor):
                return x._inner
            if isinstance(x, (list, tuple)):
                return type(x)(unwrap(i) for i in x)
            return x

        inner_args = unwrap(args)
        inner_kwargs = {k: unwrap(v) for k, v in kwargs.items()}

        out = _ijrsdk_compute(func, inner_args, inner_kwargs)
        routed = out is not None
        if not routed:
            # the inner tensors are pure data: never build a second graph
            with torch.no_grad():
                out = func(*inner_args, **inner_kwargs)

        # leaving the device hands back the plain CPU tensor
        if func is torch.ops.aten._to_copy.default:
            dev = kwargs.get("device")
            if dev is not None and torch.device(dev).type == "cpu":
                return out

        def wrap(x):
            if isinstance(x, torch.Tensor):
                if id(x) in identity:
                    return identity[id(x)]
                if isinstance(x, IjrTensor):
                    return x
                return IjrTensor(x)
            if isinstance(x, tuple):
                items = [wrap(i) for i in x]
                try:
                    return type(x)(items)
                except TypeError:
                    return type(x)(*items)
            if isinstance(x, list):
                return [wrap(i) for i in x]
            return x

        return wrap(out)


_register_factories()
