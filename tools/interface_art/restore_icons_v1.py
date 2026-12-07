"""Developer reference for the Restored icon recipe (EPX/Scale2x pixel-art).

Players run datpipe export-runtime-restored-textures, the C# port in
datpipe/RestoredTextureRecipes.cs. This Python implementation stays for comparisons;
it does not provision providers or require an editor import.

Reproducible restoration of retail 0x06 icon textures using EPX (Scale2x), the
classic sprite-doubling algorithm, applied until the icon reaches its target
size, then aspect-fit down with Lanczos:

  1. EPX/Scale2x doubles the RGBA image, keeping hard edges and the thin dark
     outlines crisp (each output pixel copies a neighbour only across a genuine
     edge, so flat fills and gradients stay put and outlines never fragment);
  2. repeat until the max dimension reaches the target;
  3. aspect-preserving Lanczos fit to the exact target (a no-op for the common
     power-of-two case; it also resolves the retail dither back toward the
     intended smooth shading when it has to downscale).

This replaces the earlier learned Real-ESRGAN pass, which melted fine detail and
shattered the thin black outlines that define AC icon silhouettes (and, on spell
icons, left a bright alpha-edge halo). EPX is deterministic, dependency-free
(pure NumPy -- no torch, no model weights), and needs no model-provenance ADR
amendment. The output is still generated locally from the user's DAT-exported
pixels.

Item chrome (item-type underlays, effect gradients, player icon) is excluded and
left Classic: the underlays/backgrounds are flat gradients that gain nothing from
sprite doubling, and the effect gradients are consumed for their COLOUR by the
runtime rim material (M_ItemEffectRim), not shown as full tiles.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

# The output manifest is checkpointed pipeline state, so it is published atomically through
# the shared ue/Tools helper (a killed generate must not leave a truncated manifest). The
# helper lives under ue/Tools and is deliberately free of `import unreal`.
_UE_TOOLS = str(Path(__file__).resolve().parents[2] / "ue" / "Tools")
sys.path.insert(0, _UE_TOOLS)
try:
    import manifest_io
finally:
    sys.path.remove(_UE_TOOLS)


RECIPE_ID = "restored-icon-epx-scale2x-v1"
RECIPE_REVISION = 2  # rev 2: premultiplied-alpha Lanczos fit (halo-safe); rev 1 was EPX
DEFAULT_TARGET = 256
MANIFEST_SCHEMA = "mattekar.interface-art.restored-icons.v1"
_MAX_DOUBLINGS = 5  # 32 -> 1024 ceiling; guards against a runaway loop


class RestoreIconError(ValueError):
    """A source icon cannot be restored under the recipe."""


def _scale2x(a: np.ndarray) -> np.ndarray:
    """EPX / Scale2x: double an RGBA image, preserving hard edges and outlines.

    For each pixel E with 4-neighbours B (up), H (down), D (left), F (right), the
    2x2 output copies a neighbour into a corner only when that corner sits across a
    real edge (the diagonal pair agrees and the perpendicular pair differs);
    otherwise it repeats E. Flat regions and smooth gradients therefore just double,
    while thin outlines stay crisp and continuous."""
    h, w, c = a.shape

    def eq(x: np.ndarray, y: np.ndarray) -> np.ndarray:
        return np.all(x == y, axis=-1)

    B = np.roll(a, 1, 0); B[0] = a[0]
    H = np.roll(a, -1, 0); H[-1] = a[-1]
    D = np.roll(a, 1, 1); D[:, 0] = a[:, 0]
    F = np.roll(a, -1, 1); F[:, -1] = a[:, -1]
    E = a
    cond = (~eq(B, H)) & (~eq(D, F))
    e0 = np.where((eq(D, B) & cond)[..., None], D, E)
    e1 = np.where((eq(B, F) & cond)[..., None], F, E)
    e2 = np.where((eq(D, H) & cond)[..., None], D, E)
    e3 = np.where((eq(H, F) & cond)[..., None], F, E)
    out = np.zeros((h * 2, w * 2, c), a.dtype)
    out[0::2, 0::2] = e0; out[0::2, 1::2] = e1
    out[1::2, 0::2] = e2; out[1::2, 1::2] = e3
    return out


def benefits(source_size: tuple[int, int], target: int) -> bool:
    """A source icon benefits from upscaling only when it is smaller than the
    target; an icon already at/above target resolution renders fine as Classic and
    is left alone (upscaling-then-downscaling it would only lose detail)."""
    return max(source_size) < target


def _fit(source_size: tuple[int, int], out_max: int) -> tuple[int, int]:
    sw, sh = source_size
    m = max(sw, sh)
    return max(1, round(sw * out_max / m)), max(1, round(sh * out_max / m))


def _resize_rgba_premult(image: Image.Image, size: tuple[int, int]) -> Image.Image:
    """Lanczos-resize RGBA with premultiplied alpha, so the RGB of fully transparent
    pixels (retail item art keys its contour to transparent WHITE) cannot bleed into
    partially transparent edge pixels and recreate a bright halo. RGB and alpha are
    resampled in premultiplied space, then un-premultiplied back to straight alpha."""
    arr = np.asarray(image.convert("RGBA")).astype(np.float32)
    alpha = arr[:, :, 3:4] / 255.0
    premult = arr[:, :, :3] * alpha
    prgb = Image.fromarray(np.clip(premult, 0, 255).astype(np.uint8), "RGB").resize(
        size, Image.LANCZOS)
    aimg = Image.fromarray(arr[:, :, 3].astype(np.uint8), "L").resize(size, Image.LANCZOS)
    pr = np.asarray(prgb).astype(np.float32)
    ar = np.asarray(aimg).astype(np.float32) / 255.0
    safe = np.clip(ar, 1e-4, 1.0)[..., None]
    rgb = np.where(ar[..., None] > 1e-4, pr / safe, 0.0)
    out = np.dstack([np.clip(rgb, 0, 255), ar * 255.0]).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def restore(image: Image.Image, target: int = DEFAULT_TARGET) -> Image.Image:
    """Return the Restored master for one small source icon, aspect-preserving with
    the max dimension scaled to target. Caller should gate on benefits() first."""
    if target < 1:
        raise RestoreIconError("target size must be positive")
    arr = np.asarray(image.convert("RGBA")).astype(np.uint8)
    doublings = 0
    while max(arr.shape[1], arr.shape[0]) < target and doublings < _MAX_DOUBLINGS:
        arr = _scale2x(arr)
        doublings += 1
    doubled = Image.fromarray(arr, "RGBA")
    out_w, out_h = _fit(doubled.size, target)
    if (out_w, out_h) == doubled.size:
        # EPX preserves the source's own alpha edges exactly -- no resample, no halo.
        return doubled
    return _resize_rgba_premult(doubled, (out_w, out_h))


def authoring_hash(source_sha256: bytes, target: int) -> bytes:
    """Reproducible identity for one restored master (recipe bound, no model)."""
    parts = "\0".join((
        RECIPE_ID, str(RECIPE_REVISION), str(target), "epx-scale2x",
        source_sha256.hex()))
    return hashlib.sha256(parts.encode("ascii")).digest()


@dataclass(frozen=True)
class GenerateSummary:
    manifest_path: Path
    icon_count: int
    target: int


def generate(source_manifest: Path, output_root: Path,
             target: int = DEFAULT_TARGET) -> GenerateSummary:
    """Restore every icon named by a datpipe spell/item-icon manifest."""
    try:
        manifest = json.loads(source_manifest.read_bytes())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise RestoreIconError(f"cannot read source manifest: {source_manifest}") from exc
    icons = manifest.get("icons") if isinstance(manifest, dict) else None
    if not isinstance(icons, dict) or not icons:
        raise RestoreIconError("source manifest has no icons object")

    source_dir = source_manifest.parent
    textures_root = output_root / "textures"
    textures_root.mkdir(parents=True, exist_ok=True)

    # Item icons composite base art + underlay (item-type background) + effect gradient
    # (the magical/elemental status). The underlay/effect/player DIDs are flat gradient
    # chrome: sprite doubling gains nothing on flat fills, and the effect gradients are
    # consumed for their COLOUR by the runtime rim material, not shown as full tiles. So
    # they are excluded from restoration and stay Classic. datpipe marks them.
    chrome: set[str] = set()
    for key in ("item_type_backgrounds", "ui_effect_icons"):
        values = manifest.get(key)
        if isinstance(values, dict):
            chrome |= {v.upper() for v in values.values() if isinstance(v, str)}
    player = manifest.get("player_icon")
    if isinstance(player, str):
        chrome.add(player.upper())

    rows = []
    skipped = 0
    for did in sorted(icons):
        relative = icons[did]
        if not isinstance(relative, str):
            raise RestoreIconError(f"icon path is not a string: {did}")
        if did.upper() in chrome:
            skipped += 1
            continue
        source_png = source_dir / relative
        try:
            source_bytes = source_png.read_bytes()
        except OSError as exc:
            raise RestoreIconError(f"source icon is unavailable: {source_png}") from exc
        source_sha = hashlib.sha256(source_bytes).digest()
        with Image.open(source_png) as image:
            # Only restore icons that benefit (source smaller than target). Larger icons
            # already render fine as Classic and are left to the Classic provider.
            if not benefits(image.size, target):
                skipped += 1
                continue
            master = restore(image, target)
        stem = did[2:].upper() if did.lower().startswith("0x") else did.upper()
        out_png = textures_root / f"{stem}.png"
        master.save(out_png, "PNG")
        out_bytes = out_png.read_bytes()
        rows.append({
            "did": f"0x{stem}",
            "source_png": relative,
            "source_sha256": source_sha.hex(),
            "master_png": f"textures/{stem}.png",
            "master_sha256": hashlib.sha256(out_bytes).hexdigest(),
            "authoring_sha256": authoring_hash(source_sha, target).hex(),
        })

    out_manifest = {
        "schema": MANIFEST_SCHEMA,
        "recipe_id": RECIPE_ID,
        "recipe_revision": RECIPE_REVISION,
        "target": target,
        "tuning": {
            "method": "epx-scale2x",
            "resample": "lanczos-fit",
        },
        "source_manifest": manifest.get("source"),
        "icon_count": len(rows),
        "skipped_already_large": skipped,
        "icons": rows,
    }
    manifest_path = output_root / "restored_icons_manifest.json"
    manifest_io.write_json_atomic(
        str(manifest_path), out_manifest, indent=2, sort_keys=True,
        trailing_newline=True, encoding="ascii")
    return GenerateSummary(manifest_path, len(rows), target)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-manifest", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--target", type=int, default=DEFAULT_TARGET)
    args = parser.parse_args()
    summary = generate(args.source_manifest, args.output, args.target)
    print(f"restored {summary.icon_count} icons at {summary.target}px "
          f"-> {summary.manifest_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
