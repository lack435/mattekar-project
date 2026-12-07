"""Deterministic corrections applied to a generated icon before review, so they never cost a regeneration.

- reframe -- imagegen often fills the tile more than retail does. Fit the art's opaque bounds to retail's
  (one uniform scale, centred on retail's bounds), and keep the result only when the silhouette check
  improves: retail's bounds include faint edge pixels, so an already well-placed icon can get worse.
- colour -- imagegen drifts in mean colour and lightness. When delta E exceeds the limit, move the art's
  CIELAB mean onto retail's and pull its spread toward retail's (bounded, so the remaster keeps its own
  detail). Rewording the prompt overshoots; this lands within a few delta E. Vivid art brighter than retail
  (a glowing aura, energy shards, a fire) only turns to retail's hue: retail's 32 px effects average far darker
  than they read, and moving lightness and chroma onto them dims a bright glow to mud.

Both, and the checks, measure retail without its detached near-black specks (checks.without_specks): a speck
near the tile's edge would stretch retail's bounds, and the remaster rightly leaves them out.
"""
import numpy as np
from PIL import Image

from tools.icons import checks

OUTPUT_SIZE = 1024
REFRAME_MARGIN = 0.02
SPREAD_RANGE = (0.7, 1.3)
# Art whose mean CIELAB chroma reaches this is vivid: every glowing effect the reviewer had to brighten again by
# hand sat at 35 or more, the muted objects (leather, wood, steel, parchment) well below it.
VIVID_CHROMA = 35.0


def _bounds(alpha, threshold):
    ys, xs = np.nonzero(alpha >= threshold)
    return xs.min(), ys.min(), xs.max() + 1, ys.max() + 1


def reframe(retail, generated, size=OUTPUT_SIZE):
    """The art scaled and moved so its opaque bounds fit inside retail's, centred on them."""
    rx0, ry0, rx1, ry1 = (value / retail.width for value in _bounds(np.asarray(retail.convert('RGBA'))[..., 3], 1))
    art = generated.convert('RGBA')
    crop = art.crop(_bounds(np.asarray(art)[..., 3], 64))
    scale = min((rx1 - rx0) * size / crop.width, (ry1 - ry0) * size / crop.height)
    crop = crop.resize((max(1, round(crop.width * scale)), max(1, round(crop.height * scale))), Image.LANCZOS)
    out = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    centre_x, centre_y = (rx0 + rx1) / 2 * size, (ry0 + ry1) / 2 * size
    out.alpha_composite(crop, (int(round(centre_x - crop.width / 2)), int(round(centre_y - crop.height / 2))))
    return out


def _into_gamut(lab, steps=12):
    """CIELAB with each colour outside sRGB moved in by lowering its chroma alone (a and b scaled together, which
    keeps the hue): clipping the RGB channels instead dims a bright colour and shifts its hue."""
    def inside(values):
        linear = checks.lab_to_linear(values)
        return ((linear >= -1e-4) & (linear <= 1.0 + 1e-4)).all(-1)

    out = ~inside(lab)
    if not out.any():
        return lab
    colours = lab[out]
    low, high = np.zeros(len(colours)), np.ones(len(colours))  # a grey (no chroma) is always inside
    for _ in range(steps):
        middle = (low + high) / 2.0
        fits = inside(np.concatenate([colours[:, :1], colours[:, 1:] * middle[:, None]], -1))
        low, high = np.where(fits, middle, low), np.where(fits, high, middle)
    lab = lab.copy()
    lab[out] = np.concatenate([colours[:, :1], colours[:, 1:] * low[:, None]], -1)
    return lab


