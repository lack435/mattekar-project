"""Build the four single-sheet hillside outcrop meshes (#9829).

Builds SM_TerrainOutcropPrimary, SM_TerrainOutcropFlankA, SM_TerrainOutcropFlankB,
and SM_TerrainOutcropStep from tools/biome/hillside_outcrop_mesh_v1.py via
AcHoltburgPreviewLibrary.create_grass_mesh, and refreshes their bindings in
DA_TemperateRemastered.

Single-sheet tangent-space heightfields: steep downhill face for crisp 3D world-axis
triplanar stone, gentle grassy top shelf, deeply buried -16 cm perimeter, zero double
edges and zero shared shader edits.
"""
from pathlib import Path
import sys

import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.biome import hillside_outcrop_mesh_v1 as mesh_gen

ASSET_ROOT = "/Game/Mattekar/Rendition/Biome/P2"


def build():
    stone = unreal.load_asset(ASSET_ROOT + "/M_BiomeStone")
    if stone is None:
        raise RuntimeError("Missing M_BiomeStone in " + ASSET_ROOT)

    total_tris = 0
    total_verts = 0
    built_meshes = []
    for spec in mesh_gen.MEMBERS:
        verts_raw, tris_raw = mesh_gen.build_member_mesh(spec.index)
        verts = [unreal.Vector(x, y, z) for x, y, z in verts_raw]
        tris = [idx for tri in tris_raw for idx in tri]
        # Neutral vertex color (0.5, 0.5, 0.5, 0.5) so terrain puddle runoff stays neutral.
        colors = [unreal.LinearColor(0.5, 0.5, 0.5, 0.5)] * len(verts)
        uvs = [unreal.Vector2D(x / 200.0, y / 200.0) for x, y, _ in verts_raw]

        path = f"{ASSET_ROOT}/{spec.asset_name}"
        transient = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            verts,
            tris,
            colors,
            uvs,
            stone,
            "",
            200.0,
        )
        if transient is None:
            raise RuntimeError("Failed to build transient mesh for " + path)
        dynamic = unreal.DynamicMesh()
        unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
            transient,
            dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),
            unreal.GeometryScriptMeshReadLOD(),
        )
        dynamic.recompute_normals(unreal.GeometryScriptCalculateNormalsOptions())
        mesh = unreal.load_asset(path)
        if mesh:
            unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
                dynamic,
                mesh,
                unreal.GeometryScriptCopyMeshToAssetOptions(),
                unreal.GeometryScriptMeshWriteLOD(),
            )
        else:
            mesh, _ = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
                dynamic,
                path,
                unreal.GeometryScriptCreateNewStaticMeshAssetOptions(),
            )
        if mesh is None:
            raise RuntimeError("Failed to create " + path)
        mesh.set_material(0, stone)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError("Failed to save " + path)
        b = mesh.get_bounding_box()
        min_z = min(v[2] for v in verts_raw)
        max_z = max(v[2] for v in verts_raw)
        nt = mesh.get_num_triangles(0)
        nv = mesh.get_num_vertices(0)
        total_tris += nt
        total_verts += nv
        built_meshes.append((spec.species_key, mesh))
        unreal.log(
            f"HILLSIDE_OUTCROP_ASSET name={spec.asset_name} verts={nv} tris={nt} "
            f"z=[{min_z:.1f},{max_z:.1f}] "
            f"box=({b.min.x:.0f}..{b.max.x:.0f}, {b.min.y:.0f}..{b.max.y:.0f}, {b.min.z:.0f}..{b.max.z:.0f})"
        )

    # Refresh DA_TemperateRemastered bindings so they match AcBiomeP2AssetGen.
    profile = unreal.load_asset(ASSET_ROOT + "/DA_TemperateRemastered")
    if profile is None:
        raise RuntimeError("Missing DA_TemperateRemastered in " + ASSET_ROOT)
    new_keys = {k for k, _ in built_meshes}
    drop_keys = new_keys | {"species/terrain-outcrop-a9b4"}
    bindings = [
        b for b in profile.get_editor_property("authored_species_bindings")
        if b.get_editor_property("species_key") not in drop_keys
    ]
    for species_key, mesh in built_meshes:
        binding = unreal.AcBiomeAuthoredSpeciesAssetBinding()
        binding.set_editor_property("species_key", species_key)
        binding.set_editor_property("mesh", mesh)
        binding.set_editor_property("material", stone)
        binding.set_editor_property("meso", False)
        bindings.append(binding)
    profile.set_editor_property("authored_species_bindings", bindings)
    micro_keys = [
        k for k in profile.get_editor_property("micro_species_keys")
        if k not in drop_keys
    ]
    for species_key, _ in built_meshes:
        micro_keys.append(species_key)
    profile.set_editor_property("micro_species_keys", micro_keys)
    if not unreal.EditorAssetLibrary.save_loaded_asset(profile, only_if_is_dirty=False):
        raise RuntimeError("Failed to save DA_TemperateRemastered")

    unreal.log(f"HILLSIDE_OUTCROP_TOTAL verts={total_verts} tris={total_tris}")


if __name__ == "__main__":
    build()
