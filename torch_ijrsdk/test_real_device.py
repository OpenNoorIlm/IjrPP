"""test_real_device.py - the ijrsdk device as a real PrivateUse1 backend.

Run after `make torchsdk-bridge`:  .venv/bin/python -m torch_ijrsdk.test_real_device
(or `make torch-real-device-test`).

Unlike test_device.py (the pure-Python wrapper subclass), every tensor here is
a genuine PrivateUse1 tensor: it has storage allocated by the C++ allocator,
a real data pointer and the device's dispatch key.
"""

import os

import torch

import torch_ijrsdk.real_device as rd


def close(name, got, want, tol=0.001):
    if not torch.allclose(got, want, atol=tol, rtol=0.01):
        raise AssertionError("%s mismatch: %r != %r" % (name, got, want))


def check(name, cond):
    if not cond:
        raise AssertionError(name)


def test_creation():
    t = torch.empty(2, 3, device="ijrsdk")
    check("device type", t.device.type == "ijrsdk")
    check("device index", t.device.index == 0)
    check("device reports ijrsdk:0", str(t.device) == "ijrsdk:0")
    check("shape", t.shape == (2, 3))
    check("dtype", t.dtype == torch.get_default_dtype())
    check("non-zero data_ptr", t.data_ptr() != 0)
    check("storage is non-empty", t.untyped_storage().nbytes() >= 6 * 4)

    u = torch.empty(4, device="ijrsdk")
    check("distinct allocations", u.data_ptr() != t.data_ptr())

    s = torch.empty_strided((2, 3), (1, 2), device="ijrsdk", dtype=torch.float32)
    check("empty_strided device", s.device.type == "ijrsdk")
    check("empty_strided strides", s.stride() == (1, 2))
    check("empty_strided data_ptr", s.data_ptr() != 0)

    d = torch.empty(2, 3, device="ijrsdk", dtype=torch.float64)
    check("dtype is honoured", d.dtype == torch.float64)


def test_fill():
    t = torch.empty(2, 3, device="ijrsdk")
    t.fill_(1.5)
    close("fill_ value", t.cpu(), torch.full((2, 3), 1.5))
    t.zero_()
    close("zero_ value", t.cpu(), torch.zeros(2, 3))
    o = torch.ones(2, 2, device="ijrsdk")
    close("torch.ones", o.cpu(), torch.ones(2, 2))


def test_ijrsdk_matmul():
    a = torch.randn(4, 5)
    b = torch.randn(5, 3)
    ad = a.to("ijrsdk")
    bd = b.to("ijrsdk")

    rd.ROUTE_LOG = []
    c = ad @ bd
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("matmul routed through IjrSDK, got %r" % (routes,), "matmul" in routes)
    check("matmul device", c.device.type == "ijrsdk")
    close("matmul value", c.cpu(), a @ b)

    # non-contiguous operands are materialized before the bridge reads them
    rd.ROUTE_LOG = []
    c2 = ad @ bd.t().t()
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("non-contiguous matmul routed", "matmul" in routes)
    close("non-contiguous matmul value", c2.cpu(), a @ b)


def test_ijrsdk_add():
    a = torch.randn(3, 4)
    b = torch.randn(3, 4)
    ad, bd = a.to("ijrsdk"), b.to("ijrsdk")

    rd.ROUTE_LOG = []
    c = ad + bd
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("add routed through IjrSDK, got %r" % (routes,), "vecadd" in routes)
    close("add value", c.cpu(), a + b)

    # broadcasting still works (it is materialized before the kernel)
    row = torch.randn(4)
    close("broadcast add", (ad + row.to("ijrsdk")).cpu(), a + row)


def test_autograd():
    torch.manual_seed(0)
    x = torch.randn(3, 4)
    y = torch.randn(4, 2)

    xd = x.to("ijrsdk").detach().requires_grad_(True)
    yd = y.to("ijrsdk").detach().requires_grad_(True)
    check("leaf requires grad", xd.requires_grad and xd.is_leaf)

    loss = (xd @ yd).sum()
    check("loss has grad_fn", loss.requires_grad and loss.grad_fn is not None)
    loss.backward()

    xc = x.detach().clone().requires_grad_(True)
    yc = y.detach().clone().requires_grad_(True)
    (xc @ yc).sum().backward()

    check("grad allocated on device",
          xd.grad is not None and xd.grad.device.type == "ijrsdk")
    close("matmul grad x", xd.grad.cpu(), xc.grad)
    close("matmul grad y", yd.grad.cpu(), yc.grad)

    # elementwise chain: ((a + a) * a).sum()
    a = torch.tensor([1.0, 2.0, 3.0], requires_grad=True)
    ad = a.detach().to("ijrsdk").requires_grad_(True)
    ((ad + ad) * ad).sum().backward()
    ((a + a) * a).sum().backward()
    close("elementwise grad", ad.grad.cpu(), a.grad)


