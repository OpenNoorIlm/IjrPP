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


def routing(fn):
    """Run fn and return (result, names of the ops routed to IjrSDK).

    The compute kernels are C++ and bump counters in the extension.
    """
    rd.reset_routes()
    result = fn()
    return result, [name for name, n in rd.route_counts().items() if n]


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

    c, routes = routing(lambda: ad @ bd)
    check("matmul routed through IjrSDK, got %r" % (routes,), "matmul" in routes)
    check("matmul device", c.device.type == "ijrsdk")
    close("matmul value", c.cpu(), a @ b)

    # non-contiguous operands are materialized before the bridge reads them
    c2, routes = routing(lambda: ad @ bd.t().t())
    check("non-contiguous matmul routed", "matmul" in routes)
    close("non-contiguous matmul value", c2.cpu(), a @ b)


def test_ijrsdk_add():
    a = torch.randn(3, 4)
    b = torch.randn(3, 4)
    ad, bd = a.to("ijrsdk"), b.to("ijrsdk")

    c, routes = routing(lambda: ad + bd)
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

    c, routes = routing(lambda: ad @ bd)
    check("f64 matmul routed through IjrSDK, got %r" % (routes,),
          "matmul" in routes)
    close("f64 matmul", c.cpu(), a @ b, tol=1e-12)

    s, routes = routing(lambda: ad + ad)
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
    got, routes = routing(lambda: -n64)
    check("f64 neg routed, got %r" % (routes,), "neg" in routes)
    close("f64 neg value", got.cpu(), -n64.cpu(), tol=1e-12)

    l64 = torch.tensor([1.0, 2.0, 4.0], dtype=torch.float64).to("ijrsdk")
    got, routes = routing(lambda: l64.log())
    check("f64 log routed, got %r" % (routes,), "log" in routes)
    close("f64 log value", got.cpu(), torch.log(l64.cpu()), tol=1e-12)

    r64 = torch.tensor([-1.0, 0.5, 2.0], dtype=torch.float64).to("ijrsdk")
    got, routes = routing(lambda: r64.relu())
    check("f64 relu routed, got %r" % (routes,), "relu" in routes)
    close("f64 relu value", got.cpu(), torch.relu(r64.cpu()), tol=1e-12)

    got, routes = routing(lambda: ad.sum())
    check("f64 sum routed, got %r" % (routes,), "sum" in routes)
    check("f64 sum dtype", got.dtype == torch.float64)
    close("f64 sum value", got.cpu(), a.sum(), tol=1e-12)

    got, routes = routing(lambda: torch.dot(l64, l64))
    check("f64 dot routed, got %r" % (routes,), "dot" in routes)
    close("f64 dot value", got.cpu(), torch.dot(l64.cpu(), l64.cpu()),
          tol=1e-12)

    got, routes = routing(lambda: torch.softmax(l64, 0))
    check("f64 softmax routed, got %r" % (routes,), "softmax" in routes)
    close("f64 softmax value", got.cpu(), torch.softmax(l64.cpu(), 0),
          tol=1e-12)

    # abs / max / min (ABI 4)
    v64 = torch.tensor([-1.5, 0.0, 2.5], dtype=torch.float64).to("ijrsdk")
    got, routes = routing(lambda: v64.abs())
    check("f64 abs routed, got %r" % (routes,), "abs" in routes)
    close("f64 abs value", got.cpu(), v64.cpu().abs(), tol=1e-12)

    o64 = torch.tensor([2.0, 1.0, 4.0], dtype=torch.float64).to("ijrsdk")
    got, routes = routing(lambda: torch.maximum(v64, o64))
    check("f64 max routed, got %r" % (routes,), "max" in routes)
    close("f64 max value", got.cpu(), torch.maximum(v64.cpu(), o64.cpu()),
          tol=1e-12)

    got, routes = routing(lambda: torch.minimum(v64, o64))
    check("f64 min routed, got %r" % (routes,), "min" in routes)
    close("f64 min value", got.cpu(), torch.minimum(v64.cpu(), o64.cpu()),
          tol=1e-12)

    # scale is the aten mul.Scalar spelling
    got, routes = routing(lambda: torch.ops.aten.mul.Scalar(v64, 3.0))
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

        c, routes = routing(lambda: ad @ bd)
        check("%s matmul routed through IjrSDK, got %r" % (dt, routes),
              "matmul" in routes)
        check("%s matmul dtype" % dt, c.dtype == dt)
        close("%s matmul" % dt, c.cpu().float(), ah.float() @ bh.float(), tol)

        add, routes = routing(lambda: ad + ad)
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

        s, routes = routing(lambda: ad.sum())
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

        c, routes = routing(lambda: ad @ bd)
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


