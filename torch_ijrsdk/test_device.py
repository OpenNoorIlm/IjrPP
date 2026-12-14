"""test_device.py - the pure-Python ijrsdk wrapper-subclass device.

Run after `make torchsdk-bridge`:  .venv/bin/python -m torch_ijrsdk.test_device
(or `make torch-device-test`).
"""

import torch

import torch_ijrsdk
import torch_ijrsdk.device as dev
from torch_ijrsdk.device import IjrTensor


def close(name, got, want, tol=0.001):
    if not torch.allclose(got, want, atol=tol, rtol=0.01):
        raise AssertionError("%s mismatch: %r != %r" % (name, got, want))


def check(name, cond):
    if not cond:
        raise AssertionError(name)


def test_creation():
    cpu = torch.tensor([[1.0, 2.0], [3.0, 4.0]])
    t = IjrTensor.from_torch(cpu)
    check("wrapper type", isinstance(t, torch.Tensor))
    check("device type", t.device.type == "ijrsdk")
    check("device index", t.device.index == 0)
    check("inner is cpu", t.to_torch().device.type == "cpu")
    check("shape", t.shape == cpu.shape)
    check("dtype", t.dtype == cpu.dtype)
    check("repr names the device", "ijrsdk" in repr(t))
    check("from_torch is idempotent", IjrTensor.from_torch(t) is t)


def test_basic_ops():
    a = IjrTensor.from_torch(torch.tensor([[1.0, 2.0], [3.0, 4.0]]))
    b = IjrTensor.from_torch(torch.tensor([[0.5, -1.0], [2.0, 0.25]]))
    close("add scalar", a + 1, torch.tensor([[2.0, 3.0], [4.0, 5.0]]))
    close("mul scalar", a * 2, torch.tensor([[2.0, 4.0], [6.0, 8.0]]))
    close("add", a + b, torch.tensor([[1.5, 1.0], [5.0, 4.25]]))
    close("sub", a - b, torch.tensor([[0.5, 3.0], [1.0, 3.75]]))
    close("mul", a * b, torch.tensor([[0.5, -2.0], [6.0, 1.0]]))
    close("div", a / b, torch.tensor([[2.0, -2.0], [1.5, 16.0]]))
    close("matmul", a @ b, torch.tensor([[4.5, -0.5], [9.5, -2.0]]))
    check("sum value", a.sum().item() == 10.0)
    check("sum device", a.sum().device.type == "ijrsdk")
    c = IjrTensor.from_torch(torch.tensor([1.0, 4.0, 9.0]))
    close("exp", c.exp(), torch.tensor([1.0, 4.0, 9.0]).exp())
    close("sqrt", c.sqrt(), torch.tensor([1.0, 2.0, 3.0]))
    close("log", c.log(), torch.tensor([1.0, 4.0, 9.0]).log())
    close("neg", -c, torch.tensor([-1.0, -4.0, -9.0]))
    close("relu", IjrTensor.from_torch(torch.tensor([-1.0, 0.5])).relu(),
          torch.tensor([0.0, 0.5]))
    close("softmax", torch.softmax(c, 0), torch.softmax(torch.tensor([1.0, 4.0, 9.0]), 0))
    # mixing a wrapper with a plain CPU tensor stays on the wrapper's device
    mixed = a + torch.ones(2, 2)
    check("mixed device", isinstance(mixed, IjrTensor) and mixed.device.type == "ijrsdk")
    close("mixed value", mixed, torch.tensor([[2.0, 3.0], [4.0, 5.0]]))
    check("tolist", c.tolist() == [1.0, 4.0, 9.0])
    try:
        import numpy  # noqa: F401
    except ImportError:
        pass
    else:
        check("numpy", list(c.numpy()) == [1.0, 4.0, 9.0])


def test_routing():
    torch_ijrsdk.register()
    a = IjrTensor.from_torch(torch.rand(3, 3))
    b = IjrTensor.from_torch(torch.rand(3, 3) + 0.5)
    one_d = IjrTensor.from_torch(torch.rand(4) + 0.5)
    cases = [
        ("vecadd", lambda: a + b),
        ("mul", lambda: a * b),
        ("sub", lambda: a - b),
        ("div", lambda: a / b),
        ("matmul", lambda: a @ b),
        ("exp", lambda: a.exp()),
        ("sqrt", lambda: a.sqrt()),
        ("log", lambda: a.log()),
        ("neg", lambda: -a),
        ("sum", lambda: a.sum()),
        ("softmax", lambda: torch.softmax(one_d, 0)),
    ]
    for want, fn in cases:
        dev.ROUTE_LOG = []
        fn()
        routes = list(dev.ROUTE_LOG)
        dev.ROUTE_LOG = None
        check("op %r routed through IjrSDK, got %r" % (want, routes), want in routes)


