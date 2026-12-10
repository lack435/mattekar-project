"""Automatic checks of a Remastered icon against its retail original, judged at the size it replaces (32 px for
an item or spell icon, 20 or 25 for a skill or attribute).

Each check answers one question a reviewer would otherwise ask by eye:

- silhouette -- does the shape cover the same pixels at 32x32? Each alpha mask's share that lies within a
  pixel of the other's, so a thin diagonal (an arrow, a staff) one pixel off still matches while a mirrored or
  misread outline does not.
- fill -- does it fill the tile as much (the larger bounding-box side over the tile)?
- colour -- is the mean colour of the opaque pixels close in CIELAB (delta E; lightness shift separately)?
- structure -- how alike are the two at 32x32 (SSIM of luminance on grey and of alpha)? A score far below a
  batch's others marks an icon to look at for orientation: a pair of gauntlets drawn upside down keeps a
  similar silhouette, and at 32 pixels no rotation of it scores well either, so the turn itself cannot be
  measured -- only that the icon does not match.
- holes -- does the remaster keep the openings retail has (a ring's centre, a key's bow)? Retail draws the
  magical/elemental effect on a one-pixel contour along every edge, an opening's included, and the backdrop shows
  through the opening; a remaster that fills an opening in loses both.
"""
from collections import deque

import numpy as np
from PIL import Image

from tools.icons.images import on_grey, resize

MASK_SIZE = 256
# An enclosed region smaller than this fraction of the tile is a speck between strokes, not an opening.
MIN_HOLE_FRACTION = 0.001
MIN_RETAIL_HOLE_PIXELS = 4

# Retail art carries specks of near-black (every channel at most DARK_SPECK) detached from the object: what is left
# of an artist's dark outline after the reduction to 32 px. The client draws them, but they are not the object.
DARK_SPECK = 40
MAX_SPECK_PIXELS = 4

SILHOUETTE_FLOOR = 0.9
FILL_TOLERANCE = 0.08
COLOUR_LIMIT = 8.0
HOLE_FLOOR = 0.6


def without_specks(retail):
    """The retail icon with its detached near-black specks made clear: groups of at most MAX_SPECK_PIXELS dark
    pixels sharing no edge with the object (an outline's dashes meet it at a corner at most). imagegen copies them
    as detail, and they stretch retail's bounds. A dark object, or a dark outline joined to one, is a larger group
    or shares an edge with it, and stays. The cost: a thin dark line drawn broken at 32 px loses its last few
    pixels (a prong's tip), which the smooth reference showed only as a faint smudge."""
    pixels = np.asarray(retail.convert('RGBA')).copy()
    opaque = pixels[..., 3] > 0
    dark = opaque & (pixels[..., :3].max(-1) <= DARK_SPECK)
    body = opaque & ~dark
    near_body = _grow_edge(body)
    for part in _components(dark):
        cells = tuple(np.array(part).T)
        if len(part) <= MAX_SPECK_PIXELS and not near_body[cells].any():
            pixels[cells + (3,)] = 0
    if not (pixels[..., 3] > 0).any():  # nothing but specks: they are the icon
        return retail.convert('RGBA')
    return Image.fromarray(pixels, 'RGBA')


def at_retail_size(retail, generated):
    """The remaster at the size of the retail icon it replaces: 32 px for an item or spell, 20 or 25 for a skill or
    attribute (#7662)."""
    return resize(generated, retail.width)


def _alpha_mask(image, threshold=128):
    return np.asarray(image.convert('RGBA'))[..., 3] >= threshold


def silhouette_iou(retail, generated):
    """Intersection over union of the alpha masks at 32x32: exact, so post can tell which framing fits better."""
    a, b = _alpha_mask(retail), _alpha_mask(at_retail_size(retail, generated))
    return float((a & b).sum() / max(1, (a | b).sum()))


def _grow(mask):
    """The mask grown by one pixel in every direction, diagonals too (8-connected): every pixel within a pixel of it."""
    padded = np.pad(mask, 1)
    grown = np.zeros_like(mask)
    for dy in range(3):
        for dx in range(3):
            grown |= padded[dy:dy + mask.shape[0], dx:dx + mask.shape[1]]
    return grown


