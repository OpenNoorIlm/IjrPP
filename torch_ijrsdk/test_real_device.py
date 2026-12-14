"""test_real_device.py - the ijrsdk device as a real PrivateUse1 backend.

Run after `make torchsdk-bridge`:  .venv/bin/python -m torch_ijrsdk.test_real_device
(or `make torch-real-device-test`).

Unlike test_device.py (the pure-Python wrapper subclass), every tensor here is
a genuine PrivateUse1 tensor: it has storage allocated by the C++ allocator,
a real data pointer and the device's dispatch key.
"""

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


def main():
    tests = [test_creation, test_fill, test_ijrsdk_matmul, test_ijrsdk_add,
             test_autograd, test_cpu_roundtrip, test_views]
    for test in tests:
        test()
        print("ok  %s" % test.__name__)
    print("real device ok (ijrsdk as PrivateUse1, torch %s)" % torch.__version__)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
