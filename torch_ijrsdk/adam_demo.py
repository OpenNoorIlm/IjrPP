"""torch_ijrsdk.adam_demo - the Adam optimizer step through IjrSDK ops.

Unlike train_demo (which uses torch.optim.Adam, i.e. Torch's own math),
this demo writes the whole Adam update by hand with torch_ijrsdk ops:

    m = b1*m + (1-b1)*g
    v = b2*v + (1-b2)*g*g
    p = p - lr * (m/(1-b1^t)) / (sqrt(v/(1-b2^t)) + eps)

Every elementwise operation in that step (add, sub, mul, div, sqrt,
scale) is dispatched to libijrsdk.so, so the optimizer itself is
IjrSDK compute. It trains the same XOR MLP as train_demo.

    python -m torch_ijrsdk.adam_demo          # IjrSDK on the CPU
    python -m torch_ijrsdk.adam_demo --gpu    # the same on the AMD GPU
"""

import sys

import torch

import torch_ijrsdk
from torch_ijrsdk import nn

ops = None  # torch.ops.torch_ijrsdk, set in main after register()


def adam_step(params, grads, state, t, lr=0.05, b1=0.9, b2=0.999, eps=1e-8):
    """One Adam update where the elementwise math runs through IjrSDK."""
    with torch.no_grad():
        for p, g in zip(params, grads):
            st = state[id(p)]
            m, v = st["m"], st["v"]
            # m = b1*m + (1-b1)*g   (all through IjrSDK ops)
            m = ops.vecadd(ops.scale(m, b1), ops.scale(g, 1.0 - b1))
            # v = b2*v + (1-b2)*(g*g)
            v = ops.vecadd(ops.scale(v, b2), ops.scale(ops.mul(g, g), 1.0 - b2))
            st["m"], st["v"] = m, v
            mhat = ops.scale(m, 1.0 / (1.0 - b1 ** t))
            vhat = ops.scale(v, 1.0 / (1.0 - b2 ** t))
            # p -= lr * mhat / (sqrt(vhat) + eps)
            denom = ops.vecadd(ops.sqrt(vhat), torch.full_like(vhat, eps))
            step = ops.scale(ops.div(mhat, denom), lr)
            p.copy_(ops.sub(p, step))


def main():
    global ops
    use_gpu = "--gpu" in sys.argv[1:]
    torch_ijrsdk.register()
    if use_gpu:
        torch_ijrsdk.set_backend(1)
    ops = torch.ops.torch_ijrsdk

    torch.manual_seed(0)
    net = nn.MLP([2, 8, 2])
    x = torch.tensor([[0.0, 0.0], [0.0, 1.0], [1.0, 0.0], [1.0, 1.0]])
    y = torch.tensor([0, 1, 1, 0])
    loss_fn = torch.nn.CrossEntropyLoss()

    params = list(net.parameters())
    state = {id(p): {"m": torch.zeros_like(p), "v": torch.zeros_like(p)}
             for p in params}

    for t in range(1, 201):
        net.zero_grad()
        loss = loss_fn(net(x), y)
        loss.backward()
        adam_step(params, [p.grad for p in params], state, t)
        if t in (1, 50, 100, 200):
            with torch.no_grad():
                acc = (net(x).argmax(dim=1) == y).float().mean().item()
            print("step %3d loss %.5f acc %.2f" % (t, loss.item(), acc))

    acc = (net(x).argmax(dim=1) == y).float().mean().item()
    backend = torch_ijrsdk.backend()
    if acc < 1.0:
        print("adam demo: accuracy", acc, "- did not converge")
        return 1
    print("adam demo ok (backend: %s, accuracy %.2f)" % (backend, acc))
    if use_gpu:
        torch_ijrsdk.set_backend(0)
    return 0


if __name__ == "__main__":
    sys.exit(main())
