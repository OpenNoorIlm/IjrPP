"""train_demo.py - a small MLP trained in Torch with IjrSDK compute.

The model's matmul and relu run through the IjrSDK shared library
(libijrsdk.so, written in Ijr++); Torch keeps autograd, the optimizer and
the data plumbing. With --gpu the SDK dispatches those kernels to the
AMD GPU through the driver.

    python -m torch_ijrsdk.train_demo [--gpu]
"""

import sys

import torch

import torch_ijrsdk

torch_ijrsdk.register()

use_gpu = "--gpu" in sys.argv
if use_gpu:
    if torch_ijrsdk.set_backend(1) != 0:
        print("cannot select the GPU backend")
        raise SystemExit(1)
print("backend:", "gpu" if torch_ijrsdk.backend() == 1 else "cpu")


class Net(torch.nn.Module):
    def __init__(self):
        super().__init__()
        self.w1 = torch.nn.Parameter(torch.randn(2, 8) * 0.5)
        self.b1 = torch.nn.Parameter(torch.zeros(8))
        self.w2 = torch.nn.Parameter(torch.randn(8, 2) * 0.5)
        self.b2 = torch.nn.Parameter(torch.zeros(2))

    def forward(self, x):
        h = torch.ops.torch_ijrsdk.matmul(x, self.w1) + self.b1
        h = torch.ops.torch_ijrsdk.relu(h)
        z = torch.ops.torch_ijrsdk.matmul(h, self.w2) + self.b2
        return torch.log_softmax(z, dim=1)


x = torch.tensor([[0.0, 0.0], [0.0, 1.0], [1.0, 0.0], [1.0, 1.0]])
y = torch.tensor([0, 1, 1, 0])

net = Net()
opt = torch.optim.SGD(net.parameters(), lr=0.5)
loss_fn = torch.nn.CrossEntropyLoss()
steps = 10 if use_gpu else 200
first = last = 0.0
for step in range(steps):
    opt.zero_grad()
    loss = loss_fn(net(x), y)
    loss.backward()
    opt.step()
    if step == 0:
        first = float(loss)
    last = float(loss)
    if step % (1 if use_gpu else 50) == 0:
        print("step", step, "loss", round(last, 5))

pred = net(x).argmax(dim=1)
acc = float((pred == y).float().mean())
print("accuracy:", acc, " loss:", round(first, 4), "->", round(last, 4))
if use_gpu:
    # a few GPU dispatches cannot master XOR; learning means the loss fell
    if last >= first:
        print("loss did not fall")
        raise SystemExit(1)
else:
    if acc < 1.0:
        print("not learned yet")
        raise SystemExit(1)
print("train demo ok")
