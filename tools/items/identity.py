"""Identity check between a neutral retail reference render and a generated image (ADR 0045).

Both silhouettes are cropped to their bounds, scaled to a shared square and compared: silhouette IoU,
aspect-ratio change and the median Lab colour distance over pixels both cover. The reference is a
transparent render; the generated image sits on a flat background, which is keyed out from its corners.
"""
import sys

import numpy as np
from PIL import Image, ImageFilter


def reference_mask(path):
    pixels = np.array(Image.open(path).convert('RGBA'))
    return pixels[..., 3] > 128, pixels[..., :3]


def generated_mask(path, tolerance=18):
    pixels = np.array(Image.open(path).convert('RGB')).astype(int)
    corners = np.concatenate([block.reshape(-1, 3) for block in
                              (pixels[:8, :8], pixels[:8, -8:], pixels[-8:, :8], pixels[-8:, -8:])])
    background = np.median(corners, 0)
    mask = np.abs(pixels - background).max(-1) > tolerance
    mask = np.array(Image.fromarray((mask * 255).astype(np.uint8)).filter(ImageFilter.MedianFilter(5))) > 128
    return mask, pixels.astype(np.uint8)


def crop(mask, rgb):
    rows, columns = np.where(mask)
    top, bottom, left, right = rows.min(), rows.max() + 1, columns.min(), columns.max() + 1
    return mask[top:bottom, left:right], rgb[top:bottom, left:right]


def to_lab(rgb):
    linear = rgb / 255.0
    linear = np.where(linear > 0.04045, ((linear + 0.055) / 1.055) ** 2.4, linear / 12.92)
    to_xyz = np.array([[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]])
    xyz = linear @ to_xyz.T / np.array([0.9505, 1.0, 1.089])
    f = np.where(xyz > 0.008856, np.cbrt(xyz), 7.787 * xyz + 16 / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def _fit(mask, rgb, size):
    height, width = mask.shape
    scale = size / max(height, width)
    target = (max(1, int(width * scale)), max(1, int(height * scale)))
    fitted_mask = np.array(Image.fromarray((mask * 255).astype(np.uint8)).resize(target)) > 128
    fitted_rgb = np.array(Image.fromarray(rgb).resize(target))
    canvas_mask = np.zeros((size, size), bool)
    canvas_rgb = np.zeros((size, size, 3), np.uint8)
    top, left = (size - target[1]) // 2, (size - target[0]) // 2
    canvas_mask[top:top + target[1], left:left + target[0]] = fitted_mask
    canvas_rgb[top:top + target[1], left:left + target[0]] = fitted_rgb
    return canvas_mask, canvas_rgb


def compare(reference_path, generated_path, size=512):
    reference_mask_, reference_rgb = crop(*reference_mask(reference_path))
    generated_mask_, generated_rgb = crop(*generated_mask(generated_path))
    reference_aspect = reference_mask_.shape[0] / reference_mask_.shape[1]
    generated_aspect = generated_mask_.shape[0] / generated_mask_.shape[1]
    a, a_rgb = _fit(reference_mask_, reference_rgb, size)
    b, b_rgb = _fit(generated_mask_, generated_rgb, size)
    both = a & b
    distance = np.linalg.norm(to_lab(a_rgb[both]) - to_lab(b_rgb[both]), axis=-1)
    return {'iou': round(float(both.sum() / max(1, (a | b).sum())), 3),
            'aspect_ratio_delta': round(abs(generated_aspect / reference_aspect - 1), 3),
            'median_dE': round(float(np.median(distance)), 1)}


if __name__ == '__main__':
    print(compare(sys.argv[1], sys.argv[2]))
