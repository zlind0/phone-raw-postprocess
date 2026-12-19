"""Export ZeroEC CoTF/MSEC EMA (Ao Li, MIT). See README.md."""
from pathlib import Path
from unittest.mock import patch
import hashlib
import sys

import numpy as np
import torch
import onnxruntime as ort

root = Path(sys.argv[1])


def checked(name, sha):
    path = root / name
    if hashlib.sha256(path.read_bytes()).hexdigest() != sha:
        raise ValueError(f'Unexpected upstream file: {path}')
    return path


# Use the pinned inference architecture without BasicSR's training registry,
# torchvision (unused ResNet branch), or custom training extensions.
utils = checked('archs/utils.py', 'b61fa2a7bce8c736a543683d819621cf9fe492336b28ca9eba2b1aeef6c97f84')
arch = checked('archs/co_lut_arch.py', 'f31f06b14220d1cbfe44f3c73caf314f806fab6ce6ca8e8ec4a7f79c59d8679b')
weights = checked('pretrained/msec_net.pth', 'f5dabc5ed533e37e3909c7dfc18f6203475a7f3b9f07b8d00b2ef83380277a47')
skip = ('import torchvision', 'from basicsr.', 'from archs.', 'from .utils', '@ARCH_REGISTRY')
namespace = {}
exec(utils.read_text(encoding='utf8'), namespace)
exec('\n'.join(line for line in arch.read_text(encoding='utf8').splitlines()
               if not line.startswith(skip)), namespace)


def trilinear(img, lut):
    # ONNX opset 17 GridSample lacks 5-D support. Interpolate the 17^3 LUT
    # directly with the same border clamping and RGB index order.
    xyz = img.clamp(0, 1) * 16
    lo = xyz.floor().clamp(max=15)
    r, g, b = (xyz - lo).unbind(1)
    i, j, k = lo.long().unbind(1)
    base = i + j * 17 + k * 289
    table = lut.reshape(3, -1)

    def plane(offset):
        def row(start):
            return table[:, start] * (1-r) + table[:, start+1] * r
        return row(offset) * (1-g) + row(offset+17) * g

    return (plane(base) * (1-b) + plane(base+289) * b).transpose(0, 1)


torch.manual_seed(17)
torch.set_num_threads(2)
net = namespace['CoNet']()
net.load_state_dict(torch.load(weights, map_location='cpu', weights_only=True)['params_ema'])
net.eval()
target = Path(__file__).with_name('zeroec.onnx')
with torch.no_grad():
    images = [torch.rand(1, 3, 256, 256) ** gamma for gamma in (.4, 1., 3.)]
    expected = [net(x).numpy() for x in images]
    namespace['lut_transform'] = trilinear
    # Fixed 256 input yields 8x8 maps here and equal spatial sizes in attention.
    net.lut.backbone[-1] = torch.nn.AvgPool2d(4)
    net.sampler.generator[-1] = torch.nn.AvgPool2d(4)
    pool = torch.nn.functional.adaptive_avg_pool2d
    def fixed_pool(x, size):
        if size == 1:
            return pool(x, 1)
        assert tuple(x.shape[-2:]) == tuple(size)
        return x

    with patch.object(torch.nn.functional, 'adaptive_avg_pool2d', fixed_pool):
        torch.onnx.export(net, images[0], str(target), opset_version=17,
                          input_names=['image'], output_names=['corrected'])
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    session = ort.InferenceSession(str(target), options, providers=['CPUExecutionProvider'])
    for x, ref in zip(images, expected):
        result = session.run(None, {'image': x.numpy()})[0]
        print('max error', np.max(np.abs(result-ref)))
        np.testing.assert_allclose(result, ref, atol=3e-4)
