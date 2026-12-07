"""Developer bake. Run in the editor outside PIE: py <project>/Tools/import_obsidian_plains.py"""
from pathlib import Path
import hashlib
import json
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, require_no_play_session
from obsidian_ground_surface import ART
from obsidian_plains_material import compose


def save(asset):
    if not u.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError("Could not save " + asset.get_path_name())


def check(asset):
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
    if errors:
        raise RuntimeError(asset.get_name() + ": " + str(errors))


def bake_terrain_master(path, variants):
    master = u.load_asset(path)
    if not master or not variants:
        raise RuntimeError("Missing terrain master or shader variants for " + path)
    with batch(master) as build:
        compose(master)
    if build.errors:
        raise RuntimeError(str(build.errors))
    check(master)
    for variant_path in variants:
        variant = u.load_asset(variant_path)
        if not variant or variant.get_base_material() != master:
            raise RuntimeError("Missing or mismatched terrain variant: " + variant_path)
        check(variant)
    save(master)
    print("Baked obsidian into", path, "and verified", len(variants), "shader variants")


def canyon_terrain():
    # The canyon overlays its paint on a saved copy of the native terrain graph.
    folder = "/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/Shared"
    if u.EditorAssetLibrary.does_asset_exist(folder + "/M_Terrain"):
        variants = [folder + "/MI_Terrain_" + tier for tier in ("Off", "Low", "High", "Ultra")]
        bake_terrain_master(folder + "/M_Terrain", variants)


def terrain():
    runtime = "/Game/Mattekar/RuntimeContent"
    paths = u.EditorAssetLibrary.list_assets(runtime + "/SurfaceShaderVariants")
    bake_terrain_master(runtime + "/M_AcTerrainSplat", [p for p in paths if "/MI_AcSurfaceTerrain_" in p])
    canyon_terrain()


def main():
    from obsidian_landmarks import landmarks
    require_no_play_session("Bake obsidian terrain")
    manifest = json.loads((ART / "obsidian.provenance.json").read_bytes())
    for name, digest in manifest["sha256"].items():
        path = ART / name
        data = path.read_bytes()
        if path.suffix != ".png":
            data = data.replace(b"\r\n", b"\n")
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError("Obsidian payload checksum mismatch: " + name)
    terrain()
    landmarks()


if __name__ == "__main__":
    main()
