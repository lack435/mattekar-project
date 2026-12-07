"""Derived icons: retail recoloured one render to make many icons (a taper in twelve colours, a talisman in eight
woods, a phial in five metals). Generating each sibling separately gives a different drawing each time, so a sibling
is derived from its accepted master instead: the master's final, recoloured the way the two retail icons differ.

- same render -- a sibling is the master recoloured when their outlines match (SAME_OUTLINE) and their fine
  structure matches everywhere: the weakest tenth of the 5x5 neighbourhoods (structure) still correlate in
  luminance. A scroll whose symbol differs from its master's keeps the parchment's outline and most of its
  shading, but not the symbol's structure; a recolour moves colour, not detail. A recolour can still change a
  material the 32 px art cannot show (a leather hood where the master has a mail coif): the reviewer sees each
  derived icon beside its master.
- recolour -- a per-pixel colour transfer. Each retail pixel inside both outlines gives a transform from the master's
  colour to the sibling's, in CIELAB: lightness by an offset; colour anchored so the master's retail colour maps to
  the sibling's, with the variation around it turned and scaled where both are coloured, shrunk toward grey where the
  sibling is grey, and shifted where the master is grey. Retail's pixel noise is not a colour: both icons are first
  averaged over like-coloured neighbours. Each pixel of the master's final then takes a blend of the transforms of
  the retail pixels near it, weighted by distance and by how close each one's master colour is to the final pixel's
  own (a joint bilateral upsampling), so a red fuse follows the fuse's transform and the metal beside it the
  metal's, and any number of parts change colour at once.
"""
import numpy as np
from PIL import Image

from tools.icons import checks

# The share of both outlines within a pixel of the other's (checks.outline_match) for one render.
SAME_OUTLINE = 0.95
# The weakest tenth of the 5x5 neighbourhoods inside both outlines must correlate at least this well. Accepted
# recolours scored 0.62-1.0 (a phial whose retail spark is drawn differently scored below; it is generated, or
# derived by hand with --from); a scroll whose symbol differs from its master's 0.45 at most.
SAME_STRUCTURE = 0.5
STRUCTURE_QUANTILE = 10
STRUCTURE_RADIUS = 2
FLAT = 3.0  # a neighbourhood whose luminance varies less than this has no structure to compare
MIN_WINDOW = 6
# The transfer: the retail neighbours a final pixel blends, their weight by distance (retail pixels) and by colour
# (delta E between the final pixel and the retail pixel's master colour), and the chroma below which a colour has no
# hue to turn.
REACH = 2
SPATIAL_SIGMA = 0.8
RANGE_SIGMA = 18.0
GREY_CHROMA = 6.0
MAX_SCALE = 2.0
# Retail's noise: each retail pixel is averaged with its 5x5 neighbours of like colour (delta E) in the master.
SMOOTH_SIGMA = 10.0


def _outline(image):
    return np.asarray(image.convert('RGBA'))[..., 3] >= 128


def _lab(image):
    rgba = np.asarray(image.convert('RGBA')).astype(np.float64) / 255.0
    return checks.srgb_to_lab(rgba[..., :3]), rgba[..., 3]


def _window_sums(values, mask, radius):
    """The sum of values over each pixel's (2r+1)^2 neighbourhood, counting only masked pixels."""
    padded = np.pad(np.where(mask, values, 0.0), radius)
    size = values.shape[0]
    total = np.zeros(values.shape)
    for dy in range(2 * radius + 1):
        for dx in range(2 * radius + 1):
            total += padded[dy:dy + size, dx:dx + size]
    return total


def _outlines_match(master, sibling):
    return master.size == sibling.size and checks.outline_match(_outline(master), _outline(sibling)) >= SAME_OUTLINE


def structure(master_retail, sibling_retail):
    """The STRUCTURE_QUANTILE-th percentile, over the pixels inside both outlines, of the local (5x5) luminance
    correlation between the two icons: 1.0 where every neighbourhood's detail lines up. A neighbourhood flat in one
    agrees when it is nearly flat in the other too, and disagrees against real detail."""
    master, sibling = checks.without_specks(master_retail), checks.without_specks(sibling_retail)
    both = _outline(master) & _outline(sibling)
    if not both.any():
        return 0.0
    weights = np.array([0.299, 0.587, 0.114])
    a = np.asarray(master.convert('RGB')).astype(np.float64) @ weights
    b = np.asarray(sibling.convert('RGB')).astype(np.float64) @ weights
    sums = {name: _window_sums(values, both, STRUCTURE_RADIUS)
            for name, values in (('n', np.ones_like(a)), ('a', a), ('b', b), ('aa', a * a), ('bb', b * b), ('ab', a * b))}
    count = np.maximum(sums['n'], 1.0)
    mean_a, mean_b = sums['a'] / count, sums['b'] / count
    var_a = np.maximum(sums['aa'] / count - mean_a ** 2, 0.0)
    var_b = np.maximum(sums['bb'] / count - mean_b ** 2, 0.0)
    cov = sums['ab'] / count - mean_a * mean_b
    spread_a, spread_b = np.sqrt(var_a), np.sqrt(var_b)
    flat_a, flat_b = spread_a <= FLAT, spread_b <= FLAT
    # Flat against nearly flat (a smooth gradient either side of FLAT) agrees; flat against real detail does not.
    nearly_flat = np.maximum(spread_a, spread_b) <= 3 * FLAT
    corr = np.where(flat_a | flat_b, np.where(nearly_flat, 1.0, 0.0),
                    cov / np.sqrt(np.maximum(var_a * var_b, 1e-12)))
    counted = both & (sums['n'] >= MIN_WINDOW)
    return float(np.percentile(corr[counted], STRUCTURE_QUANTILE)) if counted.any() else 0.0