def test_cpu_roundtrip():
    src = torch.arange(6, dtype=torch.float32).reshape(2, 3)
    t = src.to("ijrsdk")
    c = t.cpu()
    check("cpu() is a plain tensor", type(c) is torch.Tensor)
    check("cpu() device", c.device.type == "cpu")
    close("cpu() value", c, src)

    back = c.to("ijrsdk")
    check("back on device", back.device.type == "ijrsdk")
    close("roundtrip value", back.cpu(), src)

    # gradients flow through the cpu copy
    t2 = src.detach().to("ijrsdk").requires_grad_(True)
    t2.cpu().sum().backward()
    close("grad through cpu copy", t2.grad.cpu(), torch.ones(2, 3))


def test_views():
    src = torch.arange(6, dtype=torch.float32).reshape(2, 3)
    t = src.to("ijrsdk")
    v = t.t()
    check("view device", v.device.type == "ijrsdk")
    check("view shares storage", v.data_ptr() == t.data_ptr())
    close("view value", v.cpu(), src.t())
    close("contiguous of view", v.contiguous().cpu(), src.t().contiguous())

    # a view of a slice keeps the slice's storage offset (as_strided with no
    # explicit offset must preserve it, like ATen)
    src3 = torch.arange(24, dtype=torch.float32).reshape(2, 3, 4)
    big = src3.to("ijrsdk")
    sl = big[1]
    check("slice offset", sl.storage_offset() == 12)
    check("transpose of a slice keeps the offset", sl.t().storage_offset() == 12)
    close("transpose of a slice", sl.t().cpu(), src3[1].t())
    close("slice matmul", (sl @ sl.t()).cpu(), src3[1] @ src3[1].t())


def test_fallback_views():
    # aten::view is a backend op: it has no composite kernel, so it goes
    # through the fallback.  The fallback must hand back a view of the base,
    # not an independent copy.
    t = torch.arange(6, dtype=torch.float32).reshape(2, 3).to("ijrsdk")
    v = t.view(6)
    check("view is a device tensor", v.device.type == "ijrsdk")
    check("fallback view shares storage", v.data_ptr() == t.data_ptr())
    with torch.no_grad():
        v.fill_(9.0)
    close("write through a fallback view reaches the base", t.cpu(),
          torch.full((2, 3), 9.0))


def test_copy_from_and_resize():
    src = torch.arange(6, dtype=torch.float32).reshape(2, 3)

    dst = torch.empty(0, device="ijrsdk")
    torch.ops.aten._copy_from_and_resize(src, dst)
    check("resized the device tensor", dst.shape == (2, 3))
    close("cpu -> device copy", dst.cpu(), src)

    dst_cpu = torch.empty(0)
    torch.ops.aten._copy_from_and_resize(dst, dst_cpu)
    check("resized the cpu tensor", dst_cpu.shape == (2, 3))
    close("device -> cpu copy", dst_cpu, src)


def test_resize():
    t = torch.arange(6, dtype=torch.float32).reshape(2, 3).to("ijrsdk").t()
    before = t.stride()
    t.resize_(t.size())
    check("resize_ to the same size keeps strides", t.stride() == before)

    t.resize_((5, 2))
    check("resize_ to a new size is contiguous",
          t.shape == (5, 2) and t.stride() == (2, 1))
    t.fill_(1.0)
    close("resized tensor is usable", t.cpu(), torch.ones(5, 2))


