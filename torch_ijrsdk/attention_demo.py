"""attention_demo.py - single-head attention forward/backward, end to end.

The model is ordinary attention: q/k/v projections, scaled dot-product
scores, a softmax per row, the value mix and an output projection, with a
squared-error loss.  Its tensor ops come from one of two sets:

  * ``ijr``  - the torch_ijrsdk op namespace (IjrSDK kernels, autograd from
               the extension's own Function classes);
  * ``aten`` - the plain ATen ops (the reference, and what the ijrsdk device
               backend routes to IjrSDK when the tensors live on it).

The ``ijr`` run is always checked against the ``aten`` reference (loss and
every gradient); with ``--device ijrsdk`` the same model also runs on the
device, where the aten ops are routed to the IjrSDK kernels.

    python -m torch_ijrsdk.attention_demo                  # torch_ijrsdk ops
    python -m torch_ijrsdk.attention_demo --device ijrsdk  # on the device
"""

import argparse

import torch

from torch_ijrsdk import torch_ext

torch_ext.register()


def _ops(kind):
    """(matmul, softmax, scale, sub, mul, sum) for the model."""
    if kind == "ijr":
        return (torch.ops.torch_ijrsdk.matmul,
                torch.ops.torch_ijrsdk.softmax,
                torch.ops.torch_ijrsdk.scale,
                torch.ops.torch_ijrsdk.sub,
                torch.ops.torch_ijrsdk.mul,
                torch.ops.torch_ijrsdk.sum)
    return (lambda a, b: a @ b,
            lambda t: torch.softmax(t, dim=0),
            lambda t, s: t * s,
            torch.sub,
            torch.mul,
            lambda t: t.sum())


def attention(x, wq, wk, wv, wo, target, kind="ijr"):
    """y = attn(x) and a squared-error loss against ``target``.

    x is (batch, seq, dim); each batch row is its own (seq, seq) attention
    problem, so it runs as 2-D matmuls in a loop.  The softmax op is 1-D, so
    it is applied row by row - exactly the op the bridge exports.
    """
    mm, softmax, scale, sub, mul, summ = _ops(kind)
    dim = x.shape[-1]
    loss = None
    for b in range(x.shape[0]):
        xb = x[b]
        q = mm(xb, wq)                                # (seq, dim)
        k = mm(xb, wk)
        v = mm(xb, wv)
        scores = scale(mm(q, k.t()), 1.0 / dim ** 0.5)  # (seq, seq)
        probs = torch.stack([softmax(row) for row in scores])
        ctx = mm(probs, v)                            # (seq, dim)
        out = mm(ctx, wo)
        diff = sub(out, target[b])
        row_loss = summ(mul(diff, diff))
        loss = row_loss if loss is None else loss + row_loss
    return loss


def run(kind, device):
    """Run the model once; return (loss, grads) on cpu, all parameters fresh."""
    torch.manual_seed(0)
    batch, seq, dim = 2, 6, 8
    x = torch.randn(batch, seq, dim).to(device).requires_grad_(True)
    wq = (torch.randn(dim, dim) * 0.5).to(device).requires_grad_(True)
    wk = (torch.randn(dim, dim) * 0.5).to(device).requires_grad_(True)
    wv = (torch.randn(dim, dim) * 0.5).to(device).requires_grad_(True)
    wo = (torch.randn(dim, dim) * 0.5).to(device).requires_grad_(True)
    target = torch.randn(batch, seq, dim).to(device)

    loss = attention(x, wq, wk, wv, wo, target, kind=kind)
    loss.backward()
    return loss.detach().cpu(), [t.grad.cpu() for t in (x, wq, wk, wv, wo)]


def compare(label, got, want, names):
    """Print and check one (loss, grads) result against the reference."""
    got_loss, got_grads = got
    want_loss, want_grads = want
    print("%-18s loss %.6f (aten %.6f)" % (label, got_loss, want_loss))
    bad = 0
    if not torch.allclose(got_loss, want_loss, atol=1e-3, rtol=1e-2):
        print("  loss MISMATCH")
        bad += 1
    for name, g, w in zip(names, got_grads, want_grads):
        ok = torch.allclose(g, w, atol=1e-2, rtol=2e-2)
        print("  d%-3s max|err| %.2e  %s"
              % (name, (g - w).abs().max().item(), "ok" if ok else "MISMATCH"))
        bad += 0 if ok else 1
    if bad:
        raise SystemExit("%s: %d mismatches against the aten reference"
                         % (label, bad))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--device", default=None, choices=("ijrsdk",),
                    help="also run the aten op set on this device")
    args = ap.parse_args(argv)
    if args.device == "ijrsdk":
        # before the first backward: the autograd engine sizes its per-device
        # queues when it starts, so the backend must exist by then
        import torch_ijrsdk.real_device  # noqa: F401  (registers the device)

    names = ("x", "wq", "wk", "wv", "wo")
    want = run("aten", "cpu")

    got = run("ijr", "cpu")
    compare("torch_ijrsdk ops", got, want, names)

    if args.device == "ijrsdk":
        got = run("aten", "ijrsdk")
        compare("aten ops, device", got, want, names)

    print("attention demo ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
