"""test_torch_ext.py - the Torch extension ops (needs real PyTorch).

Run after `make torchsdk-bridge`:  python -m torch_ijrsdk.test_torch_ext
"""

import torch

import torch_ijrsdk

lib = torch_ijrsdk.register()


def close(name, got, want, tol=0.001, rtol=0.01):
    if not torch.allclose(got, want, atol=tol, rtol=rtol):
        print(name, "mismatch:", got, "!=", want)
        return 1
    return 0


def main():
    a = torch.tensor([[1.0, 2.0], [3.0, 4.0]])
    b = torch.tensor([[0.5, -1.0], [2.0, 0.25]])
    if close("matmul", torch.ops.torch_ijrsdk.matmul(a, b), a @ b) != 0: return 1
    if close("vecadd", torch.ops.torch_ijrsdk.vecadd(a, b), a + b) != 0: return 2
    want_sm = torch.softmax(a.flatten(), dim=0).reshape(a.shape)
    if close("softmax", torch.ops.torch_ijrsdk.softmax(a), want_sm, 0.01) != 0: return 3

    # autograd: compare against Torch's own backward on the same graph
    x = torch.tensor([[1.0, 2.0], [3.0, 4.0]], requires_grad=True)
    y = torch.tensor([[0.5, -1.0], [2.0, 0.25]], requires_grad=True)
    torch.ops.torch_ijrsdk.matmul(x, y).sum().backward()
    x2 = x.detach().clone().requires_grad_(True)
    y2 = y.detach().clone().requires_grad_(True)
    (x2 @ y2).sum().backward()
    if close("matmul grad a", x.grad, x2.grad) != 0: return 4
    if close("matmul grad b", y.grad, y2.grad) != 0: return 5

    p = torch.tensor([1.0, 2.0], requires_grad=True)
    q = torch.tensor([3.0, 4.0], requires_grad=True)
    torch.ops.torch_ijrsdk.vecadd(p, q).sum().backward()
    if not torch.equal(p.grad, torch.ones(2)) or not torch.equal(q.grad, torch.ones(2)): return 6

    s = torch.tensor([0.5, -0.3, 1.2], requires_grad=True)
    gw = torch.tensor([1.0, 2.0, -0.5])
    (torch.ops.torch_ijrsdk.softmax(s) * gw).sum().backward()
    s2 = s.detach().clone().requires_grad_(True)
    (torch.softmax(s2, dim=0) * gw).sum().backward()
    if close("softmax grad", s.grad, s2.grad, 0.01) != 0: return 7

    t = torch.tensor([-1.0, 0.5, 2.0], requires_grad=True)
    if close("relu", torch.ops.torch_ijrsdk.relu(t), torch.relu(t)) != 0: return 8
    torch.ops.torch_ijrsdk.relu(t).sum().backward()
    if not torch.equal(t.grad, torch.tensor([0.0, 1.0, 1.0])): return 9

    u = torch.tensor([1.0, -2.0], requires_grad=True)
    if close("scale", torch.ops.torch_ijrsdk.scale(u, 3.0), u * 3.0) != 0: return 10
    torch.ops.torch_ijrsdk.scale(u, 3.0).sum().backward()
    if not torch.equal(u.grad, torch.tensor([3.0, 3.0])): return 11

    v = torch.tensor([2.0, -3.0], requires_grad=True)
    q = torch.tensor([4.0, 5.0], requires_grad=True)
    if close("mul", torch.ops.torch_ijrsdk.mul(v, q), v * q) != 0: return 14
    torch.ops.torch_ijrsdk.mul(v, q).sum().backward()
    if not torch.equal(v.grad, q.detach()) or not torch.equal(q.grad, v.detach()): return 15

    e = torch.tensor([0.0, 1.0, -1.0], requires_grad=True)
    if close("exp", torch.ops.torch_ijrsdk.exp(e), torch.exp(e)) != 0: return 16
    torch.ops.torch_ijrsdk.exp(e).sum().backward()
    if close("exp grad", e.grad, torch.exp(e.detach())) != 0: return 17

    d1 = torch.tensor([2.0, -3.0, 0.5], requires_grad=True)
    d2 = torch.tensor([4.0, 5.0, 2.0], requires_grad=True)
    if close("div", torch.ops.torch_ijrsdk.div(d1, d2), d1 / d2) != 0: return 18
    torch.ops.torch_ijrsdk.div(d1, d2).sum().backward()
    if close("div grad a", d1.grad, 1.0 / d2.detach()) != 0: return 19
    if close("div grad b", d2.grad, -d1.detach() / d2.detach() ** 2) != 0: return 20

    ng = torch.tensor([1.5, -2.0], requires_grad=True)
    if close("neg", torch.ops.torch_ijrsdk.neg(ng), -ng) != 0: return 21
    torch.ops.torch_ijrsdk.neg(ng).sum().backward()
    if not torch.equal(ng.grad, torch.full_like(ng, -1.0)): return 22

    s1 = torch.tensor([2.0, -3.0], requires_grad=True)
    s2 = torch.tensor([4.0, 5.0], requires_grad=True)
    if close("sub", torch.ops.torch_ijrsdk.sub(s1, s2), s1 - s2) != 0: return 23
    torch.ops.torch_ijrsdk.sub(s1, s2).sum().backward()
    if not torch.equal(s1.grad, torch.ones_like(s1)) or not torch.equal(s2.grad, -torch.ones_like(s2)): return 24

    sq = torch.tensor([4.0, 9.0, 2.0], requires_grad=True)
    if close("sqrt", torch.ops.torch_ijrsdk.sqrt(sq), torch.sqrt(sq)) != 0: return 25
    torch.ops.torch_ijrsdk.sqrt(sq).sum().backward()
    if close("sqrt grad", sq.grad, 0.5 / torch.sqrt(sq.detach())) != 0: return 26

    dv1 = torch.tensor([1.0, 2.0, 3.0], requires_grad=True)
    dv2 = torch.tensor([4.0, 5.0, 6.0], requires_grad=True)
    if close("dot", torch.ops.torch_ijrsdk.dot(dv1, dv2), (dv1 * dv2).sum()) != 0: return 27
    torch.ops.torch_ijrsdk.dot(dv1, dv2).backward()
    if not torch.equal(dv1.grad, dv2.detach()) or not torch.equal(dv2.grad, dv1.detach()): return 28

    sm = torch.tensor([[1.0, 2.0], [3.0, 4.0]], requires_grad=True)
    if close("sum", torch.ops.torch_ijrsdk.sum(sm), sm.sum()) != 0: return 29
    torch.ops.torch_ijrsdk.sum(sm).backward()
    if not torch.equal(sm.grad, torch.ones_like(sm)): return 30

    lx = torch.tensor([1.0, 2.0, 4.0], requires_grad=True)
    if close("log", torch.ops.torch_ijrsdk.log(lx), torch.log(lx)) != 0: return 36
    torch.ops.torch_ijrsdk.log(lx).sum().backward()
    if close("log grad", lx.grad, 1.0 / lx.detach()) != 0: return 37

    ab = torch.tensor([-1.5, 0.0, 2.5], requires_grad=True)
    if close("abs", torch.ops.torch_ijrsdk.abs(ab), torch.abs(ab)) != 0: return 38
    torch.ops.torch_ijrsdk.abs(ab).sum().backward()
    if not torch.equal(ab.grad, torch.tensor([-1.0, 0.0, 1.0])): return 39

    mx1 = torch.tensor([1.0, 5.0, -2.0], requires_grad=True)
    mx2 = torch.tensor([3.0, 2.0, 4.0], requires_grad=True)
    if close("max", torch.ops.torch_ijrsdk.max(mx1, mx2), torch.maximum(mx1, mx2)) != 0: return 40
    torch.ops.torch_ijrsdk.max(mx1, mx2).sum().backward()
    if not torch.equal(mx1.grad, torch.tensor([0.0, 1.0, 0.0])): return 41
    if not torch.equal(mx2.grad, torch.tensor([1.0, 0.0, 1.0])): return 42

    mn1 = torch.tensor([1.0, 5.0, -2.0], requires_grad=True)
    mn2 = torch.tensor([3.0, 2.0, 4.0], requires_grad=True)
    if close("min", torch.ops.torch_ijrsdk.min(mn1, mn2), torch.minimum(mn1, mn2)) != 0: return 43
    torch.ops.torch_ijrsdk.min(mn1, mn2).sum().backward()
    if not torch.equal(mn1.grad, torch.tensor([1.0, 0.0, 1.0])): return 44
    if not torch.equal(mn2.grad, torch.tensor([0.0, 1.0, 0.0])): return 45

    th = torch.tensor([-0.5, 0.0, 1.5], requires_grad=True)
    if close("tanh", torch.ops.torch_ijrsdk.tanh(th), torch.tanh(th)) != 0: return 46
    torch.ops.torch_ijrsdk.tanh(th).sum().backward()
    if close("tanh grad", th.grad, 1 - torch.tanh(th.detach()) ** 2) != 0: return 47

    sg = torch.tensor([-0.5, 0.0, 1.5], requires_grad=True)
    if close("sigmoid", torch.ops.torch_ijrsdk.sigmoid(sg), torch.sigmoid(sg)) != 0: return 48
    torch.ops.torch_ijrsdk.sigmoid(sg).sum().backward()
    want_sg = torch.sigmoid(sg.detach()) * (1 - torch.sigmoid(sg.detach()))
    if close("sigmoid grad", sg.grad, want_sg) != 0: return 49

    # broadcasting: the elementwise ops follow Torch's shape rules
    def bcast_check(op, ref, *shapes):
        got = [torch.randn(sh, requires_grad=True) for sh in shapes]
        want = [t.detach().clone().requires_grad_(True) for t in got]
        if op(*got).shape != ref(*want).shape:
            return 1
        op(*got).sum().backward()
        ref(*want).sum().backward()
        for x, y in zip(got, want):
            if x.grad.shape != y.grad.shape:
                return 1
            if not torch.allclose(x.grad, y.grad, atol=0.001, rtol=0.01):
                return 1
        return 0

    if bcast_check(torch.ops.torch_ijrsdk.vecadd, torch.add, (4, 3), (3,)) != 0: return 32
    if bcast_check(torch.ops.torch_ijrsdk.mul, torch.mul, (4, 3), (1, 3)) != 0: return 33
    if bcast_check(torch.ops.torch_ijrsdk.sub, torch.sub, (3,), (4, 3)) != 0: return 34
    if bcast_check(torch.ops.torch_ijrsdk.div, torch.div, (4, 1), (1, 3)) != 0: return 35

    # float64 tensors dispatch to the f64 bridge entry points
    T = 0.000000000001
    a64 = a.double()
    b64 = b.double()
    m64 = torch.ops.torch_ijrsdk.matmul(a64, b64)
    if m64.dtype != torch.float64: return 50
    if close("matmul f64", m64, a64 @ b64, T, T) != 0: return 51
    if close("vecadd f64", torch.ops.torch_ijrsdk.vecadd(a64, b64), a64 + b64, T, T) != 0: return 52
    if close("mul f64", torch.ops.torch_ijrsdk.mul(a64, b64), a64 * b64, T, T) != 0: return 53
    if close("sub f64", torch.ops.torch_ijrsdk.sub(a64, b64), a64 - b64, T, T) != 0: return 54
    if close("div f64", torch.ops.torch_ijrsdk.div(a64, b64), a64 / b64, T, T) != 0: return 55
    sq64 = torch.tensor([4.0, 9.0, 2.0], dtype=torch.float64)
    if close("sqrt f64", torch.ops.torch_ijrsdk.sqrt(sq64), torch.sqrt(sq64), T, T) != 0: return 56
    e64 = torch.tensor([0.0, 1.0, -1.0], dtype=torch.float64)
    if close("exp f64", torch.ops.torch_ijrsdk.exp(e64), torch.exp(e64), T, T) != 0: return 57
    n64 = torch.tensor([1.5, -2.0, 0.25], dtype=torch.float64)
    if close("neg f64", torch.ops.torch_ijrsdk.neg(n64), -n64, T, T) != 0: return 60
    l64 = torch.tensor([1.0, 2.0, 4.0], dtype=torch.float64)
    if close("log f64", torch.ops.torch_ijrsdk.log(l64), torch.log(l64), T, T) != 0: return 61
    r64 = torch.tensor([-1.0, 0.5, 2.0], dtype=torch.float64)
    if close("relu f64", torch.ops.torch_ijrsdk.relu(r64), torch.relu(r64), T, T) != 0: return 62
    if close("scale f64", torch.ops.torch_ijrsdk.scale(r64, 3.0), r64 * 3.0, T, T) != 0: return 63
    sm64 = torch.tensor([1.0, 2.0, 3.0], dtype=torch.float64)
    if close("softmax f64", torch.ops.torch_ijrsdk.softmax(sm64),
             torch.softmax(sm64, 0), T, T) != 0: return 64
    d1_64 = torch.tensor([1.0, 2.0, 3.0], dtype=torch.float64)
    d2_64 = torch.tensor([4.0, 5.0, 6.0], dtype=torch.float64)
    if close("dot f64", torch.ops.torch_ijrsdk.dot(d1_64, d2_64),
             torch.dot(d1_64, d2_64), T, T) != 0: return 65
    m64 = torch.arange(6.0, dtype=torch.float64).reshape(2, 3)
    if close("sum f64", torch.ops.torch_ijrsdk.sum(m64), m64.sum(), T, T) != 0: return 66
    r64g = torch.tensor([1.0, -2.0, 3.0], dtype=torch.float64, requires_grad=True)
    torch.ops.torch_ijrsdk.relu(r64g).sum().backward()
    if not torch.equal(r64g.grad,
                       torch.tensor([1.0, 0.0, 1.0], dtype=torch.float64)): return 67
    ab64 = torch.tensor([-1.5, 0.0, 2.5], dtype=torch.float64)
    if close("abs f64", torch.ops.torch_ijrsdk.abs(ab64), torch.abs(ab64), T, T) != 0: return 68
    mx1_64 = torch.tensor([1.0, 5.0, -2.0], dtype=torch.float64)
    mx2_64 = torch.tensor([3.0, 2.0, 4.0], dtype=torch.float64)
    if close("max f64", torch.ops.torch_ijrsdk.max(mx1_64, mx2_64),
             torch.maximum(mx1_64, mx2_64), T, T) != 0: return 69
    if close("min f64", torch.ops.torch_ijrsdk.min(mx1_64, mx2_64),
             torch.minimum(mx1_64, mx2_64), T, T) != 0: return 70
    ab64g = torch.tensor([-1.5, 0.0, 2.5], dtype=torch.float64, requires_grad=True)
    torch.ops.torch_ijrsdk.abs(ab64g).sum().backward()
    if not torch.equal(ab64g.grad,
                       torch.tensor([-1.0, 0.0, 1.0], dtype=torch.float64)): return 71

    # autograd in double precision
    x64 = a.double().requires_grad_(True)
    y64 = b.double().requires_grad_(True)
    torch.ops.torch_ijrsdk.matmul(x64, y64).sum().backward()
    xr = a.double().requires_grad_(True)
    yr = b.double().requires_grad_(True)
    (xr @ yr).sum().backward()
    if close("matmul f64 grad a", x64.grad, xr.grad, T, T) != 0: return 58
    if close("matmul f64 grad b", y64.grad, yr.grad, T, T) != 0: return 59

    # float16/bfloat16 run through the float32 kernels; values and gradients
    # keep the input dtype
    for dt, tol in ((torch.float16, 0.005), (torch.bfloat16, 0.02)):
        ah = torch.tensor([[1.0, 2.0], [3.0, 4.0]], dtype=dt)
        bh = torch.tensor([[0.5, -1.0], [2.0, 0.25]], dtype=dt)
        mh = torch.ops.torch_ijrsdk.matmul(ah, bh)
        if mh.dtype != dt: return 72
        if close("matmul %s" % dt, mh.float(), ah.float() @ bh.float(), tol, 0.05) != 0: return 73
        vh = torch.ops.torch_ijrsdk.vecadd(ah, bh)
        if vh.dtype != dt: return 74
        if close("vecadd %s" % dt, vh.float(), ah.float() + bh.float(), tol, 0.05) != 0: return 75
        smh = torch.ops.torch_ijrsdk.softmax(ah.flatten())
        if smh.dtype != dt: return 76
        if close("softmax %s" % dt, smh.float(), torch.softmax(ah.flatten().float(), 0), tol, 0.05) != 0: return 77
        th = torch.ops.torch_ijrsdk.tanh(ah.flatten())
        if th.dtype != dt: return 78
        if close("tanh %s" % dt, th.float(), torch.tanh(ah.flatten().float()), tol, 0.05) != 0: return 79
        suh = torch.ops.torch_ijrsdk.sum(ah)
        if suh.dtype != dt: return 80
        if close("sum %s" % dt, suh.float(), ah.float().sum(), tol, 0.05) != 0: return 81

        xh = torch.tensor([[1.0, 2.0], [3.0, 4.0]], dtype=dt, requires_grad=True)
        yh = torch.tensor([[0.5, -1.0], [2.0, 0.25]], dtype=dt, requires_grad=True)
        torch.ops.torch_ijrsdk.matmul(xh, yh).sum().backward()
        xr = xh.detach().clone().float().requires_grad_(True)
        yr = yh.detach().clone().float().requires_grad_(True)
        (xr @ yr).sum().backward()
        if xh.grad.dtype != dt or yh.grad.dtype != dt: return 82
        if close("matmul %s grad a" % dt, xh.grad.float(), xr.grad, tol, 0.05) != 0: return 83
        if close("matmul %s grad b" % dt, yh.grad.float(), yr.grad, tol, 0.05) != 0: return 84
        eh = torch.tensor([0.0, 1.0, -1.0], dtype=dt, requires_grad=True)
        torch.ops.torch_ijrsdk.exp(eh).sum().backward()
        if eh.grad.dtype != dt: return 85
        if close("exp %s grad" % dt, eh.grad.float(),
                 torch.exp(eh.detach().float()), tol, 0.05) != 0: return 86

    # non-floating dtypes are still refused - never reinterpret their bytes
    try:
        torch.ops.torch_ijrsdk.vecadd(torch.ones(3, dtype=torch.int64), torch.ones(3, dtype=torch.int64))
        return 31
    except TypeError:
        pass
    # ... and an op without an f64 kernel still refuses float64
    try:
        torch.ops.torch_ijrsdk.tanh(torch.ones(3, dtype=torch.float64))
        return 31
    except TypeError:
        pass
    # ... and mixing the two dtypes is refused as well
    try:
        torch.ops.torch_ijrsdk.vecadd(torch.ones(3), torch.ones(3, dtype=torch.float64))
        return 31
    except TypeError:
        pass

    # the nn layers on top of the ops
    from torch_ijrsdk import nn
    net = nn.MLP([4, 8, 2])
    out = net(torch.randn(3, 4))
    if tuple(out.shape) != (3, 2): return 12
    out.sum().backward()
    if net.layers[0].w.grad is None: return 13

    print("torch ext ok (abi", torch_ijrsdk.ABI_VERSION, ")")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