def test_device_rng():
    torch.ijrsdk.manual_seed_all(7)
    a = torch.randn(5, device="ijrsdk")
    torch.ijrsdk.manual_seed_all(7)
    b = torch.randn(5, device="ijrsdk")
    check("same device seed, same values", torch.equal(a, b))
    check("values on device", a.device.type == "ijrsdk")

    state = torch.ijrsdk.get_rng_state()
    check("rng state is a byte tensor",
          state.dtype == torch.uint8 and state.numel() > 0)
    c = torch.randn(3, device="ijrsdk")
    torch.ijrsdk.set_rng_state(state)
    d = torch.randn(3, device="ijrsdk")
    check("rng state round trip", torch.equal(c, d))

    # the device generator is independent of the cpu generator
    torch.manual_seed(1234)
    cpu_state = torch.get_rng_state()
    torch.ijrsdk.manual_seed_all(99)
    x1 = torch.randn(4, device="ijrsdk")
    check("device rng does not consume cpu rng",
          torch.equal(torch.get_rng_state(), cpu_state))
    torch.ijrsdk.manual_seed_all(99)
    x2 = torch.randn(4, device="ijrsdk")
    check("device rng is deterministic", torch.equal(x1, x2))

    # an explicit device generator
    g = torch.Generator(device="ijrsdk")
    g.manual_seed(5)
    r1 = torch.randn(4, device="ijrsdk", generator=g)
    g.manual_seed(5)
    r2 = torch.randn(4, device="ijrsdk", generator=g)
    check("explicit device generator is deterministic", torch.equal(r1, r2))

    r = torch.rand(64, device="ijrsdk")
    check("rand in [0, 1)", bool((r >= 0).all() and (r < 1).all()))


def test_float64():
    a = torch.randn(3, 4, dtype=torch.float64)
    b = torch.randn(4, 2, dtype=torch.float64)
    ad, bd = a.to("ijrsdk"), b.to("ijrsdk")
    check("float64 on device",
          ad.device.type == "ijrsdk" and ad.dtype == torch.float64)

    rd.ROUTE_LOG = []
    c = ad @ bd
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 matmul routed through IjrSDK, got %r" % (routes,),
          "matmul" in routes)
    close("f64 matmul", c.cpu(), a @ b, tol=1e-12)

    rd.ROUTE_LOG = []
    s = ad + ad
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 add routed through IjrSDK, got %r" % (routes,),
          "vecadd" in routes)
    close("f64 add", s.cpu(), a + a, tol=1e-12)

    for name, got, want in [
        ("mul", ad * ad, a * a),
        ("sub", ad - ad, a - a),
        ("div", ad / (ad + 1), a / (a + 1)),
        ("sqrt", ad.abs().sqrt(), a.abs().sqrt()),
        ("exp", ad.exp(), a.exp()),
    ]:
        check("%s stays float64" % name, got.dtype == torch.float64)
        close("f64 %s" % name, got.cpu(), want, tol=1e-12)

    # ops without an f64 bridge export still work (generic fallback)
    close("f64 abs", ad.abs().cpu(), a.abs(), tol=1e-12)
    close("f64 tanh", ad.tanh().cpu(), a.tanh(), tol=1e-12)

    # the remaining f64 bridge exports route through IjrSDK too
    n64 = torch.tensor([1.5, -2.0, 0.25], dtype=torch.float64).to("ijrsdk")
    rd.ROUTE_LOG = []
    got = -n64
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 neg routed, got %r" % (routes,), "neg" in routes)
    close("f64 neg value", got.cpu(), -n64.cpu(), tol=1e-12)

    l64 = torch.tensor([1.0, 2.0, 4.0], dtype=torch.float64).to("ijrsdk")
    rd.ROUTE_LOG = []
    got = l64.log()
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 log routed, got %r" % (routes,), "log" in routes)
    close("f64 log value", got.cpu(), torch.log(l64.cpu()), tol=1e-12)

    r64 = torch.tensor([-1.0, 0.5, 2.0], dtype=torch.float64).to("ijrsdk")
    rd.ROUTE_LOG = []
    got = r64.relu()
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 relu routed, got %r" % (routes,), "relu" in routes)
    close("f64 relu value", got.cpu(), torch.relu(r64.cpu()), tol=1e-12)

    rd.ROUTE_LOG = []
    got = ad.sum()
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 sum routed, got %r" % (routes,), "sum" in routes)
    check("f64 sum dtype", got.dtype == torch.float64)
    close("f64 sum value", got.cpu(), a.sum(), tol=1e-12)

    rd.ROUTE_LOG = []
    got = torch.dot(l64, l64)
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 dot routed, got %r" % (routes,), "dot" in routes)
    close("f64 dot value", got.cpu(), torch.dot(l64.cpu(), l64.cpu()),
          tol=1e-12)

    rd.ROUTE_LOG = []
    got = torch.softmax(l64, 0)
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 softmax routed, got %r" % (routes,), "softmax" in routes)
    close("f64 softmax value", got.cpu(), torch.softmax(l64.cpu(), 0),
          tol=1e-12)

    # abs / max / min (ABI 4)
    v64 = torch.tensor([-1.5, 0.0, 2.5], dtype=torch.float64).to("ijrsdk")
    rd.ROUTE_LOG = []
    got = v64.abs()
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 abs routed, got %r" % (routes,), "abs" in routes)
    close("f64 abs value", got.cpu(), v64.cpu().abs(), tol=1e-12)

    o64 = torch.tensor([2.0, 1.0, 4.0], dtype=torch.float64).to("ijrsdk")
    rd.ROUTE_LOG = []
    got = torch.maximum(v64, o64)
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 max routed, got %r" % (routes,), "max" in routes)
    close("f64 max value", got.cpu(), torch.maximum(v64.cpu(), o64.cpu()),
          tol=1e-12)

    rd.ROUTE_LOG = []
    got = torch.minimum(v64, o64)
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 min routed, got %r" % (routes,), "min" in routes)
    close("f64 min value", got.cpu(), torch.minimum(v64.cpu(), o64.cpu()),
          tol=1e-12)

    # scale is the aten mul.Scalar spelling
    rd.ROUTE_LOG = []
    got = torch.ops.aten.mul.Scalar(v64, 3.0)
    routes = list(rd.ROUTE_LOG)
    rd.ROUTE_LOG = None
    check("f64 scale routed, got %r" % (routes,), "scale" in routes)
    close("f64 scale value", got.cpu(), v64.cpu() * 3.0, tol=1e-12)

    # autograd in double precision
    xd = a.detach().clone().to("ijrsdk").requires_grad_(True)
    (xd @ xd.t()).sum().backward()
    xc = a.detach().clone().requires_grad_(True)
    (xc @ xc.t()).sum().backward()
    close("f64 autograd", xd.grad.cpu(), xc.grad, tol=1e-10)


