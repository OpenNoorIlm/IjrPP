"""torch_ijrsdk.nn - layers built on the IjrSDK-backed ops.

Every heavy op (matmul, relu) dispatches to the IjrSDK shared library
(see torch_ijrsdk/__init__.py); Torch keeps autograd, optimizers and the
rest. Use these like ordinary torch.nn modules:

    import torch_ijrsdk
    from torch_ijrsdk import nn
    torch_ijrsdk.register()
    net = nn.MLP([2, 8, 2])
    loss = torch.nn.CrossEntropyLoss()(net(x), y)
    loss.backward()
"""

import torch

import torch_ijrsdk  # noqa: F401  (registers nothing by itself)


class Linear(torch.nn.Module):
    """y = x @ w + b, with the matmul computed by IjrSDK."""

    def __init__(self, nin, nout):
        super().__init__()
        self.w = torch.nn.Parameter(torch.randn(nin, nout) * (1.0 / nin ** 0.5))
        self.b = torch.nn.Parameter(torch.zeros(nout))

    def forward(self, x):
        return torch.ops.torch_ijrsdk.matmul(x, self.w) + self.b


class MLP(torch.nn.Module):
    """Dense layers with relu between them (IjrSDK ops), log-softmax out."""

    def __init__(self, sizes):
        super().__init__()
        layers = []
        for i in range(len(sizes) - 1):
            layers.append(Linear(sizes[i], sizes[i + 1]))
        self.layers = torch.nn.ModuleList(layers)

    def forward(self, x):
        for i, layer in enumerate(self.layers):
            x = layer(x)
            if i + 1 < len(self.layers):
                x = torch.ops.torch_ijrsdk.relu(x)
        return torch.log_softmax(x, dim=1)
