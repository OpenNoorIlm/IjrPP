"""torch_ijrsdk.torch_ext - register the IjrSDK-backed Torch ops.

Ops dispatch their compute to the IjrSDK shared library (see
torch_ijrsdk/__init__.py); autograd wrappers give them backward passes.
Everything runs on CPU tensors - IjrSDK is the compute engine, the way
torch_vulkan uses Vulkan tensors and torch_xla uses XLA devices.
"""

import torch


def _f32(*ts):
    """Ops without an f64 kernel speak float32 only - refuse anything else
    instead of reinterpreting the bytes of another dtype."""
    for t in ts:
        if t.dtype != torch.float32:
            raise TypeError("torch_ijrsdk op is float32 only, got %s" % t.dtype)


def _dtype(*ts):
    """The common dtype of the f32/f64-capable bridge inputs.

    The bridge speaks float32 and float64; anything else - and a mix of the
    two - is refused instead of reinterpreting the bytes of another dtype."""
    dt = None
    for t in ts:
        if t.dtype not in (torch.float32, torch.float64):
            raise TypeError("torch_ijrsdk ops are float32/float64 only, got %s" % t.dtype)
        if dt is None:
            dt = t.dtype
        elif t.dtype != dt:
            raise TypeError("torch_ijrsdk ops need one dtype, got %s and %s" % (dt, t.dtype))
    return dt


def _unbcast(g, shape):
    """Reduce a broadcast-shaped gradient back to `shape` (Torch rules)."""
    if g.shape == shape:
        return g
    if len(shape) == 0:
        return g.sum()
    while g.dim() > len(shape):
        g = g.sum(0)
    for i, n in enumerate(shape):
        if n == 1 and g.shape[i] != 1:
            g = g.sum(i, keepdim=True)
    return g


def _flat(c, shape, dtype=torch.float32):
    return torch.frombuffer(c, dtype=dtype).reshape(shape).clone()


def _matmul_raw(a, b, rows, inner, cols):
    import torch_ijrsdk as ti
    dt = _dtype(a, b)
    if dt == torch.float64:
        c = ti.matmul64(a, b, rows, inner, cols)
    else:
        c = ti.matmul(a, b, rows, inner, cols)
    out = torch.empty((rows, cols), dtype=dt)
    out.copy_(torch.frombuffer(c, dtype=dt).reshape(rows, cols))
    return out


class IjrMatmul(torch.autograd.Function):
    """C = A @ B computed by IjrSDK; backward is dA = G @ B^T, dB = A^T @ G."""

    @staticmethod
    def forward(ctx, a, b):
        _dtype(a, b)
        rows, inner = a.shape
        cols = b.shape[1]
        ctx.save_for_backward(a, b)
        return _matmul_raw(a, b, rows, inner, cols)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        rows, inner = a.shape
        cols = b.shape[1]
        gc = g.contiguous()
        da = _matmul_raw(gc, b.t().contiguous(), rows, cols, inner)
        db = _matmul_raw(a.t().contiguous(), gc, inner, rows, cols)
        return da, db