def same_render(master_retail, sibling_retail):
    """Whether the sibling is the master recoloured: the same outline and the same fine structure."""
    if not _outlines_match(checks.without_specks(master_retail), checks.without_specks(sibling_retail)):
        return False
    return structure(master_retail, sibling_retail) >= SAME_STRUCTURE


def suggest(sibling_retail, masters):
    """The first of masters ({did: retail icon}, in order of preference) the sibling is a recolour of, or None."""
    return next((did for did, master_retail in masters.items() if same_render(master_retail, sibling_retail)), None)


class MasterIndex:
    """suggest over many siblings at once (#3992: thousands of loot recolours against every accepted master). The
    masters' outlines are prepared once and a sibling's outline is scored against all of them in one array pass,
    the same score as checks.outline_match; only the masters that pass go on to the costly structure check, in
    masters' order of preference. suggest(sibling) answers exactly as suggest(sibling, masters) does."""

    def __init__(self, masters):
        self._masters = masters
        groups = {}
        for did, master_retail in masters.items():
            outline = _outline(checks.without_specks(master_retail))
            groups.setdefault(outline.shape, ([], [], []))
            dids, outlines, grown = groups[outline.shape]
            dids.append(did)
            outlines.append(outline)
            grown.append(checks._grow(outline))
        self._groups = {shape: (dids, np.stack(outlines), np.stack(grown))
                        for shape, (dids, outlines, grown) in groups.items()}

    def suggest(self, sibling_retail):
        outline = _outline(checks.without_specks(sibling_retail))
        group = self._groups.get(outline.shape)
        if group is None:
            return None
        dids, outlines, grown = group
        within = (outlines & checks._grow(outline)).sum(axis=(1, 2)) + (grown & outline).sum(axis=(1, 2))
        scores = within / np.maximum(1, outlines.sum(axis=(1, 2)) + outline.sum())
        for index in np.nonzero(scores >= SAME_OUTLINE)[0]:
            did = dids[index]
            if structure(self._masters[did], sibling_retail) >= SAME_STRUCTURE:
                return did
        return None


def _smoothed(lab, valid, guide):
    """Retail Lab averaged over its 5x5 neighbours of like colour in the guide: retail's pixel noise, copied into
    the transforms, would tint a smooth remaster."""
    size = lab.shape[0]
    total, weights = np.zeros_like(lab), np.zeros(lab.shape[:2])
    for dy in range(-2, 3):
        for dx in range(-2, 3):
            ys, xs = np.clip(np.arange(size) + dy, 0, size - 1), np.clip(np.arange(size) + dx, 0, size - 1)
            colour_distance = ((guide - guide[ys][:, xs]) ** 2).sum(-1)
            weight = valid[ys][:, xs] * np.exp(-(dy * dy + dx * dx) / 2.0) * np.exp(
                -colour_distance / (2 * SMOOTH_SIGMA ** 2))
            total += weight[..., None] * lab[ys][:, xs]
            weights += weight
    return np.where(weights[..., None] > 0, total / np.maximum(weights, 1e-8)[..., None], lab)


def _transforms(master_retail, sibling_retail):
    """Per retail pixel: (valid, master Lab, lightness offset, turn cos and sin, scale, master ab, sibling ab)."""
    master_lab, master_alpha = _lab(checks.without_specks(master_retail))
    sibling_lab, sibling_alpha = _lab(checks.without_specks(sibling_retail))
    valid = (master_alpha >= 0.5) & (sibling_alpha >= 0.5)
    guide = master_lab
    master_lab, sibling_lab = _smoothed(master_lab, valid, guide), _smoothed(sibling_lab, valid, guide)
    master_ab, sibling_ab = master_lab[..., 1:], sibling_lab[..., 1:]
    master_chroma = np.hypot(master_ab[..., 0], master_ab[..., 1])
    sibling_chroma = np.hypot(sibling_ab[..., 0], sibling_ab[..., 1])
    master_coloured, sibling_coloured = master_chroma >= GREY_CHROMA, sibling_chroma >= GREY_CHROMA
    turn = master_coloured & sibling_coloured
    angle = np.arctan2(sibling_ab[..., 1], sibling_ab[..., 0]) - np.arctan2(master_ab[..., 1], master_ab[..., 0])
    # Where the master's retail is grey, its final can still be coloured (a powder's pale crystals drawn blue): there
    # the final's colour turns and scales as the recolour does, rather than staying the master's.
    changed = np.hypot(*np.moveaxis(sibling_ab - master_ab, -1, 0))
    whole_cos, whole_sin, whole_scale = _whole_turn(angle, master_chroma, sibling_chroma, changed, valid & turn,
                                                    valid & master_coloured)
    cos = np.where(turn, np.cos(angle), np.where(master_coloured, 1.0, whole_cos))
    sin = np.where(turn, np.sin(angle), np.where(master_coloured, 0.0, whole_sin))
    scale = np.where(master_coloured, np.clip(sibling_chroma / np.maximum(master_chroma, 1e-6), 0.0, MAX_SCALE),
                     whole_scale)
    lightness = sibling_lab[..., 0] - master_lab[..., 0]
    return valid, master_lab, lightness, cos, sin, scale, master_ab, sibling_ab


