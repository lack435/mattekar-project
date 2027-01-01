"""Import the broken Empyrean table static meshes (Setup 0x0200094E, #8403) from the
public promotion payload:
  - SM_empyrean_table_broken_skin -> reuses the accepted intact M_baked_empyrean_table verbatim
  - SM_empyrean_table_broken_core -> builds weather-gated M_baked_empyrean_table_broken_core
    with calibrated 512x512 fractured limestone maps + SurfaceTiers
  - Builds 4-level LOD chains fitted to <= 2 px p95 at 4K via measured_lod_switches.fit.

Run in Unreal Editor with PIE stopped (no private art-lab checkout required):
  py ue/Tools/import_empyrean_table_broken.py
"""
import hashlib
import importlib
import json
from pathlib import Path
import sys

import unreal

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import authored_prop_materials  # noqa: E402
import authored_surface_tiers  # noqa: E402
import collision_lod  # noqa: E402
import measured_lod_switches  # noqa: E402
import section_preserving_lods  # noqa: E402

importlib.reload(authored_prop_materials)
importlib.reload(authored_surface_tiers)
importlib.reload(section_preserving_lods)
importlib.reload(measured_lod_switches)
importlib.reload(collision_lod)

SOURCE_DIR = TOOLS.parent / "SourceArt/Mattekar/Rendition/Holtburg/Props"
PAYLOAD_NAME = "empyrean-table-broken-meshy.json"
PROPS_ROOT = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/"
INTACT_SKIN_MAT = PROPS_ROOT + "M_baked_empyrean_table"
CORE_PART = "empyrean_table_broken_core"
CORE_MAT = PROPS_ROOT + "M_baked_" + CORE_PART
MESH_SKIN = PROPS_ROOT + "SM_empyrean_table_broken_skin"
MESH_CORE = PROPS_ROOT + "SM_empyrean_table_broken_core"

# 4-level LOD chain matching the intact Batch 25 props, fitted to <= 2 px p95 at 4K.
LOD_LEVELS_SKIN = ((1.0, 1.0), (0.45, 0.24), (0.20, 0.10), (0.09, 0.04))
LOD_LEVELS_CORE = ((1.0, 1.0), (0.50, 0.24), (0.25, 0.10), (0.12, 0.04))
CORE_MAPS = (f"{CORE_PART}-base.png", f"{CORE_PART}-normal.png", f"{CORE_PART}-mr.png")


def _verify_sha256(path: Path, expected: str) -> None:
    if not path.is_file():
        raise RuntimeError(f"Missing source file: {path}")
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != expected:
        raise RuntimeError(f"{path.name} sha256 mismatch: expected {expected}, got {actual}")


def verified_payload() -> dict:
    payload_path = SOURCE_DIR / PAYLOAD_NAME
    manifest = json.loads((SOURCE_DIR / "provenance.json").read_text(encoding="ascii"))
    entries = [entry for entry in manifest["assets"] if entry.get("file") == PAYLOAD_NAME]
    if not entries:
        raise RuntimeError(f"provenance.json has no entry for {PAYLOAD_NAME}")
    _verify_sha256(payload_path, entries[0]["sha256"])

    files_map = manifest.get("files", {})
    for name in (PAYLOAD_NAME, *CORE_MAPS):
        expected = files_map.get(name)
        if not expected:
            raise RuntimeError(f"provenance.json files map has no hash for {name}")
        _verify_sha256(SOURCE_DIR / name, expected)

    return json.loads(payload_path.read_text(encoding="ascii"))


def _import_part(geom: dict, material, mesh_path: str, lod_levels: tuple) -> tuple:
    vertices = [unreal.Vector(*v) for v in geom["vertices"]]
    colors = [unreal.LinearColor(*v) for v in geom["colors"]]
    uvs = [unreal.Vector2D(*v) for v in geom["uvs"]]
    normals = [unreal.Vector(*v) for v in geom["normals"]]

    if unreal.EditorAssetLibrary.does_asset_exist(mesh_path):
        unreal.load_asset(mesh_path)
    mesh = unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
        vertices,
        geom["triangles"],
        colors,
        uvs,
        normals,
        material,
        mesh_path,
        vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB,
    )
    if not mesh:
        raise RuntimeError("Could not create " + mesh_path)

    fractions = section_preserving_lods.build(mesh, lod_levels, weighted=True, preserve_surfaces=False)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for idx in range(1, mesh.get_num_lods()):
        section_preserving_lods.weigh(editor, mesh, idx, highest=True)
    collision_lod.apply(mesh)
    sizes = list(measured_lod_switches.fit(mesh))
    if mesh.get_num_lods() != len(lod_levels):
        raise RuntimeError(f"Expected {len(lod_levels)} LODs on {mesh_path}, got {mesh.get_num_lods()}")
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError("Could not save " + mesh_path)

    tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    return mesh, tris, [round(f, 3) for f in fractions], [round(s, 4) for s in sizes]


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing broken Empyrean table assets")

    skin_mat = unreal.load_asset(INTACT_SKIN_MAT)
    if not skin_mat:
        raise RuntimeError("Missing accepted intact material: " + INTACT_SKIN_MAT)

    # Preflight payload and all core texture map hashes before modifying any Unreal asset.
    data = verified_payload()

    core_mat = authored_prop_materials.material("baked", CORE_PART, SOURCE_DIR, {})
    if not unreal.EditorAssetLibrary.save_loaded_asset(core_mat):
        raise RuntimeError("Could not save fracture core material: " + CORE_MAT)
    authored_surface_tiers.refresh_saved([CORE_MAT])

    _, skin_tris, skin_fracs, skin_sizes = _import_part(
        data["parts"]["skin"], skin_mat, MESH_SKIN, LOD_LEVELS_SKIN
    )
    _, core_tris, core_fracs, core_sizes = _import_part(
        data["parts"]["core"], core_mat, MESH_CORE, LOD_LEVELS_CORE
    )
    totals = [a + b for a, b in zip(skin_tris, core_tris)]
    print(
        f"EMPYREAN_TABLE_BROKEN_IMPORT_OK draw_calls=2 "
        f"skin_tris={skin_tris} core_tris={core_tris} total_tris={totals} "
        f"skin_sizes={skin_sizes} core_sizes={core_sizes}"
    )


if __name__ == "__main__":
    build()