def test_training():
    """A full tiny training run on the device, matched against cpu.

    An MLP trained with nn.CrossEntropyLoss and Adam, i.e. the ordinary
    training loop - forward, loss, backward, optimizer step - with every
    tensor on the ijrsdk device.  The cpu run starts from the same weights
    and data, so gradients, losses and the final parameters must agree at
    every step.  This is the end-to-end proof: the device runs real training
    code, not just individual ops.
    """
    def make_net():
        # deterministic init, identical for the cpu and device nets
        torch.manual_seed(1)
        return torch.nn.Sequential(
            torch.nn.Linear(8, 16), torch.nn.ReLU(),
            torch.nn.Linear(16, 4))

    # A 4-class blob problem the MLP can actually learn.
    # Data is made on the cpu and moved: torch.manual_seed does not seed the
    # device generator (use torch.ijrsdk.manual_seed_all for that), so making
    # it on the device would train on different data.
    torch.manual_seed(0)
    centers = torch.randn(4, 8) * 2
    y = torch.randint(0, 4, (48,))
    x = centers[y] + torch.randn(48, 8) * 0.7

    net_c = make_net()
    net_d = make_net().to("ijrsdk")
    net_d.load_state_dict(net_c.state_dict())
    xd, yd = x.to("ijrsdk"), y.to("ijrsdk")

    loss_fn = torch.nn.CrossEntropyLoss()
    opt_c = torch.optim.Adam(net_c.parameters(), lr=0.02)
    opt_d = torch.optim.Adam(net_d.parameters(), lr=0.02)

    # clamp is a native kernel (maximum then minimum against a constant)
    z = torch.tensor([-2.0, -0.5, 0.0, 0.5, 2.0])
    zd = z.to("ijrsdk")
    close("clamp both bounds", zd.clamp(-1.0, 1.0).cpu(), z.clamp(-1.0, 1.0))
    close("clamp min only", zd.clamp(min=-1.0).cpu(), z.clamp(min=-1.0))
    close("clamp max only", zd.clamp(max=1.0).cpu(), z.clamp(max=1.0))

    rd.reset_routes()
    losses_c, losses_d = [], []
    for step in range(30):
        opt_c.zero_grad()
        opt_d.zero_grad()
        loss_c = loss_fn(net_c(x), y)
        loss_d = loss_fn(net_d(xd), yd)
        loss_c.backward()
        loss_d.backward()

        # the gradients agree at every step (backward through the device)
        for (name, pc), (_, pd) in zip(net_c.named_parameters(),
                                      net_d.named_parameters()):
            check("%s grad is on device" % name,
                  pd.grad is not None and pd.grad.device.type == "ijrsdk")
            close("%s grad step %d" % (name, step), pd.grad.cpu(), pc.grad,
                  tol=1e-4)

        # gradient clipping - a common training pattern - with clamp, a
        # native device kernel built from the SDK max/min kernels
        for p in net_c.parameters():
            if p.grad is not None:
                p.grad = p.grad.clamp(-0.5, 0.5)
        for p in net_d.parameters():
            if p.grad is not None:
                p.grad = p.grad.clamp(-0.5, 0.5)

        opt_c.step()
        opt_d.step()
        losses_c.append(float(loss_c.detach()))
        losses_d.append(float(loss_d.detach()))

    # the loss curve matches and the run actually learns the problem
    for step, (lc, ld) in enumerate(zip(losses_c, losses_d)):
        if abs(lc - ld) > 1e-4:
            raise AssertionError("loss step %d: %r != %r" % (step, ld, lc))
    check("loss falls: %r -> %r" % (losses_d[0], losses_d[-1]),
          losses_d[-1] < 0.1 * losses_d[0])
    acc_c = float((net_c(x).argmax(1) == y).float().mean())
    acc_d = float((net_d(xd).argmax(1).cpu() == y).float().mean())
    check("device training reaches full accuracy, got %r" % (acc_d,),
          acc_d == 1.0)
    check("device and cpu accuracy agree, %r vs %r" % (acc_d, acc_c),
          acc_d == acc_c)

    # and so do the trained parameters
    for (name, pc), (_, pd) in zip(net_c.named_parameters(),
                                  net_d.named_parameters()):
        check("%s stays on device" % name, pd.device.type == "ijrsdk")
        close("%s after training" % name, pd.cpu(), pc, tol=1e-4)

    # the training steps really went through the native kernels - the model
    # ops and the loss: log_softmax, gather, comparison and where/select
    routes = {name for name, n in rd.route_counts().items() if n}
    check("training routed native kernels, got %r" % (sorted(routes),),
          {"matmul", "relu", "max", "min", "log_softmax", "log_softmax_bwd",
           "gather", "cmp", "select", "threshold_backward", "add_", "mul_",
           "div_", "addcmul_", "addcdiv_", "lerp_"} <= routes)

    # inference after training agrees too
    close("trained logits", net_d(xd).cpu(), net_c(x), tol=1e-4)