def test_half_dtypes():
    # float16/bfloat16 have no IjrSDK kernels of their own: the device runs
    # the float32 ones and converts around them.  Values, routing and the
    # autograd dtype must all survive.
    for dt, tol in ((torch.float16, 0.005), (torch.bfloat16, 0.02)):
        a = torch.randn(3, 4)
        b = torch.randn(4, 2)
        ah, bh = a.to(dt), b.to(dt)
        ad, bd = ah.to("ijrsdk"), bh.to("ijrsdk")
        check("%s on device" % dt,
              ad.device.type == "ijrsdk" and ad.dtype == dt)

        rd.ROUTE_LOG = []
        c = ad @ bd
        routes = list(rd.ROUTE_LOG)
        rd.ROUTE_LOG = None
        check("%s matmul routed through IjrSDK, got %r" % (dt, routes),
              "matmul" in routes)
        check("%s matmul dtype" % dt, c.dtype == dt)
        close("%s matmul" % dt, c.cpu().float(), ah.float() @ bh.float(), tol)

        rd.ROUTE_LOG = []
        add = ad + ad
        routes = list(rd.ROUTE_LOG)
        rd.ROUTE_LOG = None
        check("%s add routed through IjrSDK, got %r" % (dt, routes),
              "vecadd" in routes)
        for name, got, want in [
            ("add", add, ah.float() + ah.float()),
            ("mul", ad * ad, ah.float() * ah.float()),
            ("relu", ad.relu(), torch.relu(ah).float()),
            ("exp", ad.exp(), torch.exp(ah).float()),
            ("neg", -ad, -ah.float()),
            ("abs", ad.abs(), ah.float().abs()),
            ("tanh", ad.tanh(), torch.tanh(ah).float()),
        ]:
            check("%s %s dtype" % (dt, name), got.dtype == dt)
            close("%s %s" % (dt, name), got.cpu().float(), want, tol)

        rd.ROUTE_LOG = []
        s = ad.sum()
        routes = list(rd.ROUTE_LOG)
        rd.ROUTE_LOG = None
        check("%s sum routed through IjrSDK, got %r" % (dt, routes),
              "sum" in routes)
        check("%s sum dtype" % dt, s.dtype == dt)
        close("%s sum" % dt, s.cpu().float(), ah.float().sum(), tol)

        v = torch.randn(5).to(dt).to("ijrsdk")
        sm = torch.softmax(v, 0)
        check("%s softmax dtype" % dt, sm.dtype == dt)
        close("%s softmax" % dt, sm.cpu().float(),
              torch.softmax(v.cpu().float(), 0), tol)
        d = torch.dot(v, v)
        check("%s dot dtype" % dt, d.dtype == dt)
        close("%s dot" % dt, d.cpu().float(),
              torch.dot(v.cpu().float(), v.cpu().float()), tol)

        # autograd: same graph on the device and on cpu, gradients in dt
        x = torch.randn(3, 4)
        y = torch.randn(4, 3)
        xd = x.to(dt).to("ijrsdk").requires_grad_(True)
        yd = y.to(dt).to("ijrsdk").requires_grad_(True)
        (xd @ yd).sum().backward()
        xc = x.to(dt).float().requires_grad_(True)
        yc = y.to(dt).float().requires_grad_(True)
        (xc @ yc).sum().backward()
        check("%s grad dtype" % dt,
              xd.grad.dtype == dt and yd.grad.dtype == dt)
        close("%s matmul grad x" % dt, xd.grad.cpu().float(), xc.grad, tol)
        close("%s matmul grad y" % dt, yd.grad.cpu().float(), yc.grad, tol)