def _whole_turn(angle, master_chroma, sibling_chroma, changed, turning, coloured):
    """(cos, sin, scale) of the recolour as a whole: its turn, the mean over the pixels coloured in both weighted by
    how far each one's colour changed (a part left alike, a phial's fuse, does not hold the turn back), and the ratio
    of the sibling's chroma to the master's over the coloured pixels that changed (0 when the recolour went grey).
    No change when nothing coloured changed."""
    moved = coloured & (changed >= GREY_CHROMA)
    if not moved.any():
        return 1.0, 0.0, 1.0
    scale = float(np.clip(sibling_chroma[moved].sum() / max(master_chroma[moved].sum(), 1e-6), 0.0, MAX_SCALE))
    turned = turning & moved
    if not turned.any():
        return 1.0, 0.0, scale
    weight = changed[turned]
    mean = np.arctan2((np.sin(angle[turned]) * weight).sum(), (np.cos(angle[turned]) * weight).sum())
    return float(np.cos(mean)), float(np.sin(mean)), scale


def recolour(master_final, master_retail, sibling_retail):
    """The master's final recoloured to the sibling by the per-pixel colour transfer; alpha is untouched."""
    if not _outlines_match(checks.without_specks(master_retail), checks.without_specks(sibling_retail)):
        raise ValueError('the sibling is not the master recoloured: their outlines differ')
    art = master_final.convert('RGBA')
    if art.width != art.height:
        raise ValueError(f'the master final is {art.width}x{art.height}; post writes square finals')
    valid, master_lab, lightness, cos, sin, scale, master_ab, sibling_ab = _transforms(master_retail, sibling_retail)
    lab, alpha = _lab(art)
    size, retail_size = art.width, master_lab.shape[0]
    # Each final pixel's position in retail pixel units (retail pixel centres at k + 0.5).
    coords = (np.arange(size) + 0.5) * retail_size / size
    ys, xs = np.meshgrid(coords, coords, indexing='ij')
    base_y, base_x = np.floor(ys).astype(int), np.floor(xs).astype(int)
    total, weights = np.zeros(lab.shape), np.zeros(lab.shape[:2])
    for dy in range(-REACH, REACH + 1):
        for dx in range(-REACH, REACH + 1):
            cy, cx = base_y + dy, base_x + dx
            inside = (cy >= 0) & (cy < retail_size) & (cx >= 0) & (cx < retail_size)
            cy, cx = np.clip(cy, 0, retail_size - 1), np.clip(cx, 0, retail_size - 1)
            distance = (ys - (cy + 0.5)) ** 2 + (xs - (cx + 0.5)) ** 2
            colour_distance = ((lab - master_lab[cy, cx]) ** 2).sum(-1)
            weight = (inside & valid[cy, cx]) * np.exp(-distance / (2 * SPATIAL_SIGMA ** 2)) * np.exp(
                -colour_distance / (2 * RANGE_SIGMA ** 2))
            a = lab[..., 1] - master_ab[cy, cx][..., 0]
            b = lab[..., 2] - master_ab[cy, cx][..., 1]
            c, s, k = cos[cy, cx], sin[cy, cx], scale[cy, cx]
            moved = np.stack([lab[..., 0] + lightness[cy, cx],
                              sibling_ab[cy, cx][..., 0] + k * (c * a - s * b),
                              sibling_ab[cy, cx][..., 1] + k * (s * a + c * b)], -1)
            total += weight[..., None] * moved
            weights += weight
    # A pixel no retail pixel speaks for (beyond both outlines, its colour unlike any near it) keeps its colour.
    result = np.where(weights[..., None] > 1e-8, total / np.maximum(weights, 1e-8)[..., None], lab)
    rgb = np.clip(checks.lab_to_srgb(result), 0.0, 1.0)
    pixels = np.concatenate([rgb, alpha[..., None]], -1)
    return Image.fromarray((pixels * 255.0 + 0.5).astype(np.uint8), 'RGBA')
