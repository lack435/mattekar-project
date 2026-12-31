"""Import the posed undead slab corpse static mesh (Setup 0x0200037B, #10567) from its
public promotion payload, reusing the shared creature master M_CreaturePilotPbr with
zero new textures.

Run in Unreal Editor with PIE stopped (no private art-lab checkout required):
  py ue/Tools/import_undead_slab.py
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

import collision_lod  # noqa: E402
import measured_lod_switches  # noqa: E402
import section_preserving_lods  # noqa: E402

importlib.reload(section_preserving_lods)
importlib.reload(measured_lod_switches)
importlib.reload(collision_lod)

SOURCE_DIR = TOOLS.parent / "SourceArt/Mattekar/Rendition/Holtburg/Props"
PAYLOAD_NAME = "undead-slab-meshy.json"
MESH_PATH = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_undead_slab_undead_slab"
MASTER_PATH = "/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr"
# 3-level LOD chain (LOD0 100%, LOD1 42%, LOD2 18%) holding LOD0 out to ~10 m (screen size 0.135)
# for close-up inspection while keeping every switch <= 2 px p95 at 4K.
LOD_LEVELS = ((1.0, 1.0), (0.42, 0.135), (0.18, 0.055))
MIN_LOD0_SWITCH = 0.135


def verified_payload() -> dict:
    payload_path = SOURCE_DIR / PAYLOAD_NAME
    manifest = json.loads((SOURCE_DIR / "provenance.json").read_text(encoding="ascii"))
    entries = [entry for entry in manifest["assets"] if entry.get("file") == PAYLOAD_NAME]
    if not entries:
        raise RuntimeError(f"provenance.json has no entry for {PAYLOAD_NAME}")
    actual = hashlib.sha256(payload_path.read_bytes()).hexdigest()
    expected = entries[0]["sha256"]
    if actual != expected:
        raise RuntimeError(f"{PAYLOAD_NAME} sha256 mismatch: expected {expected}, got {actual}")
    return json.loads(payload_path.read_text(encoding="ascii"))


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing SM_undead_slab_undead_slab")

    master = unreal.load_asset(MASTER_PATH)
    if not master:
        raise RuntimeError("Missing creature master material: " + MASTER_PATH)

    data = verified_payload()
    geom = data["parts"]["undead_slab"]
    vertices = [unreal.Vector(*v) for v in geom["vertices"]]
    colors = [unreal.LinearColor(*v) for v in geom["colors"]]
    uvs = [unreal.Vector2D(*v) for v in geom["uvs"]]
    normals = [unreal.Vector(*v) for v in geom["normals"]]

    if unreal.EditorAssetLibrary.does_asset_exist(MESH_PATH):
        unreal.load_asset(MESH_PATH)
    mesh = unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
        vertices,
        geom["triangles"],
        colors,
        uvs,
        normals,
        master,
        MESH_PATH,
        vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB,
    )
    if not mesh:
        raise RuntimeError("Could not create " + MESH_PATH)

    fractions = section_preserving_lods.build(mesh, LOD_LEVELS, weighted=True, preserve_surfaces=False)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for idx in range(1, mesh.get_num_lods()):
        section_preserving_lods.weigh(editor, mesh, idx, highest=True)
    collision_lod.apply(mesh)
    sizes = list(measured_lod_switches.fit(mesh))
    if len(sizes) >= 2 and sizes[1] > MIN_LOD0_SWITCH:
        sizes[1] = MIN_LOD0_SWITCH
        for idx in range(2, len(sizes)):
            sizes[idx] = min(sizes[idx], sizes[idx - 1] * 0.45)
        editor.set_lod_screen_sizes(mesh, sizes)
        mesh.modify()

    if mesh.get_num_lods() != len(LOD_LEVELS):
        raise RuntimeError(f"Expected {len(LOD_LEVELS)} LODs on {MESH_PATH}, got {mesh.get_num_lods()}")
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError("Could not save " + MESH_PATH)

    tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    print(
        f"UNDEAD_SLAB_IMPORT_OK path={MESH_PATH} tris={tris} "
        f"fracs={[round(f, 3) for f in fractions]} sizes={[round(s, 4) for s in sizes]}"
    )
    return mesh


if __name__ == "__main__":
    build()