def test_gpu_backend():
    if not os.path.exists("/dev/dri"):
        print("skip test_gpu_backend (no /dev/dri)")
        return
    rd.set_backend("gpu")
    try:
        check("backend is gpu", rd.backend() == 1)
        check("backend name is gpu", rd.backend_name() == "gpu")
        check("torch.ijrsdk sees the switch", torch.ijrsdk.backend() == 1)

        a = torch.randn(4, 5)
        b = torch.randn(5, 3)
        ad, bd = a.to("ijrsdk"), b.to("ijrsdk")

        rd.ROUTE_LOG = []
        c = ad @ bd
        routes = list(rd.ROUTE_LOG)
        rd.ROUTE_LOG = None
        check("gpu matmul still routed through IjrSDK, got %r" % (routes,),
              "matmul" in routes)
        close("gpu matmul", c.cpu(), a @ b, tol=1e-2)

        close("gpu add", (ad + ad).cpu(), a + a, tol=1e-2)
        close("gpu mul", (ad * ad).cpu(), a * a, tol=1e-2)
        close("gpu relu", ad.relu().cpu(), torch.relu(a), tol=1e-2)
        close("gpu exp", ad.exp().cpu(), a.exp(), tol=1e-2)
        close("gpu softmax", torch.softmax(ad.flatten(), 0).cpu(),
              torch.softmax(a.flatten(), 0), tol=1e-2)

        # autograd on the GPU compute path
        x = torch.randn(3, 4)
        xd = x.to("ijrsdk").detach().requires_grad_(True)
        (xd @ xd.t()).sum().backward()
        xc = x.clone().requires_grad_(True)
        (xc @ xc.t()).sum().backward()
        check("gpu autograd produced a grad", xd.grad is not None)
        close("gpu autograd", xd.grad.cpu(), xc.grad, tol=1e-2)

        # Sizes outside the SDK GPU envelope (one wave, 4 KiB buffers) must
        # still be correct: the bridge keeps them on the CPU kernels.
        big = torch.randn(262144)
        bd = big.to("ijrsdk")
        close("gpu backend, big add", (bd + bd).cpu(), big + big, tol=1e-3)
        m = torch.randn(256, 256)
        close("gpu backend, big matmul",
              (m.to("ijrsdk") @ m.to("ijrsdk")).cpu(), m @ m, tol=1e-2)
    except RuntimeError as exc:
        # the AMD device may be present but unusable
        print("skip test_gpu_backend (%s)" % str(exc).splitlines()[0][:120])
    finally:
        rd.set_backend("cpu")
    check("backend restored to cpu", rd.backend() == 0)


def test_aten_coverage():
    from torch_ijrsdk import torch_ext
    torch_ext.register()
    exported = set(torch_ext.OPS)
    check("the extension exports ops", len(exported) >= 15)
    missing = sorted(exported - set(rd.IJRSDK_ATEN_COVERAGE))
    check("every exported op is mapped to an aten kernel, missing %r"
          % (missing,), not missing)
    from torch._C import DispatchKey
    for op, kernels in sorted(rd.IJRSDK_ATEN_COVERAGE.items()):
        for name in kernels:
            check("%s (%s) has a PrivateUse1 kernel" % (name, op),
                  torch._C._dispatch_has_kernel_for_dispatch_key(
                      "aten::" + name, DispatchKey.PrivateUse1))


def main():
    tests = [test_creation, test_fill, test_ijrsdk_matmul, test_ijrsdk_add,
             test_autograd, test_cpu_roundtrip, test_views,
             test_fallback_views, test_copy_from_and_resize, test_resize,
             test_device_rng, test_float64, test_half_dtypes,
             test_aten_coverage, test_gpu_backend]
    for test in tests:
        test()
        print("ok  %s" % test.__name__)
    print("real device ok (ijrsdk as PrivateUse1, torch %s)" % torch.__version__)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
