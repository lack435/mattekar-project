"""A painted canvas's weave, laid over a Town Network portrait (batch 07).

Retail's portraits are in-game snapshots behind a canvas filter: a fine plain weave and a dithery grain that
read as a painting on canvas. Imagegen paints smooth oils, so the pipeline adds the weave back to every
portrait the same way. It is drawn here, never taken from retail pixels.
"""
import numpy as np
from PIL import Image

SEED = 380815


def weave(width, height, pitch, seed=SEED):
    """A loose canvas weave in 0..1 around .5: fine warp and weft threads of uneven thickness and tone that
    wander a little, crossing without a regular checker, plus a dithery speckle."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:height, 0:width].astype(np.float32)

    def threads(along, across, count):
        wobble = np.interp(along, np.linspace(0, along.max() + 1, 64), rng.normal(0, pitch * .25, 64))
        phase = (across + wobble) / pitch
        index = np.floor(phase).astype(int) % count
        tone = rng.normal(1, .25, count)[index]
        return np.sin(np.pi * (phase % 1)) ** 1.5 * tone

    warp = threads(y, x, width // max(1, int(pitch)) + 2)
    weft = threads(x, y, height // max(1, int(pitch)) + 2)
    cloth = .5 * (warp + weft)
    speckle = rng.normal(0, 1, (height, width))
    value = .5 + .35 * (cloth - cloth.mean()) / (cloth.std() + 1e-6) * .25 + .45 * speckle * .25
    return np.clip(value, 0, 1)


# Retail's grain, measured at its own 256 px scale (std of detail finer than a 2 px blur), is about 22-27; a
# 5 px weave at this swing lands near it on a 512 x 1024 portrait (the user compared it beside retail).
PITCH = 5
STRENGTH = 1.2


def apply(image, strength=STRENGTH, pitch=PITCH):
    """image with the canvas pressed into it: each pixel's light scaled by the weave around its mean. The swing
    is capped symmetrically by the pixel's headroom to white, so a highlight is woven less rather than clipped
    darker, and every region keeps its brightness."""
    art = np.asarray(image.convert('RGB'), dtype=np.float32) / 255
    w = weave(art.shape[1], art.shape[0], pitch)[..., None]
    swing = 2 * strength * (w - w.mean())
    headroom = (1 - art) / np.maximum(art, 1e-4)
    out = art * (1 + np.clip(swing, -headroom, headroom))
    return Image.fromarray(np.uint8(np.clip(out, 0, 1) * 255 + .5))
