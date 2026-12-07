"""ADR 0027 P3-A Restored World Art terrain recipe (v1, tileable Lanczos) -- reference.

Reproducible restoration of the retail per-type terrain ground textures that the
UE splat material (M_AcTerrainSplat) tiles across the landscape. The recipe is
conservative resampling, not a remaster: it upscales a small source tile to a modern
target so the tiled ground reads sharply up close, without redesigning the surface
or inventing new detail.

  1. wrap-pad the source (the material tiles these textures, so the resample must
     be seamless -- a plain edge-clamp Lanczos would leave a faint tile-seam grid);
  2. Lanczos fit to the target (aspect-preserving; a no-op when already >= target);
  3. a fixed, mild unsharp pass to recover midtone detail the source resolution and
     era compression softened.

This Pillow implementation is the reviewed reference. The shipped array is built on the
player's machine by datpipe's C# port (datpipe/TerrainRestoreRecipe.cs, command
export-runtime-terrain-array-restored, issue #1682), whose pre-compression output
matches restore() here byte for byte at the shipped 1024 px target; this module keeps
the recipe definition and its property tests. Deterministic and model-free (NumPy +
Pillow), applied to the user's own DAT pixels, so it needs no ADR 0004 model-provenance
carve-out.
"""

from __future__ import annotations

import numpy as np
from PIL import Image, ImageFilter

RECIPE_ID = "restored-terrain-lanczos-v1"
RECIPE_REVISION = 1
DEFAULT_TARGET = 512
# Fixed unsharp tuning (deterministic; datpipe/TerrainRestoreRecipe.cs mirrors these).
_UNSHARP_RADIUS = 1.5
_UNSHARP_PERCENT = 60
_UNSHARP_THRESHOLD = 2


class RestoreTerrainError(ValueError):
    """A source terrain tile cannot be restored under the recipe."""


def benefits(source_size: tuple[int, int], target: int) -> bool:
    """A source tile benefits from upscaling only when it is smaller than the
    target; a tile already at/above target resolution renders fine as Classic and
    is left alone (upscaling-then-downscaling it would only lose detail)."""
    return max(source_size) < target


def _fit(source_size: tuple[int, int], out_max: int) -> tuple[int, int]:
    sw, sh = source_size
    m = max(sw, sh)
    return max(1, round(sw * out_max / m)), max(1, round(sh * out_max / m))


def _resize_tileable(image: Image.Image, size: tuple[int, int],
                     post_filter: ImageFilter.Filter | None = None) -> Image.Image:
    """Lanczos-resize a tiling texture seamlessly by resampling in wrap space: tile
    the source 3x3, resize the whole block, then crop the centre. This keeps opposite
    edges consistent so adjacent material tiles do not show a seam grid, which a plain
    edge-clamp resize would introduce.

    post_filter (e.g. an UnsharpMask) is applied to the resized 3x3 block *before* the
    centre crop, so the filter's edge sampling reads the wrapped neighbours rather than a
    clamped border -- otherwise a spatial filter run on the cropped tile would reintroduce
    the seam the wrap-resample removed. The one-tile crop margin dwarfs any sane kernel
    radius, so the centre tile sees fully valid neighbour data."""
    mode = image.mode
    src = np.asarray(image)
    tiled = np.tile(src, (3, 3) + (1,) * (src.ndim - 2))
    big = Image.fromarray(tiled, mode).resize(
        (size[0] * 3, size[1] * 3), Image.LANCZOS)
    if post_filter is not None:
        big = big.filter(post_filter)
    left, top = size[0], size[1]
    return big.crop((left, top, left + size[0], top + size[1]))


def restore(image: Image.Image, target: int = DEFAULT_TARGET) -> Image.Image:
    """Return the Restored master for one small source terrain tile, aspect-preserving
    with the max dimension scaled to target. Caller should gate on benefits() first."""
    if target < 1:
        raise RestoreTerrainError("target size must be positive")
    # Terrain ground is opaque; keep RGBA only when the source actually carries alpha.
    mode = "RGBA" if image.mode in ("RGBA", "LA", "PA") else "RGB"
    source = image.convert(mode)
    out_w, out_h = _fit(source.size, target)
    # The unsharp runs in wrapped 3x3 space (inside _resize_tileable) so it cannot
    # reintroduce a tile-edge seam on non-flat tiles.
    return _resize_tileable(source, (out_w, out_h), post_filter=ImageFilter.UnsharpMask(
        radius=_UNSHARP_RADIUS, percent=_UNSHARP_PERCENT, threshold=_UNSHARP_THRESHOLD))