def _grow_edge(mask):
    """The mask and every pixel sharing an edge with it (4-connected): no pixel that meets it at a corner only."""
    padded = np.pad(mask, 1)
    return mask | padded[:-2, 1:-1] | padded[2:, 1:-1] | padded[1:-1, :-2] | padded[1:-1, 2:]


def outline_match(a, b):
    """The share of both masks that lies within a pixel of the other, diagonally too: 1.0 for the same outline,
    whatever a one-pixel offset in any direction does to a thin shape's intersection over union."""
    return float(((a & _grow(b)).sum() + (b & _grow(a)).sum()) / max(1, a.sum() + b.sum()))


def silhouette(retail, generated):
    """outline_match of the two alpha masks at 32x32."""
    return outline_match(_alpha_mask(retail), _alpha_mask(at_retail_size(retail, generated)))


def fill(image):
    mask = _alpha_mask(image)
    ys, xs = np.nonzero(mask)
    if not len(xs):
        return 0.0
    return float(max(np.ptp(xs) + 1, np.ptp(ys) + 1) / mask.shape[0])


def srgb_to_lab(rgb):
    linear = np.where(rgb > 0.04045, ((rgb + 0.055) / 1.055) ** 2.4, rgb / 12.92)
    xyz = linear @ np.array([[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]]).T
    xyz = xyz / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 0.008856, np.cbrt(xyz), 7.787 * xyz + 16.0 / 116.0)
    return np.stack([116.0 * f[..., 1] - 16.0, 500.0 * (f[..., 0] - f[..., 1]), 200.0 * (f[..., 1] - f[..., 2])], -1)


def lab_to_linear(lab):
    """Linear RGB, unclipped: a channel outside 0..1 marks a colour outside sRGB."""
    fy = (lab[..., 0] + 16.0) / 116.0
    f = np.stack([fy + lab[..., 1] / 500.0, fy, fy - lab[..., 2] / 200.0], -1)
    xyz = np.where(f > 0.206893, f ** 3, (f - 16.0 / 116.0) / 7.787) * np.array([0.95047, 1.0, 1.08883])
    return xyz @ np.array([[3.2406, -1.5372, -0.4986], [-0.9689, 1.8758, 0.0415], [0.0557, -0.2040, 1.0570]]).T


def lab_to_srgb(lab):
    linear = np.clip(lab_to_linear(lab), 0.0, 1.0)
    return np.where(linear > 0.0031308, 1.055 * linear ** (1 / 2.4) - 0.055, 12.92 * linear)


def mean_lab(image):
    """Mean CIELAB colour of the opaque pixels."""
    rgba = np.asarray(image.convert('RGBA')).astype(np.float32) / 255.0
    mask = rgba[..., 3] >= 0.5
    if not mask.any():
        return np.zeros(3)
    return srgb_to_lab(rgba[..., :3][mask])


def colour_shift(retail, generated):
    """(delta E of the mean colours, lightness shift), the remaster judged at retail size."""
    a, b = mean_lab(retail).mean(0), mean_lab(at_retail_size(retail, generated)).mean(0)
    return float(np.linalg.norm(a - b)), float(b[0] - a[0])


def _box(values, size):
    pad = size // 2
    padded = np.pad(values, pad, mode='reflect')
    total = np.pad(padded.cumsum(0).cumsum(1), ((1, 0), (1, 0)))
    return (total[size:, size:] - total[:-size, size:] - total[size:, :-size] + total[:-size, :-size]) / (size * size)


def ssim(a, b, data_range=255.0, window=7):
    c1, c2 = (0.01 * data_range) ** 2, (0.03 * data_range) ** 2
    ma, mb = _box(a, window), _box(b, window)
    va, vb = _box(a * a, window) - ma * ma, _box(b * b, window) - mb * mb
    covariance = _box(a * b, window) - ma * mb
    return float((((2 * ma * mb + c1) * (2 * covariance + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2))).mean())


