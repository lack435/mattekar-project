"""Import the posed lying undead corpse static meshes (Setups 0x0200037B/88B, 37C/88C,
37A/88A, 379/889; #10567) from their public promotion payloads, plus the shared corpse-only
base-colour and normal overrides used by all 4 poses on M_CreaturePilotPbr (keeping the
living undead creature's textures untouched).

Run in Unreal Editor with PIE stopped (no private art-lab checkout required):
  py ue/Tools/import_undead_slab.py
"""
import hashlib
import importlib
import json
from pathlib import Path
import struct
import sys

import unreal

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import collision_lod  # noqa: E402
import lod_audit_dump  # noqa: E402
import manifest_io  # noqa: E402
import measured_lod_switches  # noqa: E402
import section_preserving_lods  # noqa: E402

importlib.reload(section_preserving_lods)
importlib.reload(measured_lod_switches)
importlib.reload(collision_lod)
importlib.reload(lod_audit_dump)

SOURCE_DIR = TOOLS.parent / "SourceArt/Mattekar/Rendition/Holtburg/Props"
DEST_ROOT = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props"
MASTER_PATH = "/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr"
# 3-level LOD chain (LOD0 100%, LOD1 42%, LOD2 18%) holding LOD0 out to ~10 m (screen size 0.135)
# for close-up inspection while keeping every switch <= 2 px p95 at 4K.
LOD_LEVELS = ((1.0, 1.0), (0.42, 0.135), (0.18, 0.055))
MIN_LOD0_SWITCH = 0.135

CORPSE_TEXTURES = (
    ("undead-corpse-base-color.png", "T_undead_corpse_BaseColor", True, unreal.TextureCompressionSettings.TC_DEFAULT),
    ("undead-corpse-normal.png", "T_undead_corpse_Normal", False, unreal.TextureCompressionSettings.TC_BC7),
)

CORPSE_ASSETS = (
    ("undead-slab-meshy.json", "undead_slab", f"{DEST_ROOT}/SM_undead_slab_undead_slab"),
    ("undead-prone-2-meshy.json", "undead_prone_2", f"{DEST_ROOT}/SM_undead_prone_2_undead_prone_2"),
    ("undead-supine-1-meshy.json", "undead_supine_1", f"{DEST_ROOT}/SM_undead_supine_1_undead_supine_1"),
    ("undead-supine-2-meshy.json", "undead_supine_2", f"{DEST_ROOT}/SM_undead_supine_2_undead_supine_2"),
)


