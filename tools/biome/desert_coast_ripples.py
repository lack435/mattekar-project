"""A shared, tileable wind-ripple relief for the coastal sand pilot."""

import numpy as np
from PIL import Image


def surface(size=512):
    rng = np.random.default_rng(30776)
    v, u = (np.indices((size, size), dtype=np.float64) + 0.5) / size

    def dunes(columns, rows):
        grid = rng.random((rows, columns))
        x, y = u * columns, v * rows
        i, j = x.astype(int), y.astype(int)
        fx, fy = x - i, y - j
        fx, fy = fx * fx * (3.0 - 2.0 * fx), fy * fy * (3.0 - 2.0 * fy)
        return ((1 - fx) * grid[j, i] + fx * grid[j, (i + 1) % columns]) * (1 - fy) + (
            (1 - fx) * grid[(j + 1) % rows, i]
            + fx * grid[(j + 1) % rows, (i + 1) % columns]
        ) * fy

    macro = dunes(3, 4)
    broad = dunes(6, 9)
    mid = dunes(16, 15)
    grain = dunes(131, 187) * 0.42 + rng.random((size, size)) * 0.58
    phase = 13 * u + 1.31 * (macro - 0.5) + 0.70 * (broad - 0.5) + 0.19 * (mid - 0.5)
    # Paired dislocations add and remove a ridge across the grain. Wrapped
    # distances and a full turn of phase keep every texture edge periodic.
    for cx, cy, ex, ey in (
        (0.26, 0.36, 0.03, 0.16),
        (0.72, 0.74, -0.02, 0.13),
        (0.52, 0.13, 0.02, -0.10),
    ):
        ax = np.sin(2 * np.pi * (u - cx))
        ay = np.sin(2 * np.pi * (v - cy))
        bx = np.sin(2 * np.pi * (u - cx - ex))
        by = np.sin(2 * np.pi * (v - cy - ey))
        phase += (np.arctan2(ay, ax) - np.arctan2(by, bx)) / (2 * np.pi)
    t = np.mod(phase, 1.0)
    height = np.where(t < 0.72, (t / 0.72) ** 1.4, ((1 - t) / 0.28) ** 0.90)
    height = (0.7 + 0.3 * macro) * height + 0.038 * mid + 0.025 * (grain - 0.5)
    # Central differences in physical metres across a 4.8 m tile. Height is
    # a few centimetres. Encoding signed slopes works with ordinary mipmaps.
    du = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * (0.064 * size / 9.6)
    dv = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * (0.064 * size / 9.6)
    trough = (1 - height) ** 2
    minerals = np.clip(
        0.47
        + 0.32 * (broad - 0.5)
        + 0.39 * (grain - 0.5)
        + 0.20 * height
        - 0.20 * trough,
        0,
        1,
    )
    channels = (
        0.5 + 0.45 * np.clip(du, -1, 1),
        0.5 + 0.45 * np.clip(dv, -1, 1),
        height,
        minerals,
    )
    return Image.fromarray(np.uint8(np.clip(np.stack(channels, -1), 0, 1) * 255 + 0.5))


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", help="Path to the shared kit's Ripples.png")
    surface().save(parser.parse_args().output)