def structure(retail, generated):
    small = at_retail_size(retail, generated)
    luminance = ssim(*(np.asarray(on_grey(image).convert('L')).astype(np.float32) for image in (retail, small)))
    alpha = ssim(*(np.asarray(image.convert('RGBA'))[..., 3].astype(np.float32) for image in (retail, small)))
    return 0.5 * (luminance + alpha)


def enclosed(clear):
    """The clear pixels not connected to the tile's border through clear pixels (4-connected)."""
    height, width = clear.shape
    reached = np.zeros_like(clear)
    queue = deque()
    for y in range(height):
        for x in range(width):
            if (y in (0, height - 1) or x in (0, width - 1)) and clear[y, x]:
                reached[y, x] = True
                queue.append((y, x))
    while queue:
        y, x = queue.popleft()
        for ny, nx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
            if 0 <= ny < height and 0 <= nx < width and clear[ny, nx] and not reached[ny, nx]:
                reached[ny, nx] = True
                queue.append((ny, nx))
    return clear & ~reached


def openings(generated):
    """The remaster's openings at MASK_SIZE: enclosed transparent regions, specks dropped."""
    holes = enclosed(np.asarray(resize(generated, MASK_SIZE))[..., 3] < 128)
    return holes if holes.sum() >= MASK_SIZE * MASK_SIZE * MIN_HOLE_FRACTION else np.zeros_like(holes)


def _components(mask):
    """The 4-connected components of a mask, as lists of (y, x)."""
    seen = np.zeros_like(mask)
    parts = []
    for start in zip(*np.nonzero(mask)):
        if seen[start]:
            continue
        seen[start] = True
        queue, part = deque([start]), []
        while queue:
            y, x = queue.popleft()
            part.append((y, x))
            for ny, nx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                if 0 <= ny < mask.shape[0] and 0 <= nx < mask.shape[1] and mask[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True
                    queue.append((ny, nx))
        parts.append(part)
    return parts


def hole_match(retail, holes):
    """The share of retail's openings within a pixel of the remaster's openings at 32x32; None when retail
    has none. A retail opening is an enclosed clear region of at least MIN_RETAIL_HOLE_PIXELS: single pixels
    left between the dots of a dithered outline are not openings."""
    retail_holes = np.zeros((retail.height, retail.width), bool)
    for part in _components(enclosed(np.asarray(retail.convert('RGBA'))[..., 3] == 0)):
        if len(part) >= MIN_RETAIL_HOLE_PIXELS:
            retail_holes[tuple(np.array(part).T)] = True
    if not retail_holes.any():
        return None
    small = np.asarray(Image.fromarray((holes * 255).astype(np.uint8)).resize(retail.size, Image.BOX)) > 100
    return float((retail_holes & _grow(small)).sum() / retail_holes.sum())


def report(retail, generated):
    """Every check, and the flags a reviewer should look at."""
    delta_e, lightness = colour_shift(retail, generated)
    match = hole_match(retail, openings(generated))
    result = {
        'silhouette': round(silhouette(retail, generated), 3),
        'fill_retail': round(fill(retail), 2),
        'fill': round(fill(at_retail_size(retail, generated)), 2),
        'colour_delta_e': round(delta_e, 1),
        'lightness_shift': round(lightness, 1),
        'structure': round(structure(retail, generated), 3),
        'hole_match': None if match is None else round(match, 2),
    }
    flags = []
    if result['silhouette'] < SILHOUETTE_FLOOR:
        flags.append('shape')
    if abs(result['fill'] - result['fill_retail']) > FILL_TOLERANCE:
        flags.append('framing')
    if result['colour_delta_e'] > COLOUR_LIMIT:
        flags.append('colour')
    if result['hole_match'] is not None and result['hole_match'] < HOLE_FLOOR:
        flags.append('holes')
    result['flags'] = flags
    return result


def structure_outliers(reports, ratio=0.6):
    """The icons whose structure score sits far below the batch's median: look at them for a turned or
    misread object. Takes {did: report}; a batch of one has no median to compare against."""
    scores = {did: entry['structure'] for did, entry in reports.items() if entry.get('structure') is not None}
    if len(scores) < 2:
        return set()
    median = float(np.median(list(scores.values())))
    return {did for did, score in scores.items() if score < ratio * median}
