"""Image helpers for the Remastered icon pipeline: alpha-correct resizing and the generation references.

Retail item icons are 32x32 RGBA with exact white keyed to transparent (datpipe ItemIcons.cs). Every
resize here works on premultiplied alpha, so a transparent pixel's hidden colour never bleeds into an edge.
"""
import numpy as np
from PIL import Image

REFERENCE_SIZE = 512
BOARD_CELL = 256
# The Character window icons' black ground: the darkest pixels of their art stay above it.
DARK_SURROUND = 24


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


def clear_dark_surround(image, threshold=DARK_SURROUND):
    """The icon with the near-black ground around it made transparent: every pixel at most threshold in every
    channel that the tile's edge reaches through such pixels (4-connected). The Character window's skill, attribute
    and vital icons are opaque, their sphere or disc on black (#7662); keyed, they are judged and drawn like the
    keyed item icons. An icon already transparent at its edge is returned as it is."""
    pixels = np.asarray(image.convert('RGBA')).copy()
    dark = (pixels[..., 3] == 255) & (pixels[..., :3].max(-1) <= threshold)
    height, width = dark.shape
    border = [(y, x) for y in range(height) for x in (0, width - 1)] + [(y, x) for x in range(width) for y in (0, height - 1)]
    if (pixels[..., 3] == 0).any() or not any(dark[cell] for cell in border):
        return image.convert('RGBA')
    reached = np.zeros_like(dark)
    stack = [cell for cell in border if dark[cell]]
    for cell in stack:
        reached[cell] = True
    while stack:
        y, x = stack.pop()
        for ny, nx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
            if 0 <= ny < height and 0 <= nx < width and dark[ny, nx] and not reached[ny, nx]:
                reached[ny, nx] = True
                stack.append((ny, nx))
    pixels[reached] = 0
    return Image.fromarray(pixels, 'RGBA')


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