def test_loss_ops():
    """The loss pieces: comparisons, where/select, log_softmax, nll_loss.

    Each is checked against the cpu result and for the route counter.
    """
    # ---- comparisons (broadcasting, bool result, native)
    a = torch.randn(3, 4)
    b = torch.randn(4)
    ad, bd = a.to("ijrsdk"), b.to("ijrsdk")
    for name, got, want in [
            ("lt", ad < bd, a < b), ("le", ad <= bd, a <= b),
            ("gt", ad > bd, a > b), ("ge", ad >= bd, a >= b),
            ("eq", ad == bd, a == b), ("ne", ad != bd, a != b)]:
        check("%s device" % name, got.device.type == "ijrsdk")
        check("%s dtype" % name, got.dtype == torch.bool)
        check("%s value" % name, torch.equal(got.cpu(), want))
    _, routes = routing(lambda: ad < bd)
    check("lt routed through IjrSDK, got %r" % (routes,), "cmp" in routes)

    # ---- where / select, tensor and both scalar forms
    cond = torch.rand(3, 4) > 0.5
    x, y = torch.randn(3, 4), torch.randn(3, 4)
    cd, xd, yd = cond.to("ijrsdk"), x.to("ijrsdk"), y.to("ijrsdk")
    got, routes = routing(lambda: torch.where(cd, xd, yd))
    check("where routed through IjrSDK, got %r" % (routes,), "select" in routes)
    close("where tensor", got.cpu(), torch.where(cond, x, y))
    close("where scalar self", torch.where(cd, 2.0, yd).cpu(),
          torch.where(cond, 2.0, y))
    close("where scalar other", torch.where(cd, xd, -1.0).cpu(),
          torch.where(cond, x, -1.0))

    # ---- log_softmax on the last dim of 1d/2d/3d, forward and backward
    for shape, dim in (((5,), 0), ((3, 5), 1), ((2, 3, 5), -1)):
        src = torch.randn(*shape)
        sd = src.to("ijrsdk").detach().requires_grad_(True)
        sc = src.detach().clone().requires_grad_(True)
        got, routes = routing(lambda: torch.log_softmax(sd, dim))
        check("log_softmax %r routed, got %r" % (shape, routes),
              "log_softmax" in routes)
        close("log_softmax %r" % (shape,), got.cpu(),
              torch.log_softmax(sc, dim), tol=1e-5)

        g = torch.randn(*shape)
        sd.grad = None
        _, broutes = routing(
            lambda: torch.log_softmax(sd, dim).backward(g.to("ijrsdk")))
        check("log_softmax backward %r routed, got %r" % (shape, broutes),
              "log_softmax_bwd" in broutes)
        torch.log_softmax(sc, dim).backward(g)
        close("log_softmax backward %r" % (shape,), sd.grad.cpu(), sc.grad,
              tol=1e-5)

    # any dimension is native: the tensor is moved so `dim` is last, the
    # kernel runs, and the shape is moved back
    for shape, dim in (((3, 4), 0), ((2, 3, 4), 1), ((2, 3, 4), -2)):
        src = torch.randn(*shape)
        sd = src.to("ijrsdk").detach().requires_grad_(True)
        sc = src.detach().clone().requires_grad_(True)
        got, routes = routing(lambda: torch.log_softmax(sd, dim))
        check("log_softmax %r dim %d routed, got %r" % (shape, dim, routes),
              "log_softmax" in routes)
        close("log_softmax %r dim %d" % (shape, dim), got.cpu(),
              torch.log_softmax(sc, dim), tol=1e-5)
        sd.grad = None
        got.sum().backward()
        torch.log_softmax(sc, dim).sum().backward()
        close("log_softmax %r dim %d backward" % (shape, dim), sd.grad.cpu(),
              sc.grad, tol=1e-5)

    # ---- nll_loss: every reduction, with and without ignore_index
    for reduction in ("none", "mean", "sum"):
        for ign in (-100, 1):
            lp = torch.log_softmax(torch.randn(6, 4), 1)
            target = torch.tensor([0, 2, 1, 3, 2, 0])
            if ign == 1:
                target[3] = 1
                target[5] = 1
            lpd = lp.detach().clone().to("ijrsdk").requires_grad_(True)
            lpc = lp.detach().clone().requires_grad_(True)
            td = target.to("ijrsdk")
            got, routes = routing(
                lambda: torch.nn.functional.nll_loss(lpd, td,
                                                    reduction=reduction,
                                                    ignore_index=ign))
            want = torch.nn.functional.nll_loss(lpc, target,
                                               reduction=reduction,
                                               ignore_index=ign)
            check("nll %s ignore=%d routed gather, got %r"
                  % (reduction, ign, routes), "gather" in routes)
            check("nll %s ignore=%d routed cmp/select, got %r"
                  % (reduction, ign, routes),
                  {"cmp", "select"} <= set(routes))
            close("nll %s ignore=%d" % (reduction, ign), got.cpu(), want)
            torch.autograd.backward(got, torch.ones_like(got))
            torch.autograd.backward(want, torch.ones_like(want))
            close("nll grad %s ignore=%d" % (reduction, ign), lpd.grad.cpu(),
                  lpc.grad)

    # ---- nll_loss with a weight tensor: native, forward and backward
    for reduction in ("none", "mean", "sum"):
        lp = torch.log_softmax(torch.randn(6, 4), 1)
        target = torch.tensor([0, 2, 1, 3, 2, 0])
        w = torch.tensor([1.0, 2.0, 3.0, 4.0])
        lpd = lp.detach().clone().to("ijrsdk").requires_grad_(True)
        lpc = lp.detach().clone().requires_grad_(True)
        got, routes = routing(
            lambda: torch.nn.functional.nll_loss(
                lpd, target.to("ijrsdk"), w.to("ijrsdk"), reduction=reduction))
        want = torch.nn.functional.nll_loss(lpc, target, w,
                                           reduction=reduction)
        check("weighted nll %s routed gather, got %r" % (reduction, routes),
              "gather" in routes)
        close("weighted nll %s" % reduction, got.cpu(), want)
        torch.autograd.backward(got, torch.ones_like(got))
        torch.autograd.backward(want, torch.ones_like(want))
        close("weighted nll grad %s" % reduction, lpd.grad.cpu(), lpc.grad)

    # ---- nll_loss2d: [N, C, H, W] input, [N, H, W] target
    for reduction in ("none", "mean", "sum"):
        for use_weight in (False, True):
            src = torch.log_softmax(torch.randn(3, 5, 4, 2), 1)
            target = torch.randint(0, 5, (3, 4, 2))
            w = torch.rand(5) + 0.5 if use_weight else None
            sd = src.detach().clone().to("ijrsdk").requires_grad_(True)
            sc = src.detach().clone().requires_grad_(True)
            wd = w.to("ijrsdk") if w is not None else None
            got, routes = routing(
                lambda: torch.nn.functional.nll_loss(
                    sd, target.to("ijrsdk"), wd, reduction=reduction))
            want = torch.nn.functional.nll_loss(sc, target, w,
                                               reduction=reduction)
            check("nll2d %s weight=%r routed gather, got %r"
                  % (reduction, use_weight, routes), "gather" in routes)
            close("nll2d %s weight=%r" % (reduction, use_weight), got.cpu(),
                  want)
            torch.autograd.backward(got, torch.ones_like(got))
            torch.autograd.backward(want, torch.ones_like(want))
            close("nll2d grad %s weight=%r" % (reduction, use_weight),
                  sd.grad.cpu(), sc.grad)

    # ---- threshold_backward (relu backward): native cmp + select
    src = torch.randn(4, 5)
    sd = src.to("ijrsdk").detach().requires_grad_(True)
    sc = src.detach().clone().requires_grad_(True)
    got, routes = routing(lambda: torch.relu(sd))
    check("relu routed, got %r" % (routes,), "relu" in routes)
    g = torch.randn(4, 5)
    sd.grad = None
    _, broutes = routing(lambda: torch.relu(sd).backward(g.to("ijrsdk")))
    check("relu backward routed natively, got %r" % (broutes,),
          {"threshold_backward", "cmp", "select"} <= set(broutes))
    torch.relu(sc).backward(g)
    close("relu backward grad", sd.grad.cpu(), sc.grad)
    close("threshold_backward value",
          torch.ops.aten.threshold_backward(g.to("ijrsdk"), sd.detach(), 0.0)
          .cpu(), torch.ops.aten.threshold_backward(g, sc.detach(), 0.0))

    # ---- f64 and half losses are native too (f64 ABI 7; half computes f32)
    for dt, tol in ((torch.float64, 1e-12), (torch.float16, 5e-3)):
        a = torch.randn(3, 4).to(dt)
        b = torch.randn(3, 4).to(dt)
        ad, bd = a.to("ijrsdk"), b.to("ijrsdk")
        got, routes = routing(lambda: ad < bd)
        check("%s comparison routed cmp, got %r" % (dt, routes),
              "cmp" in routes)
        check("%s comparison value" % dt, torch.equal(got.cpu(), a < b))

        lp = torch.log_softmax(torch.randn(6, 4).to(dt), 1)
        lpd = lp.to("ijrsdk").requires_grad_(True)
        lpc = lp.clone().requires_grad_(True)
        got, routes = routing(lambda: torch.log_softmax(lpd, 1))
        check("%s log_softmax routed, got %r" % (dt, routes),
              "log_softmax" in routes)
        close("%s log_softmax" % dt, got.cpu().float(),
              torch.log_softmax(lpc, 1).float(), tol)

        t = torch.tensor([0, 2, 1, 3, 2, 0])
        got, routes = routing(
            lambda: torch.nn.functional.nll_loss(lpd, t.to("ijrsdk")))
        check("%s nll routed gather, got %r" % (dt, routes),
              "gather" in routes)
        close("%s nll" % dt, got.cpu().float(),
              torch.nn.functional.nll_loss(lpc, t).float(), tol)

    # ---- nll_loss_nd: the composite over the native 2-D/4-D kernels
    src = torch.log_softmax(torch.randn(3, 4, 5), 1)
    target = torch.randint(0, 4, (3, 5))
    got, routes = routing(
        lambda: torch.nn.functional.nll_loss(src.to("ijrsdk"),
                                             target.to("ijrsdk")))
    check("nll_loss_nd routed gather, got %r" % (routes,), "gather" in routes)
    close("nll_loss_nd", got.cpu(),
          torch.nn.functional.nll_loss(src, target))

    # ---- div_ with a rounding mode: native div + the floor/trunc kernel
    q = torch.randn(3, 4) * 5.0
    qd, qc = q.clone().to("ijrsdk"), q.clone()
    _, routes = routing(lambda: qd.div_(2.0, rounding_mode="trunc"))
    check("div_ scalar trunc routed, got %r" % (routes,), "div_" in routes)
    qc.div_(2.0, rounding_mode="trunc")
    close("div_ scalar trunc", qd.cpu(), qc)
    qd, qc = q.clone().to("ijrsdk"), q.clone()
    den = torch.full((3, 4), 3.0)
    _, routes = routing(
        lambda: qd.div_(den.to("ijrsdk"), rounding_mode="floor"))
    check("div_ tensor floor routed, got %r" % (routes,), "div_" in routes)
    qc.div_(den, rounding_mode="floor")
    close("div_ tensor floor", qd.cpu(), qc)
    # f64 goes through the Device64 rounding kernels
    qd, qc = q.double().clone().to("ijrsdk"), q.double().clone()
    _, routes = routing(
        lambda: qd.div_(den.double().to("ijrsdk"), rounding_mode="trunc"))
    check("div_ f64 trunc routed, got %r" % (routes,), "div_" in routes)
    qc.div_(den.double(), rounding_mode="trunc")
    close("div_ f64 trunc", qd.cpu(), qc)

    # ---- threshold_backward.grad_input
    gi = torch.empty(4, 5, device="ijrsdk")
    ret = torch.ops.aten.threshold_backward.grad_input(
        g.to("ijrsdk"), sd.detach(), 0.0, grad_input=gi)
    check("threshold_backward.grad_input returns its out tensor",
          ret.data_ptr() == gi.data_ptr())
    close("threshold_backward.grad_input", gi.cpu(),
          torch.ops.aten.threshold_backward(g, sc.detach(), 0.0))

    # every one of these is a real PrivateUse1 kernel now
    for name in ("lt.Tensor", "le.Tensor", "gt.Tensor", "ge.Tensor",
                 "eq.Tensor", "ne.Tensor", "where.self", "_log_softmax",
                 "_log_softmax_backward_data", "nll_loss_forward",
                 "nll_loss_backward", "nll_loss2d_forward",
                 "nll_loss2d_backward", "threshold_backward",
                 "threshold_backward.grad_input", "div_.Tensor_mode",
                 "div_.Scalar_mode"):
        check("%s has a PrivateUse1 kernel" % name,
              torch._C._dispatch_has_kernel_for_dispatch_key(
                  "aten::" + name, torch._C.DispatchKey.PrivateUse1))