def colour_match(retail, generated):
    """(art, hue_only): the art with its opaque pixels' CIELAB mean moved to retail's and its spread pulled toward
    retail's; or, for vivid art brighter than retail, every pixel's hue turned by the angle between the two mean
    hues, keeping its lightness and chroma (a near-neutral part, such as an arrowhead in a fire, barely moves)."""
    source = np.asarray(generated.convert('RGBA')).astype(np.float32) / 255.0
    retail_lab = checks.mean_lab(retail)
    target = retail_lab.mean(0)
    lab = checks.srgb_to_lab(source[..., :3])
    opaque = source[..., 3] >= 0.5
    mean, spread = lab[opaque].mean(0), lab[opaque].std(0)
    hue_only = bool(np.hypot(mean[1], mean[2]) >= VIVID_CHROMA and mean[0] > target[0])
    if hue_only:
        turn = np.arctan2(target[2], target[1]) - np.arctan2(mean[2], mean[1])
        cos, sin = np.cos(turn), np.sin(turn)
        lab = _into_gamut(np.stack([lab[..., 0], lab[..., 1] * cos - lab[..., 2] * sin,
                                    lab[..., 1] * sin + lab[..., 2] * cos], -1))
    else:
        scale = np.clip(retail_lab.std(0) / np.maximum(spread, 1e-3), *SPREAD_RANGE)
        lab = (lab - mean) * scale + target
    out = np.concatenate([checks.lab_to_srgb(lab), source[..., 3:4]], -1)
    return Image.fromarray((out * 255.0 + 0.5).astype(np.uint8), 'RGBA'), hue_only


def square(art):
    """The art centred on a transparent square canvas, so a non-square image is never stretched."""
    side = max(art.size)
    if art.width == art.height:
        return art
    canvas = Image.new('RGBA', (side, side), (0, 0, 0, 0))
    canvas.alpha_composite(art, ((side - art.width) // 2, (side - art.height) // 2))
    return canvas


def _clear_border(opaque):
    """The share of the outer ring (1/32 of the side wide) that is not opaque."""
    width = max(1, opaque.shape[0] // 32)
    ring = np.ones_like(opaque, dtype=bool)
    ring[width:-width, width:-width] = False
    return float(1.0 - opaque[ring].mean())


def finalize(retail, generated, match_colour=True):
    """(final art, report); the report's 'applied' lists the corrections made. match_colour=False
    keeps the generated colours: the colour match shifts the whole icon, which tints a neutral detail on a strongly
    coloured ground (grey shock-wave rings on a red scroll turn blue)."""
    retail = checks.without_specks(retail)
    art = square(generated.convert('RGBA'))
    if not (np.asarray(art)[..., 3] >= 64).any():
        raise ValueError('the generated icon has no opaque pixels')
    if not (np.asarray(retail.convert('RGBA'))[..., 3] > 0).any():
        raise ValueError('the retail icon has no opaque pixels')
    # An image that came back on a solid background is opaque at the tile's edge, where retail is clear. Accepted
    # concepts keep at least 0.87 of that border clear, however large the object is drawn.
    if _clear_border(np.asarray(retail.convert('RGBA'))[..., 3] > 0) >= 0.5 and _clear_border(
            np.asarray(art)[..., 3] >= 64) < 0.5:
        raise ValueError('the generated icon lost its transparent background (ask for it to be kept)')
    applied = []
    if art.size != (OUTPUT_SIZE, OUTPUT_SIZE):
        art = art.resize((OUTPUT_SIZE, OUTPUT_SIZE), Image.LANCZOS)
    before = checks.silhouette_iou(retail, art)
    framed = reframe(retail, art)
    after = checks.silhouette_iou(retail, framed)
    if after > before + REFRAME_MARGIN:
        art = framed
        applied.append(f'reframed {before:.2f}->{after:.2f}')
    delta_e, _ = checks.colour_shift(retail, art)
    if not match_colour:
        applied.append('colour kept')
    elif delta_e > checks.COLOUR_LIMIT:
        art, hue_only = colour_match(retail, art)
        applied.append(f"colour {'hue ' if hue_only else ''}{delta_e:.0f}->{checks.colour_shift(retail, art)[0]:.0f}")
    result = checks.report(retail, art)
    result['applied'] = applied
    return art, result
