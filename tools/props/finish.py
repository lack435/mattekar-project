"""The pewter finish: brighten and polish the metal of a fitted prop's baked maps.

Meshy paints metal with a dark grey base colour and a middling roughness. Fully metallic, that reads near black in
the game's rooms (the reviewer's tavern check, batch 01: the mug was a dark silhouette where the hand-built pewter
had been bright). So where a texel is metallic its base colour is lifted toward worn pewter (TARGET, sRGB, by one
factor per prop, capped) and its roughness lowered, both in proportion to how metallic it is; pottery, glass, food
and wood are left as they are.

It rewrites a fitted run's baked/ and baked-lod1/ maps, which both the placed prop (export.py) and the portable item
(tools/items pipeline payload) are made from, so the two stay one look. The maps the fit wrote are kept beside them
(baked-fit/, baked-lod1-fit/) and every run starts from those, so finishing twice gives the same maps. A refit
rewrites baked/; finished.json records what this wrote, so any map in baked/ it did not write (a whole refit, or the
fit's --metallic-surface rewriting metallic alone) replaces the kept copy of that map.
"""
import hashlib
import json
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image

TARGET = 0.70        # worn satin pewter, mean sRGB of the metal
MAX_LIFT = 2.4
POLISH = 0.45        # roughness falls by this fraction on fully metallic texels
METAL = 0.5          # texels at least this metallic measure the prop's metal brightness
LODS = ('baked', 'baked-lod1')


def _grey(path):
    return np.asarray(Image.open(path).convert('L')).astype(np.float64) / 255.0


def lift_factor(base, metallic):
    """The base-colour factor that brings the prop's metal to TARGET (1 when it has no metal or is bright enough)."""
    lum = base.mean(axis=2)
    metal = (metallic >= METAL) & (lum > 0.02)
    if not metal.any():
        return 1.0
    return float(min(MAX_LIFT, max(1.0, TARGET / lum[metal].mean())))


def retail_tone(retail_textures, base, metallic):
    """Per-channel base-colour scale that brings the mean colour of what is not metal to retail's: Meshy painted the
    batch-18 wreckage's timber a pale grey, close to charcoal once darkened, where retail's is a warm olive brown."""
    pixels = []
    for path in retail_textures:
        texture = np.asarray(Image.open(path).convert('RGBA')).astype(np.float64) / 255.0
        pixels.append(texture[..., :3][texture[..., 3] > 0.5])
    plain = metallic < METAL
    if not pixels or not plain.any():
        return np.ones(3)
    return np.clip(np.concatenate(pixels).mean(axis=0) / np.maximum(base[..., :3][plain].mean(axis=0), 1e-3), 0.05, 1.0)


def contrast_maps(base, metallic, contrast):
    """base with what is not metal spread about its own mean colour by contrast (1, unchanged): Meshy paints some
    surfaces soft and low in contrast, and in game they read washed out (the batch-18 wreckage's timber)."""
    if contrast == 1.0:
        return base
    plain = metallic < METAL
    if not plain.any():
        return base
    mean = base[..., :3][plain].mean(axis=0)
    weight = (1.0 - metallic)[..., None]
    rgb = base[..., :3] + weight * (contrast - 1.0) * (base[..., :3] - mean)
    rgb = np.clip(rgb, 0.0, 1.0)
    return np.concatenate([rgb, base[..., 3:]], axis=2) if base.shape[2] == 4 else rgb


def finish_maps(base, metallic, roughness, factor, matte=0.0, tone=1.0):
    """(base, roughness) with the metal lifted by factor and polished, each in proportion to metallic. matte is a
    roughness floor for what is not metal: Meshy paints a glaze's roughness island by island (0.28 on one, 0.66 on
    the next, batch 13's jars), and in game the glossy islands caught the sky as pale flakes along every seam. tone
    scales the base colour of what is not metal, one number or one per channel (retail_tone): Meshy can paint a prop
    far paler, or greyer, than retail (the batch-18 wreckage's timber)."""
    tone = np.asarray(tone, dtype=np.float64)
    scale = (1.0 + metallic * (factor - 1.0))[..., None] * (tone + metallic[..., None] * (1.0 - tone))
    rgb = np.clip(base[..., :3] * scale, 0.0, 1.0)
    out = np.concatenate([rgb, base[..., 3:]], axis=2) if base.shape[2] == 4 else rgb
    polished = np.maximum(roughness * (1.0 - POLISH * metallic), matte * (1.0 - metallic))
    return out, np.clip(polished, 0.08, 1.0)


def _digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def _written(run):
    """{lod/map: sha256} of the maps the last finish wrote."""
    record = Path(run) / 'finished.json'
    return json.loads(record.read_text(encoding='utf-8')) if record.is_file() else {}


def finish_run(run, matte=0.0, tone=1.0, retail_textures=(), contrast=1.0):
    """Finish a fitted run's baked maps in place (from the fit's own, kept in <lod>-fit/); returns the lift factor.
    matte: finish_maps' roughness floor for what is not metal (0, none, unless the prop's manifest sets one); tone:
    its base-colour scale for what is not metal (1, unchanged, unless the manifest sets one), or 'retail' for
    retail_tone against the retail_textures."""
    run = Path(run)
    written = _written(run)
    for lod in LODS:
        # <lod>-fit/ keeps the fit's own maps, map by map. Maps the finish never writes (metallic, normal) are
        # always the fit's. A map it writes is the fit's again only when it no longer matches what the finish last
        # wrote there (a refit replaced it); otherwise the kept original stays the source.
        kept = run / f'{lod}-fit'
        kept.mkdir(exist_ok=True)
        for source in (run / lod).glob('*.png'):
            written_digest = written.get(f'{lod}/{source.name}')
            if written_digest is None or written_digest != _digest(source) or not (kept / source.name).is_file():
                shutil.copyfile(source, kept / source.name)
    detail = run / 'baked-fit'
    detail_base = np.asarray(Image.open(detail / 'base_color.png').convert('RGB')).astype(np.float64) / 255.0
    factor = lift_factor(detail_base, _grey(detail / 'metallic.png'))
    if isinstance(tone, str):
        tone = retail_tone(retail_textures, detail_base, _grey(detail / 'metallic.png'))
    for lod in LODS:
        source, target = run / f'{lod}-fit', run / lod
        image = Image.open(source / 'base_color.png')
        base = np.asarray(image.convert('RGBA' if 'A' in image.mode else 'RGB')).astype(np.float64) / 255.0
        metallic = _grey(source / 'metallic.png')
        roughness = _grey(source / 'roughness.png')
        if metallic.shape != base.shape[:2]:
            raise ValueError(f'{source}: metallic and base colour differ in size')
        new_base, new_roughness = finish_maps(contrast_maps(base, metallic, contrast), metallic, roughness, factor,
                                              matte, tone)
        Image.fromarray((new_base * 255 + 0.5).astype(np.uint8)).save(target / 'base_color.png')
        Image.fromarray((new_roughness * 255 + 0.5).astype(np.uint8)).convert('RGB').save(target / 'roughness.png')
        for name in ('base_color.png', 'roughness.png'):
            written[f'{lod}/{name}'] = _digest(target / name)
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue' / 'Tools'))
    from manifest_io import write_json_atomic  # noqa: PLC0415
    write_json_atomic(run / 'finished.json', written, indent=1, encoding='utf-8')
    return factor
