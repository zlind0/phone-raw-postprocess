"""Run after cargo test -- --include-ignored. Measure encoded output, not the fitted model."""
import json
from pathlib import Path

import numpy as np
from PIL import Image


def sample(im, quad):
    corners = np.array(quad).reshape(4, 2) * im.size
    rows, target = [], []
    for (a, b), (x, y) in zip([(0, 0), (1, 0), (1, 1), (0, 1)], corners):
        rows.append([a, b, 1, 0, 0, 0, -x*a, -x*b])
        rows.append([0, 0, 0, a, b, 1, -y*a, -y*b])
        target.extend([x, y])
    transform = np.r_[np.linalg.solve(rows, target), 1].reshape(3, 3)
    radius = int(np.linalg.norm(corners[0] - corners[1]) / 46)
    means = []
    for i in range(24):
        point = transform @ [(i % 6 + .5)/6, (i // 6 + .5)/4, 1]
        x, y = np.round(point[:2] / point[2]).astype(int)
        patch = im.crop((x-radius, y-radius, x+radius, y+radius))
        means.append(np.asarray(patch).mean((0, 1)))
    return np.round(means).astype(int)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1] / ".deps" / "test"
    results = []
    for i in range(1, 5):
        quad = json.loads((root / f"chart{i}.json").read_text())
        preview, export = [sample(Image.open(root / f"chart{i}-{op}.jpg"), quad)
                           for op in (2, 3)]
        print(i, "orange", export[11], "grey", export[20])
        assert np.max(abs(preview[[6, 11]] - export[[6, 11]])) <= 4
        assert np.ptp(export[20]) <= 6
        results.append(export)
    colors = np.stack(results)
    # V5 uses a neutral-preserving linear matrix fitted to an approximate
    # Classic 24 table, so absolute patch RGB still has a few units of bias.
    assert np.max(np.ptp(colors[:, [6, 11]], axis=0)) <= 12
    assert np.max(abs(colors[:, 11] - [224, 163, 46])) <= 16