def import_corpse_textures(manifest: dict):
    """Import corpse-only base-color (sRGB) and OpenGL tangent-space normal (LinearColor BC7)
    maps shared by all 4 lying undead corpse poses while keeping the living undead untouched."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    textures_manifest = manifest.get("textures", {})
    imported = []
    for filename, asset_name, is_srgb, compression in CORPSE_TEXTURES:
        src = SOURCE_DIR / filename
        if not src.exists():
            raise RuntimeError(f"Missing corpse texture source: {src}")
        expected = textures_manifest.get(filename)
        if not expected:
            raise RuntimeError(f"provenance.json has no textures entry for {filename}")
        actual = hashlib.sha256(src.read_bytes()).hexdigest()
        if actual != expected:
            raise RuntimeError(f"{filename} sha256 mismatch: expected {expected}, got {actual}")
        task = unreal.AssetImportTask()
        task.filename = str(src)
        task.destination_path = DEST_ROOT
        task.destination_name = asset_name
        task.replace_existing = True
        task.automated = True
        task.factory = unreal.TextureFactory()
        tools.import_asset_tasks([task])
        asset_path = f"{DEST_ROOT}/{asset_name}"
        tex = unreal.load_asset(asset_path)
        if not tex:
            raise RuntimeError("Could not import " + asset_path)
        tex.set_editor_property("srgb", is_srgb)
        tex.set_editor_property("compression_settings", compression)
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        tex.set_editor_property("never_stream", False)
        if not unreal.EditorAssetLibrary.save_loaded_asset(tex):
            raise RuntimeError("Could not save " + asset_path)
        w = int(tex.blueprint_get_size_x())
        h = int(tex.blueprint_get_size_y())
        bpp = 1.0 if compression == unreal.TextureCompressionSettings.TC_BC7 else 0.5
        vram_mib = (w * h * bpp * (4.0 / 3.0)) / (1024.0 * 1024.0)
        uasset = TOOLS.parent / "Content/Mattekar/Rendition/Holtburg/Fixtures/Props" / f"{asset_name}.uasset"
        disk_mib = (uasset.stat().st_size / (1024.0 * 1024.0)) if uasset.exists() else 0.0
        print(
            f"UNDEAD_CORPSE_TEX_OK path={asset_path} size={w}x{h} srgb={is_srgb} "
            f"comp={compression.name} vram_mib={vram_mib:.2f} uasset_mib={disk_mib:.2f}"
        )
        imported.append(tex)
    return imported


def verified_payload(payload_name: str, manifest: dict) -> dict:
    payload_path = SOURCE_DIR / payload_name
    entries = [entry for entry in manifest["assets"] if entry.get("file") == payload_name]
    if not entries:
        raise RuntimeError(f"provenance.json has no entry for {payload_name}")
    actual = hashlib.sha256(payload_path.read_bytes()).hexdigest()
    expected = entries[0]["sha256"]
    if actual != expected:
        raise RuntimeError(f"{payload_name} sha256 mismatch: expected {expected}, got {actual}")
    return json.loads(payload_path.read_text(encoding="ascii"))


def import_one(payload_name: str, part_name: str, mesh_path: str, master, manifest: dict):
    data = verified_payload(payload_name, manifest)
    geom = data["parts"][part_name]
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
        master,
        mesh_path,
        vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB,
    )
    if not mesh:
        raise RuntimeError("Could not create " + mesh_path)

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
        raise RuntimeError(f"Expected {len(LOD_LEVELS)} LODs on {mesh_path}, got {mesh.get_num_lods()}")
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError("Could not save " + mesh_path)

    tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    radius = float(mesh.get_bounds().sphere_radius)
    print(
        f"UNDEAD_CORPSE_IMPORT_OK path={mesh_path} radius_cm={radius:.2f} tris={tris} "
        f"fracs={[round(f, 3) for f in fractions]} sizes={[round(s, 4) for s in sizes]}"
    )
    return mesh


def dump_audit(meshes: list, out_dir: Path):
    out_dir.mkdir(parents=True, exist_ok=True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    materials_cache = {}
    entries = []
    for idx, mesh in enumerate(meshes):
        entry = lod_audit_dump.describe(mesh, editor, materials_cache)
        entry["triangles_file"] = f"{idx}.bin"
        entry["attrs_file"] = f"{idx}.attrs.bin"
        with open(out_dir / f"{idx}.bin", "wb") as handle, open(out_dir / f"{idx}.attrs.bin", "wb") as attrs_handle:
            for level in range(entry["lods"]):
                corners, uv_corners, normal_corners = lod_audit_dump.read_level(mesh, level)
                tri_count = len(corners) // 9
                handle.write(struct.pack("<I", tri_count))
                corners.tofile(handle)
                flags = (1 if uv_corners is not None else 0) | (2 if normal_corners is not None else 0)
                attrs_handle.write(struct.pack("<IB", tri_count, flags))
                if uv_corners is not None:
                    uv_corners.tofile(attrs_handle)
                if normal_corners is not None:
                    normal_corners.tofile(attrs_handle)
        entries.append(entry)
    manifest = {"schema": "lod-audit-dump-2", "meshes": entries}
    manifest_io.write_json_atomic(out_dir / "manifest.json", manifest, indent=2, encoding="ascii")
    print(f"UNDEAD_CORPSE_AUDIT_DUMP {out_dir} meshes={len(entries)}")


def build(only: set[str] | None = None, audit_dir: Path | None = None, import_textures: bool = True):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing undead corpse meshes")

    manifest = json.loads((SOURCE_DIR / "provenance.json").read_text(encoding="ascii"))
    if import_textures:
        import_corpse_textures(manifest)

    master = unreal.load_asset(MASTER_PATH)
    if not master:
        raise RuntimeError("Missing creature master material: " + MASTER_PATH)

    meshes = []
    for payload_name, part_name, mesh_path in CORPSE_ASSETS:
        if only and part_name not in only:
            continue
        meshes.append(import_one(payload_name, part_name, mesh_path, master, manifest))
    if audit_dir:
        dump_audit(meshes, audit_dir)
    return meshes


if __name__ == "__main__":
    only_arg = None
    audit_arg = None
    argv = sys.argv[1:]
    for i, tok in enumerate(argv):
        if tok == "--only" and i + 1 < len(argv):
            only_arg = set(argv[i + 1].split(","))
        elif tok == "--dump-audit" and i + 1 < len(argv):
            audit_arg = Path(argv[i + 1])
    build(only=only_arg, audit_dir=audit_arg)
