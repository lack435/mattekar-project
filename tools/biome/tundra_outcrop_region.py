"""Developer bake for the native tundra regional streaming audition."""
import argparse
import base64
from concurrent.futures import ProcessPoolExecutor
import io
import os
from pathlib import Path

from PIL import Image

from tools.biome import scenery_footprints_v1 as scenery
from tools.biome.canyon_drainage import Elevations
from tools.biome.production_source_v1 import read_terrain_control
from tools.biome.tundra_outcrop_trial import fit_block
from ue.Tools.manifest_io import write_json_atomic


_OUTCROP_WORKER = {}


def _init_outcrop_worker(assets, fine_masks):
    for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
        os.environ.setdefault(var, "1")
    from types import SimpleNamespace

    _OUTCROP_WORKER["heights"] = Elevations(assets / "terrain_world.bin")
    _OUTCROP_WORKER["control"] = read_terrain_control(assets / "terrain_control.bin")
    _OUTCROP_WORKER["masks"] = SimpleNamespace(fine_masks={128: fine_masks})


def _fit_outcrop_word(word):
    return fit_block(
        _OUTCROP_WORKER["heights"],
        _OUTCROP_WORKER["control"],
        _OUTCROP_WORKER["masks"],
        word,
    )


def fitted_features_for_words(assets, words, workers=None):
    words = sorted(words)
    if not words:
        return []
    masks = scenery.read(assets / scenery.ARTIFACT_NAME, required_targets=tuple(words))
    max_workers = workers if workers is not None else min(os.cpu_count() or 1, 12)
    if max_workers > 1 and len(words) > 4:
        for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
            os.environ.setdefault(var, "1")
        fine_masks = {word: masks.fine_masks[128][word] for word in words}
        with ProcessPoolExecutor(
            max_workers=max_workers,
            initializer=_init_outcrop_worker,
            initargs=(assets, fine_masks),
        ) as pool:
            return [feature for feature in pool.map(_fit_outcrop_word, words, chunksize=8) if feature]
    heights = Elevations(assets / "terrain_world.bin")
    control = read_terrain_control(assets / "terrain_control.bin")
    return [feature for word in words if (feature := fit_block(heights, control, masks, word))]


def fitted_features(assets, first, last):
    x0, y0 = divmod(first, 256)
    x1, y1 = divmod(last, 256)
    if not (0 <= x0 <= x1 <= 254 and 0 <= y0 <= y1 <= 254):
        raise ValueError("Expected southwest and northeast landblock words")
    words = [x*256+y for x in range(x0, x1+1) for y in range(y0, y1+1)]
    yield from fitted_features_for_words(assets, words, workers=1)


def bake(assets, first, last):
    x0, y0 = divmod(first, 256)
    x1, y1 = divmod(last, 256)
    features = []
    atlas = Image.new("L", ((x1-x0+1)*128, (y1-y0+1)*128))
    for feature in fitted_features(assets, first, last):
        ground = feature.pop("ground")
        tile = Image.open(io.BytesIO(base64.b64decode(ground["png"]))).convert("L")
        if tile.size != (128, 128):
            raise ValueError("Unexpected tundra contact resolution")
        x, y = divmod(feature["landblock"], 256)
        atlas.paste(tile, ((x-x0)*128, (y-y0)*128))
        feature["ground_origin_cm"] = ground["origin_scale_cm"][:2]
        features.append(feature)
    stream = io.BytesIO()
    atlas.convert("RGB").save(stream, format="PNG")
    return dict(bounds=[first, last], features=features,
                atlas_png=base64.b64encode(stream.getvalue()).decode("ascii"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("southwest", type=lambda s: int(s, 16))
    parser.add_argument("northeast", type=lambda s: int(s, 16))
    parser.add_argument("output", type=Path)
    parser.add_argument("--assets", type=Path, default=Path("ue/Content/AcAssets"))
    args = parser.parse_args()
    region = bake(args.assets, args.southwest, args.northeast)
    write_json_atomic(args.output, region, encoding="ascii")
    print(f"{len(region['features'])} fitted outcrops, {args.output.stat().st_size} bytes")