class IjrVecadd(torch.autograd.Function):
    """C = A + B computed by IjrSDK (Torch broadcasting)."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        ctx.shapes = (a.shape, b.shape)
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        if dt == torch.float64:
            c = ti.vecadd64(a2, b2, a2.numel())
        else:
            c = ti.vecadd(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        return _unbcast(g, ctx.shapes[0]), _unbcast(g, ctx.shapes[1])


class IjrMul(torch.autograd.Function):
    """a * b computed by IjrSDK; backward is g*b and g*a through the same op."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        ctx.shapes = (a.shape, b.shape)
        ctx.save_for_backward(a2, b2)
        if dt == torch.float64:
            c = ti.mul64(a2, b2, a2.numel())
        else:
            c = ti.mul(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        gc = g.contiguous()
        da = torch.ops.torch_ijrsdk.mul(gc, b)
        db = torch.ops.torch_ijrsdk.mul(gc, a)
        return _unbcast(da, ctx.shapes[0]), _unbcast(db, ctx.shapes[1])


class IjrDiv(torch.autograd.Function):
    """a / b computed by IjrSDK; the elementwise backward is in Torch."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        ctx.shapes = (a.shape, b.shape)
        ctx.save_for_backward(a2, b2)
        if dt == torch.float64:
            c = ti.div64(a2, b2, a2.numel())
        else:
            c = ti.div(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        return _unbcast(g / b, ctx.shapes[0]), _unbcast(-g * a / (b * b), ctx.shapes[1])


class IjrSub(torch.autograd.Function):
    """a - b computed by IjrSDK; backward is (g, -g)."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        ctx.shapes = (a.shape, b.shape)
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        if dt == torch.float64:
            c = ti.sub64(a2, b2, a2.numel())
        else:
            c = ti.sub(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        return _unbcast(g, ctx.shapes[0]), _unbcast(-g, ctx.shapes[1])


class IjrSqrt(torch.autograd.Function):
    """sqrt(x) computed by IjrSDK; backward is g / (2 * out)."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        if dt == torch.float64:
            c = ti.sqrt64(a.contiguous(), a.numel())
        else:
            c = ti.sqrt(a.contiguous(), a.numel())
        y = _flat(c, a.shape, dt)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        return g / (2 * y)


class IjrLog(torch.autograd.Function):
    """log(x) computed by IjrSDK; backward is g / x."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        ctx.save_for_backward(a)
        if dt == torch.float64:
            c = ti.log64(a.contiguous(), a.numel())
        else:
            c = ti.log(a.contiguous(), a.numel())
        return _flat(c, a.shape, dt)

    @staticmethod
    def backward(ctx, g):
        (a,) = ctx.saved_tensors
        return g / a


class IjrNeg(torch.autograd.Function):
    """-a computed by IjrSDK; backward is -g."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        if dt == torch.float64:
            c = ti.neg64(a.contiguous(), a.numel())
        else:
            c = ti.neg(a.contiguous(), a.numel())
        return _flat(c, a.shape, dt)

    @staticmethod
    def backward(ctx, g):
        return -g


class IjrExp(torch.autograd.Function):
    """e^x computed by IjrSDK; backward is g * out."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        if dt == torch.float64:
            c = ti.exp64(a.contiguous(), a.numel())
        else:
            c = ti.exp(a.contiguous(), a.numel())
        y = _flat(c, a.shape, dt)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        return g * y


class IjrRelu(torch.autograd.Function):
    """max(x, 0) computed by IjrSDK."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        if dt == torch.float64:
            c = ti.relu64(a.contiguous(), a.numel())
        else:
            c = ti.relu(a.contiguous(), a.numel())
        y = _flat(c, a.shape, dt)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        return g * (y > 0).to(y.dtype)


class IjrAbs(torch.autograd.Function):
    """|x| computed by IjrSDK; backward is g * sign(x)."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        ctx.save_for_backward(a)
        if dt == torch.float64:
            c = ti.abs64(a.contiguous(), a.numel())
        else:
            c = ti.abs(a.contiguous(), a.numel())
        return _flat(c, a.shape, dt)

    @staticmethod
    def backward(ctx, g):
        (a,) = ctx.saved_tensors
        return g * torch.sign(a)


class IjrMax(torch.autograd.Function):
    """Elementwise maximum computed by IjrSDK; ties split the gradient."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        ctx.shapes = (a.shape, b.shape)
        ctx.save_for_backward(a2, b2)
        if dt == torch.float64:
            c = ti.max64(a2, b2, a2.numel())
        else:
            c = ti.max(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        half = (a == b).to(a.dtype) * 0.5
        da = g * ((a > b).to(a.dtype) + half)
        db = g * ((b > a).to(b.dtype) + half)
        return _unbcast(da, ctx.shapes[0]), _unbcast(db, ctx.shapes[1])


class IjrMin(torch.autograd.Function):
    """Elementwise minimum computed by IjrSDK; ties split the gradient."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        a2, b2 = torch.broadcast_tensors(a, b)
        a2, b2 = a2.contiguous(), b2.contiguous()
        ctx.shapes = (a.shape, b.shape)
        ctx.save_for_backward(a2, b2)
        if dt == torch.float64:
            c = ti.min64(a2, b2, a2.numel())
        else:
            c = ti.min(a2, b2, a2.numel())
        return _flat(c, a2.shape, dt)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        half = (a == b).to(a.dtype) * 0.5
        da = g * ((a < b).to(a.dtype) + half)
        db = g * ((b < a).to(b.dtype) + half)
        return _unbcast(da, ctx.shapes[0]), _unbcast(db, ctx.shapes[1])


class IjrTanh(torch.autograd.Function):
    """tanh(x) computed by IjrSDK; backward is g * (1 - out^2)."""

    @staticmethod
    def forward(ctx, a):
        _f32(a)
        import torch_ijrsdk as ti
        y = _flat(ti.tanh(a.contiguous(), a.numel()), a.shape)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        return g * (1 - y * y)


class IjrSigmoid(torch.autograd.Function):
    """sigmoid(x) computed by IjrSDK; backward is g * out * (1 - out)."""

    @staticmethod
    def forward(ctx, a):
        _f32(a)
        import torch_ijrsdk as ti
        y = _flat(ti.sigmoid(a.contiguous(), a.numel()), a.shape)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        return g * y * (1 - y)


class IjrScale(torch.autograd.Function):
    """s * x computed by IjrSDK."""

    @staticmethod
    def forward(ctx, a, s):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        if dt == torch.float64:
            c = ti.scale64(a.contiguous(), a.numel(), float(s))
        else:
            c = ti.scale(a.contiguous(), a.numel(), float(s))
        ctx.s = float(s)
        return _flat(c, a.shape, dt)

    @staticmethod
    def backward(ctx, g):
        return g * ctx.s, None


class IjrSoftmax(torch.autograd.Function):
    """Softmax computed by IjrSDK; the small backward runs in Torch."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        n = a.numel()
        if dt == torch.float64:
            c = ti.softmax64(a.contiguous(), n)
        else:
            c = ti.softmax(a.contiguous(), n)
        y = _flat(c, a.shape, dt)
        ctx.save_for_backward(y)
        return y

    @staticmethod
    def backward(ctx, g):
        (y,) = ctx.saved_tensors
        gy = (g * y).sum()
        return y * (g - gy)


class IjrDot(torch.autograd.Function):
    """a . b (a scalar) computed by IjrSDK; backward is (g*b, g*a)."""

    @staticmethod
    def forward(ctx, a, b):
        dt = _dtype(a, b)
        import torch_ijrsdk as ti
        ctx.save_for_backward(a, b)
        if dt == torch.float64:
            value = ti.dot64(a.contiguous(), b.contiguous(), a.numel())
        else:
            value = ti.dot(a.contiguous(), b.contiguous(), a.numel())
        return torch.tensor(value, dtype=dt)

    @staticmethod
    def backward(ctx, g):
        a, b = ctx.saved_tensors
        return g * b, g * a


class IjrSum(torch.autograd.Function):
    """The sum of all elements, computed by IjrSDK; backward broadcasts g."""

    @staticmethod
    def forward(ctx, a):
        dt = _dtype(a)
        import torch_ijrsdk as ti
        ctx.input_shape = a.shape
        if dt == torch.float64:
            value = ti.tsum64(a.contiguous(), a.numel())
        else:
            value = ti.tsum(a.contiguous(), a.numel())
        return torch.tensor(value, dtype=dt)

    @staticmethod
    def backward(ctx, g):
        return g.expand(ctx.input_shape)


_registered = None

# The ops the extension exports: name -> (schema, autograd implementation).
# This is the single source of truth used by register() and by the device
# coverage test (torch_ijrsdk.real_device.IJRSDK_ATEN_COVERAGE maps each one to
# the aten kernel that routes it to IjrSDK).
OPS = {
    "matmul": ("matmul(Tensor a, Tensor b) -> Tensor", IjrMatmul),
    "vecadd": ("vecadd(Tensor a, Tensor b) -> Tensor", IjrVecadd),
    "softmax": ("softmax(Tensor a) -> Tensor", IjrSoftmax),
    "relu": ("relu(Tensor a) -> Tensor", IjrRelu),
    "mul": ("mul(Tensor a, Tensor b) -> Tensor", IjrMul),
    "exp": ("exp(Tensor a) -> Tensor", IjrExp),
    "div": ("div(Tensor a, Tensor b) -> Tensor", IjrDiv),
    "neg": ("neg(Tensor a) -> Tensor", IjrNeg),
    "sub": ("sub(Tensor a, Tensor b) -> Tensor", IjrSub),
    "sqrt": ("sqrt(Tensor a) -> Tensor", IjrSqrt),
    "log": ("log(Tensor a) -> Tensor", IjrLog),
    "scale": ("scale(Tensor a, float s) -> Tensor", IjrScale),
    "abs": ("abs(Tensor a) -> Tensor", IjrAbs),
    "max": ("max(Tensor a, Tensor b) -> Tensor", IjrMax),
    "min": ("min(Tensor a, Tensor b) -> Tensor", IjrMin),
    "tanh": ("tanh(Tensor a) -> Tensor", IjrTanh),
    "sigmoid": ("sigmoid(Tensor a) -> Tensor", IjrSigmoid),
    "dot": ("dot(Tensor a, Tensor b) -> Tensor", IjrDot),
    "sum": ("sum(Tensor a) -> Tensor", IjrSum),
}


def register():
    """Idempotently register the ops in the torch_ijrsdk namespace."""
    global _registered
    if _registered is not None:
        return _registered
    lib = torch.library.Library("torch_ijrsdk", "FRAGMENT")
    for schema, _ in OPS.values():
        lib.define(schema)
    for name, (_, impl) in OPS.items():
        lib.impl(name, impl.apply)
    _registered = lib
    return lib
