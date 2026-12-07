"""ADR 0027 P3-B deterministic restoration for representative additive particles.

Developer reference only. Players run the C# port in datpipe/RestoredTextureRecipes.cs
through export-runtime-restored-textures; no Pillow or editor import is required.

The three selected particle textures are used by ordinary human animation hooks.
They remain the same additive sprites: this recipe only reconstructs their small
DAT-exported masters at 256x256 in linear light. Lanczos preserves the authored
shape while a bounded per-channel normalization preserves normalized integrated
linear light (the sprite's brightness/chroma contract).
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

from tools.effects.particle_identity import PARTICLES

_UE_TOOLS = str(Path(__file__).resolve().parents[2] / "ue" / "Tools")
sys.path.insert(0, _UE_TOOLS)
try:
    import manifest_io
finally:
    sys.path.remove(_UE_TOOLS)


RECIPE_ID = "restored-effects-linear-lanczos-v1"
RECIPE_REVISION = 1
MANIFEST_SCHEMA = "mattekar.effects.restored-particle-sources.v1"
DEFAULT_TARGET = 256

class RestoreParticleError(ValueError):
    """A representative particle source violates the P3-B restoration contract."""


def _srgb_to_linear(value: np.ndarray) -> np.ndarray:
    value = value.astype(np.float64) / 255.0
    return np.where(value <= 0.04045, value / 12.92,
                    ((value + 0.055) / 1.055) ** 2.4)


def _linear_to_srgb(value: np.ndarray) -> np.ndarray:
    value = np.clip(value, 0.0, 1.0)
    encoded = np.where(value <= 0.0031308, value * 12.92,
                       1.055 * np.power(value, 1.0 / 2.4) - 0.055)
    return np.rint(encoded * 255.0).astype(np.uint8)


def _normalize_mean(channel: np.ndarray, target_mean: float) -> np.ndarray:
    """Scale with clipping while preserving the requested mean by bisection."""
    if target_mean <= 0.0 or float(channel.max()) <= 0.0:
        return np.zeros_like(channel)
    low, high = 0.0, max(1.0, target_mean / max(float(channel.mean()), 1e-12))
    while float(np.clip(channel * high, 0.0, 1.0).mean()) < target_mean:
        high *= 2.0
        if high > 1.0e8:
            raise RestoreParticleError("cannot preserve particle linear-light energy")
    for _ in range(64):
        mid = (low + high) * 0.5
        if float(np.clip(channel * mid, 0.0, 1.0).mean()) < target_mean:
            low = mid
        else:
            high = mid
    return np.clip(channel * high, 0.0, 1.0)


def restore(image: Image.Image, target: int = DEFAULT_TARGET) -> Image.Image:
    if target < 1:
        raise RestoreParticleError("target size must be positive")
    source = np.asarray(image.convert("RGBA"), dtype=np.uint8)
    linear = _srgb_to_linear(source[:, :, :3])
    restored = np.empty((target, target, 3), dtype=np.float64)
    for channel in range(3):
        resized = np.asarray(Image.fromarray(
            linear[:, :, channel].astype(np.float32), mode="F").resize(
                (target, target), Image.Resampling.LANCZOS), dtype=np.float64)
        restored[:, :, channel] = _normalize_mean(
            np.clip(resized, 0.0, 1.0), float(linear[:, :, channel].mean()))
    alpha = np.asarray(Image.fromarray(source[:, :, 3], mode="L").resize(
        (target, target), Image.Resampling.LANCZOS), dtype=np.uint8)
    return Image.fromarray(np.dstack((_linear_to_srgb(restored), alpha)), mode="RGBA")


def linear_means(image: Image.Image) -> tuple[float, float, float]:
    rgb = np.asarray(image.convert("RGB"), dtype=np.uint8)
    return tuple(float(v) for v in _srgb_to_linear(rgb).mean(axis=(0, 1)))


def authoring_hash(source_sha256: bytes, gfx_did: int, texture_did: int,
                   target: int) -> bytes:
    preimage = "\0".join((RECIPE_ID, str(RECIPE_REVISION), str(target),
                           f"{gfx_did:08x}", f"{texture_did:08x}",
                           "linear-lanczos-energy-preserving", source_sha256.hex()))
    return hashlib.sha256(preimage.encode("ascii")).digest()


def source_texture_path(texture_root: Path, texture_did: int) -> Path:
    """Resolve the filename variants emitted by the existing DAT texture export."""
    stem = f"{texture_did:08X}"
    candidates = (
        texture_root / f"{stem}.png",
        texture_root / f"{stem}_clip.png",
        texture_root / f"{stem}.jpg",
    )
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    raise RestoreParticleError(
        "particle texture is unavailable (tried " +
        ", ".join(path.name for path in candidates) + ")")


@dataclass(frozen=True)
class GenerateSummary:
    manifest_path: Path
    particle_count: int
    target: int


def generate(particle_manifest: Path, texture_root: Path, output_root: Path,
             target: int = DEFAULT_TARGET) -> GenerateSummary:
    try:
        runtime = json.loads(particle_manifest.read_bytes())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise RestoreParticleError(f"cannot read particle manifest: {particle_manifest}") from exc
    meshes = runtime.get("meshes") if isinstance(runtime, dict) else None
    if not isinstance(meshes, dict):
        raise RestoreParticleError("particle manifest has no meshes object")

    output_root.mkdir(parents=True, exist_ok=True)
    texture_output = output_root / "textures"
    texture_output.mkdir(parents=True, exist_ok=True)
    rows = []
    for gfx_did, texture_did in PARTICLES:
        gfx_key = f"0x{gfx_did:08X}"
        row = meshes.get(gfx_key)
        classic_path = row.get("tex") if isinstance(row, dict) else None
        expected_suffix = f"/{texture_did:08X}.{texture_did:08X}"
        if (not isinstance(row, dict) or row.get("additive") is not True or
                not isinstance(classic_path, str) or not classic_path.endswith(expected_suffix)):
            raise RestoreParticleError(
                f"particle identity/blend mismatch for {gfx_key}: expected additive {expected_suffix}")
        source_path = source_texture_path(texture_root, texture_did)
        try:
            source_bytes = source_path.read_bytes()
        except OSError as exc:
            raise RestoreParticleError(
                f"particle texture is unavailable: {source_path}") from exc
        source_sha = hashlib.sha256(source_bytes).digest()
        with Image.open(source_path) as source_image:
            source_size = source_image.size
            source_means = linear_means(source_image)
            master = restore(source_image, target)
        master_path = texture_output / f"{texture_did:08X}.png"
        master.save(master_path, "PNG")
        master_means = linear_means(master)
        errors = [abs(a - b) for a, b in zip(source_means, master_means)]
        rows.append({
            "gfx_did": gfx_key,
            "texture_did": f"0x{texture_did:08X}",
            "classic_path": classic_path,
            "additive": True,
            "source_file": str(source_path.name),
            "source_size": list(source_size),
            "source_sha256": source_sha.hex(),
            "master_png": f"textures/{texture_did:08X}.png",
            "master_sha256": hashlib.sha256(master_path.read_bytes()).hexdigest(),
            "authoring_sha256": authoring_hash(
                source_sha, gfx_did, texture_did, target).hex(),
            "linear_mean_source": list(source_means),
            "linear_mean_master": list(master_means),
            "linear_mean_max_abs_error": max(errors),
        })

    manifest = {
        "schema": MANIFEST_SCHEMA,
        "recipe_id": RECIPE_ID,
        "recipe_revision": RECIPE_REVISION,
        "target": target,
        "medium": {
            "blend": "additive",
            "resample": "linear-light-lanczos",
            "invariant": "per-channel-normalized-integrated-linear-light",
        },
        "particle_count": len(rows),
        "particles": rows,
    }
    out = output_root / "restored_particle_sources_manifest.json"
    manifest_io.write_json_atomic(str(out), manifest, indent=2, sort_keys=True,
                                  trailing_newline=True, encoding="ascii")
    return GenerateSummary(out, len(rows), target)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--particle-manifest", type=Path, required=True)
    parser.add_argument("--texture-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--target", type=int, default=DEFAULT_TARGET)
    args = parser.parse_args()
    summary = generate(args.particle_manifest, args.texture_root, args.output, args.target)
    print(f"restored {summary.particle_count} particle source(s) at {summary.target}px -> "
          f"{summary.manifest_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