def test_inplace_ops():
    """The in-place optimizer kernels: native, and the same as cpu.

    These are what an Adam step is made of (add_, mul_, div_, addcmul_,
    addcdiv_, lerp_), so checking them here pins the optimizer math.
    """
    a = torch.randn(3, 4)
    b = torch.randn(3, 4)
    row = torch.randn(4)
    t1 = torch.randn(3, 4)
    t2 = torch.randn(3, 4) + 0.5
    end = torch.randn(3, 4)
    weight = torch.rand(3, 4)

    def run(name, fn, *others):
        ad = a.clone().to("ijrsdk")
        ac = a.clone()
        od = [o.to("ijrsdk") if torch.is_tensor(o) else o for o in others]
        got, routes = routing(lambda: fn(ad, *od))
        want = fn(ac, *others)
        check("%s is in place" % name, got.data_ptr() == ad.data_ptr())
        check("%s routed through IjrSDK, got %r" % (name, routes),
              bool(routes))
        close(name, got.cpu(), want)
        return routes

    check("add_ route",
          "add_" in run("add_.Tensor", lambda t, u: t.add_(u), b))
    run("add_.Tensor alpha", lambda t, u: t.add_(u, alpha=2.0), b)
    run("add_.Scalar", lambda t: t.add_(0.5))
    check("mul_ route",
          "mul_" in run("mul_.Tensor", lambda t, u: t.mul_(u), b))
    run("mul_.Scalar", lambda t: t.mul_(2.5))
    check("div_ route",
          "div_" in run("div_.Tensor", lambda t, u: t.div_(u), t2))
    run("div_.Scalar", lambda t: t.div_(2.0))
    check("addcmul_ route",
          "addcmul_" in run("addcmul_", lambda t, x, y: t.addcmul_(x, y,
                                                                 value=0.5),
                            t1, t2))
    check("addcdiv_ route",
          "addcdiv_" in run("addcdiv_", lambda t, x, y: t.addcdiv_(x, y,
                                                                 value=0.5),
                            t1, t2))
    # The scalar value is a Scalar argument of both kernels; the only aten
    # overloads with a *scalar operand* are the foreach ones.
    fd = a.clone().to("ijrsdk")
    fc = a.clone()
    rd.reset_routes()
    torch._foreach_addcmul_([fd], [t1.to("ijrsdk")], [t2.to("ijrsdk")], 0.5)
    fc.addcmul_(t1, t2, value=0.5)
    close("_foreach_addcmul_.Scalar", fd.cpu(), fc)
    check("_foreach_addcmul_.Scalar is native, got %r"
          % (sorted({k for k, v in rd.route_counts().items() if v}),),
          "addcmul_" in {k for k, v in rd.route_counts().items() if v})
    rd.reset_routes()
    torch._foreach_addcdiv_([fd], [t1.to("ijrsdk")], [t2.to("ijrsdk")], 0.5)
    fc.addcdiv_(t1, t2, value=0.5)
    close("_foreach_addcdiv_.Scalar", fd.cpu(), fc)
    check("_foreach_addcdiv_.Scalar is native, got %r"
          % (sorted({k for k, v in rd.route_counts().items() if v}),),
          "addcdiv_" in {k for k, v in rd.route_counts().items() if v})
    # ... and the value-scalar form is native in f64 too
    f64d = a.double().clone().to("ijrsdk")
    f64c = a.double().clone()
    rd.reset_routes()
    f64d.addcmul_(t1.double().to("ijrsdk"), t2.double().to("ijrsdk"),
                  value=0.5)
    f64c.addcmul_(t1.double(), t2.double(), value=0.5)
    close("f64 addcmul_", f64d.cpu(), f64c)
    check("f64 addcmul_ route",
          "addcmul_" in {k for k, v in rd.route_counts().items() if v})
    check("lerp_ route",
          "lerp_" in run("lerp_.Tensor", lambda t, e, w: t.lerp_(e, w), end,
                         weight))
    run("lerp_.Scalar", lambda t, e: t.lerp_(e, 0.3), end)
    # an in-place op with a broadcast operand
    check("add_ broadcast route",
          "add_" in run("add_ broadcast", lambda t, u: t.add_(u), row))

    # half computes in f32 and converts the result back
    h = torch.randn(3, 4, dtype=torch.float16)
    hother = torch.randn(3, 4, dtype=torch.float16)
    hd, hc = h.clone().to("ijrsdk"), h.clone()
    got, routes = routing(lambda: hd.add_(hother.to("ijrsdk")))
    check("half add_ routed, got %r" % (routes,), "add_" in routes)
    close("half add_", got.cpu().float(), hc.add_(hother).float(), 5e-3)
    got, routes = routing(lambda: hd.mul_(1.5))
    check("half mul_ routed, got %r" % (routes,), "mul_" in routes)
    close("half mul_", got.cpu().float(), hc.mul_(1.5).float(), 5e-3)

    # an Adam step (the optimizer Adam actually uses these through) matches
    torch.manual_seed(0)
    p_c = torch.randn(4, 3, requires_grad=True)
    p_d = p_c.detach().clone().to("ijrsdk").requires_grad_(True)
    opt_c = torch.optim.Adam([p_c], lr=0.01)
    opt_d = torch.optim.Adam([p_d], lr=0.01)
    rd.reset_routes()
    for _ in range(5):
        g = torch.randn(4, 3)
        p_c.grad = g.clone()
        p_d.grad = g.to("ijrsdk")
        opt_c.step()
        opt_d.step()
    close("Adam parameters", p_d.cpu(), p_c)
    routes = {name for name, n in rd.route_counts().items() if n}
    check("Adam routed its in-place kernels, got %r" % (sorted(routes),),
          {"add_", "mul_", "addcmul_", "addcdiv_", "lerp_"} <= routes)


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
             test_training, test_loss_ops, test_inplace_ops,
             test_aten_coverage, test_gpu_backend]
    for test in tests:
        test()
        print("ok  %s" % test.__name__)
    print("real device ok (ijrsdk as PrivateUse1, torch %s)" % torch.__version__)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
