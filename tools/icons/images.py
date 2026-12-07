"""Image helpers for the Remastered icon pipeline: alpha-correct resizing and the generation references.

Retail item icons are 32x32 RGBA with exact white keyed to transparent (datpipe ItemIcons.cs). Every
resize here works on premultiplied alpha, so a transparent pixel's hidden colour never bleeds into an edge.
"""
import numpy as np
from PIL import Image

REFERENCE_SIZE = 512
BOARD_CELL = 256


def _premultiplied(image):
    a = np.asarray(image.convert('RGBA')).astype(np.float32) / 255.0
    return np.concatenate([a[..., :3] * a[..., 3:4], a[..., 3:4]], -1)


def _unpremultiplied(pre):
    alpha = np.clip(pre[..., 3:4], 1e-6, 1.0)
    rgb = np.clip(pre[..., :3] / alpha, 0.0, 1.0)
    out = np.concatenate([rgb, np.clip(pre[..., 3:4], 0.0, 1.0)], -1)
    return Image.fromarray((out * 255.0 + 0.5).astype(np.uint8), 'RGBA')


def resize(image, size, method=Image.LANCZOS):
    """A square RGBA resize on premultiplied alpha."""
    pre = _premultiplied(image)
    channels = [np.asarray(Image.fromarray(pre[..., c]).resize((size, size), method)) for c in range(4)]
    return _unpremultiplied(np.stack(channels, -1))


def soft_reference(retail):
    """The retail icon enlarged smoothly. A nearest-neighbour enlargement makes imagegen copy the pixel
    stair-steps as geometry; a bicubic one reads as the object and still shows its small details."""
    return resize(retail, REFERENCE_SIZE, Image.BICUBIC)


def on_grey(image, grey=(96, 96, 100)):
    """The icon composited on a neutral grey, as RGB (for review sheets and structural comparison)."""
    background = Image.new('RGBA', image.size, grey + (255,))
    background.alpha_composite(image.convert('RGBA'))
    return background.convert('RGB')


def board(icons, columns=4):
    """A style sheet: icons nearest-enlarged (retail) or downsized (remasters) into a transparent grid."""
    rows = (len(icons) + columns - 1) // columns
    sheet = Image.new('RGBA', (columns * BOARD_CELL, rows * BOARD_CELL), (0, 0, 0, 0))
    inner = BOARD_CELL - 32
    for index, icon in enumerate(icons):
        icon = icon.convert('RGBA')
        tile = icon.resize((inner, inner), Image.NEAREST) if icon.width < inner else resize(icon, inner)
        sheet.alpha_composite(tile, ((index % columns) * BOARD_CELL + 16, (index // columns) * BOARD_CELL + 16))
    return sheet