def test_autograd():
    t = IjrTensor.from_torch(torch.tensor([[1.0, 2.0], [3.0, 4.0]], requires_grad=True))
    check("leaf requires grad", t.requires_grad and t.is_leaf)
    s = ((t + 1) * 2).sum()
    check("result requires grad", s.requires_grad and s.grad_fn is not None)
    s.backward()
    check("grad is a wrapper", isinstance(t.grad, IjrTensor))
    close("grad value", t.grad, torch.full((2, 2), 2.0))

    # matmul with two leaves, compared against Torch's own backward
    x = torch.randn(3, 4, requires_grad=True)
    y = torch.randn(4, 2, requires_grad=True)
    wx = IjrTensor.from_torch(x)
    wy = IjrTensor.from_torch(y)
    (wx @ wy).sum().backward()
    (x @ y).sum().backward()
    close("matmul grad a", wx.grad, x.grad)
    close("matmul grad b", wy.grad, y.grad)

    # torch.autograd.grad
    z = IjrTensor.from_torch(torch.tensor([2.0], requires_grad=True))
    (g,) = torch.autograd.grad((z * z).sum(), [z])
    close("autograd.grad", g, torch.tensor([4.0]))


def test_cpu_roundtrip():
    t = IjrTensor.from_torch(torch.tensor([1.0, 2.0], requires_grad=True))
    c = t.cpu()
    check("cpu() is a plain tensor", type(c) is torch.Tensor and c.device.type == "cpu")
    c2 = t.to("cpu")
    check("to(cpu) is a plain tensor", type(c2) is torch.Tensor and c2.device.type == "cpu")
    back = c2.to("ijrsdk")
    check("back on device", isinstance(back, IjrTensor) and back.device.type == "ijrsdk")
    close("roundtrip value", back, torch.tensor([1.0, 2.0]))
    # gradients still flow through the cpu copy back to the wrapper
    t2 = IjrTensor.from_torch(torch.tensor([1.0, 2.0], requires_grad=True))
    t2.cpu().sum().backward()
    close("grad through cpu", t2.grad, torch.ones(2))


def test_indexing_and_scalars():
    t = IjrTensor.from_torch(torch.arange(6.0).reshape(2, 3))
    check("row index", isinstance(t[0], IjrTensor))
    close("row value", t[0], torch.tensor([0.0, 1.0, 2.0]))
    close("column value", t[:, 1], torch.tensor([1.0, 4.0]))
    check("item", t.sum().item() == 15.0)
    check("float()", float(t.sum()) == 15.0)


def test_inplace():
    t = IjrTensor.from_torch(torch.tensor([1.0, 2.0]))
    with torch.no_grad():
        r = t.add_(1)
    check("add_ returns the same wrapper", r is t)
    close("add_ value", t, torch.tensor([2.0, 3.0]))
    t.copy_(torch.tensor([5.0, 6.0]))
    close("copy_ value", t, torch.tensor([5.0, 6.0]))


def test_nn_module():
    torch.manual_seed(0)
    lin_cpu = torch.nn.Linear(4, 3)
    lin_dev = torch.nn.Linear(4, 3)
    lin_dev.load_state_dict(lin_cpu.state_dict())
    lin_dev = lin_dev.to("ijrsdk")
    check("weight on device", isinstance(lin_dev.weight, IjrTensor)
          and lin_dev.weight.device.type == "ijrsdk")

    x = torch.randn(2, 4)
    y_dev = lin_dev(IjrTensor.from_torch(x))
    y_cpu = lin_cpu(x)
    close("linear forward", y_dev, y_cpu)

    y_dev.sum().backward()
    y_cpu.sum().backward()
    close("linear weight grad", lin_dev.weight.grad, lin_cpu.weight.grad)
    close("linear bias grad", lin_dev.bias.grad, lin_cpu.bias.grad)


def test_optimizer():
    torch.manual_seed(1)
    x = torch.randn(16, 4)
    y = torch.randn(16, 1)

    lin_cpu = torch.nn.Linear(4, 1)
    lin_dev = torch.nn.Linear(4, 1)
    lin_dev.load_state_dict(lin_cpu.state_dict())
    lin_dev = lin_dev.to("ijrsdk")

    opt_cpu = torch.optim.Adam(lin_cpu.parameters(), lr=0.05)
    opt_dev = torch.optim.Adam(lin_dev.parameters(), lr=0.05)

    for _ in range(5):
        opt_cpu.zero_grad()
        opt_dev.zero_grad()
        loss_cpu = ((lin_cpu(x) - y) ** 2).mean()
        loss_dev = ((lin_dev(IjrTensor.from_torch(x)) - IjrTensor.from_torch(y)) ** 2).mean()
        loss_cpu.backward()
        loss_dev.backward()
        opt_cpu.step()
        opt_dev.step()

    close("adam weight", lin_dev.weight, lin_cpu.weight)
    close("adam bias", lin_dev.bias, lin_cpu.bias)


def main():
    tests = [test_creation, test_basic_ops, test_routing, test_autograd,
             test_cpu_roundtrip, test_indexing_and_scalars, test_inplace,
             test_nn_module, test_optimizer]
    for test in tests:
        test()
        print("ok  %s" % test.__name__)
    print("device ok (ijrsdk via wrapper subclass, torch %s)" % torch.__version__)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
