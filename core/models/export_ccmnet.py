"""Export DY112/CCMNet test_NUS (CC BY-NC 4.0). See models/README.md."""
import hashlib
from pathlib import Path
import sys

import numpy as np
import torch
import onnxruntime as ort

root = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(root))
from src.ccmnet.ccmnet import network
from src import ops

checkpoint = root / 'models/test_NUS.pth'
assert hashlib.sha256(checkpoint.read_bytes()).hexdigest() == 'de509ad8e75a633c8d095fdca3c2aa7d5c58f978519c4721319910d6c8cf4f8d'
torch.set_num_threads(2)
torch.manual_seed(23)


class Export(torch.nn.Module):
    def __init__(self):
        super().__init__()
        self.net = network(device='cpu')
        self.net.load_state_dict(torch.load(checkpoint, map_location='cpu', weights_only=True))
        self.coords = torch.stack(ops.get_uv_coord(64, normalize=True, device='cpu'), 1)
        # Fixed separable DFT avoids complex tensors in ONNX.
        w = torch.fft.fft(torch.eye(64, dtype=torch.float64))
        self.c, self.s = w.real.float(), w.imag.float()

        t = torch.arange(2500, 7501, 80)
        # Capture the exact fixed locus produced by the upstream PyTorch
        # implementation before tracing (including its in-place normalization).
        locus = []
        hook = self.net.histogram_layer.register_forward_pre_hook(
            lambda _, args: locus.append(args[0][0, :, :, 0].T.contiguous()))
        identity = torch.eye(3)[None]
        self.net.get_illum_hist(identity, identity)
        hook.remove()
        self.xyz = locus[0]
        self.g = ((1/t - 1/2856) / (1/6504 - 1/2856)).clamp(0, 1)[:, None, None]

    def fingerprint(self, cm):
        matrix = self.g * cm[0] + (1-self.g) * cm[1]
        rgb = (matrix @ self.xyz.unsqueeze(-1)).squeeze(-1)
        log = (rgb + 1e-8).log()
        bins = torch.arange(-.5, 1.5 + 1/63, 2/63)

        def mask(diff):
            return ((diff.abs() <= 2/63) & (diff != 0)).float()

        u = mask(log[:, 1:2] - log[:, 0:1] - bins)
        v = mask(log[:, 1:2] - log[:, 2:3] - bins.flip(0))
        h = (rgb.norm(dim=1, keepdim=True) * v).T @ u + 1e-8
        return (h / (h.sum() + 1e-8)).sqrt()[None]

    def dft(self, x):
        a, b = self.c @ x, self.s @ x
        return a @ self.c - b @ self.s, b @ self.c + a @ self.s

    def forward(self, hist, cm):
        m = self.net
        fingerprint = self.fingerprint(cm)
        features = m.illum_hist_feature_encoder(fingerprint[:, None])
        x = torch.cat([hist, self.coords, features[:, :, None, None].expand(1, 8, 64, 64)], 1)
        latent, skips = m.encoder(x[:, None])
        latent = m.bottleneck(latent)
        bias = m.decoder_B(latent, skips)
        filters = m.decoder_F(latent, skips)
        a, b = self.dft(hist)
        c, d = self.dft(filters)
        re, im = a*c - b*d, a*d + b*c
        conv = (self.dft(re)[0] + self.dft(im)[1]) / 4096
        logits = conv.sum(1, keepdim=True) + bias
        p = logits.clamp(-100, 100).flatten().softmax(0).reshape(64, 64)
        uv = torch.stack([(p * t).sum() for t in (m.u_coord, m.v_coord)]) * (5.7 / 64)
        return uv


model = Export().eval()
cm = torch.tensor([[[.7, -.1, -.05], [-.25, 1.2, .18], [.02, .13, .46]],
                   [[.91, -.35, -.12], [-.31, 1.28, .15], [.02, .16, .59]]])
hist = torch.rand(1, 2, 64, 64)
hist /= hist.norm(dim=(2, 3), keepdim=True)
target = Path(__file__).with_name('ccmnet.onnx')
with torch.no_grad():
    torch.onnx.export(model, (hist, cm), str(target), opset_version=17,
                      input_names=['hist', 'cm'], output_names=['uv'])
    session = ort.InferenceSession(str(target), providers=['CPUExecutionProvider'])
    for i in range(5):
        cm = cm + .01 * torch.randn_like(cm)
        hist = torch.roll(hist, 3, -1)
        x = torch.cat([hist, model.coords], 1)
        rgb = model.net(hist, x[:, None], cm[:1], cm[1:])[0][0]
        expected = (rgb[1] / rgb[[0, 2]]).log().numpy()
        actual = session.run(None, {'hist': hist.numpy(), 'cm': cm.numpy()})[0]
        print(expected,  actual)
        np.testing.assert_allclose(actual, expected, atol=2e-4)
