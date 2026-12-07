"""Bake the approved formation into one landblock-local production mesh.

Run with editor Python before AcBiomeP2AssetGen. Uses the canonical ACBS, terrain
control and scenery report in Content/AcAssets; never depends on a PIE preview.
"""
from pathlib import Path
import sys

import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.biome import holtburg_outcrops as recipe, terrain_outcrops as fitting
from tools.biome import production_v1 as production

ASSET_ROOT = '/Game/Mattekar/Rendition/Biome/P2'


def build():
    content = ROOT / 'ue/Content/AcAssets'
    source = production.read_source(content/'biome_production_source_v1.acbs')
    control = production.read_terrain_control(content/'terrain_control.bin')
    scenery = production.read_scenery_footprints(content/'biome_scenery_footprints_v1.acbf')
    grass = recipe.layout(source, control, scenery.fine_masks[128])
    masks = fitting.with_source_water(source.blocks, scenery.fine_masks[128])
    anchor = recipe.anchor(source.blocks)
    original = unreal.load_asset(ASSET_ROOT+'/SM_VolcanicWallShelf')
    stone = unreal.load_asset(ASSET_ROOT+'/M_BiomeStone')
    if original is None or stone is None:
        raise RuntimeError('Build the promoted biome kit before fitting outcrops')
    combined = unreal.DynamicMesh()
    maximum = -float('inf')
    for index, (x, y, scale, yaw) in enumerate(recipe.MEMBERS):
        dynamic = unreal.DynamicMesh()
        unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(original, dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD())
        dynamic.apply_uniform_tessellation(2)
        _, vertices, _ = dynamic.get_all_vertex_positions(False)
        points = unreal.GeometryScript_List.convert_vector_list_to_array(vertices)
        bounds = tuple(v for axis in ('x', 'y', 'z') for v in (
            min(getattr(p, axis) for p in points), max(getattr(p, axis) for p in points)))
        center = ((recipe.WORD >> 8)*19200+x, -((recipe.WORD & 255)*19200+y))
        fitted = []
        for vertex, point in enumerate(points):
            target, gap = fitting.fit_vertex(source.blocks, (point.x, point.y, point.z),
                bounds, center, scale, yaw, index)
            maximum = max(maximum, gap)
            fitted.append(target)
            dynamic.set_vertex_position(vertex, unreal.Vector(
                *(target[i]-anchor[i] for i in range(3))), True)
        if not fitting.check_envelope(control, masks, fitted):
            raise RuntimeError('Imported mesh footprint crosses protected terrain')
        dynamic.recompute_normals(unreal.GeometryScriptCalculateNormalsOptions())
        combined.append_mesh(dynamic, unreal.Transform())
    path = ASSET_ROOT+'/'+recipe.MESH_NAME
    mesh = unreal.load_asset(path)
    if mesh:
        unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(combined, mesh,
            unreal.GeometryScriptCopyMeshToAssetOptions(), unreal.GeometryScriptMeshWriteLOD())
    else:
        mesh, _ = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
            combined, path, unreal.GeometryScriptCreateNewStaticMeshAssetOptions())
    if mesh is None:
        raise RuntimeError('Could not build the terrain-outcrop mesh')
    mesh.set_material(0, stone)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Could not save the terrain-outcrop mesh')
    # Refresh this binding when iterating in an existing editor. The commandlet
    # reproduces the same binding during a complete biome asset build.
    profile = unreal.load_asset(ASSET_ROOT+'/DA_TemperateRemastered')
    bindings = [b for b in profile.get_editor_property('authored_species_bindings')
                if b.get_editor_property('species_key') != recipe.SPECIES[0]]
    binding = unreal.AcBiomeAuthoredSpeciesAssetBinding()
    binding.set_editor_property('species_key', recipe.SPECIES[0])
    binding.set_editor_property('mesh', mesh)
    binding.set_editor_property('material', stone)
    binding.set_editor_property('meso', False)
    bindings.append(binding)
    profile.set_editor_property('authored_species_bindings', bindings)
    keys = list(profile.get_editor_property('micro_species_keys'))
    if recipe.SPECIES[0] not in keys:
        keys.append(recipe.SPECIES[0])
    profile.set_editor_property('micro_species_keys', keys)
    if not unreal.EditorAssetLibrary.save_loaded_asset(profile):
        raise RuntimeError('Could not save outcrop profile binding')
    verify_saved(source)
    unreal.log('HOLT_ROCK_BAKE mesh=%s members=%d edge_tufts=%d max_relief_cm=%.2f' %
               (path, len(recipe.MEMBERS), len(grass), maximum))


def verify_saved(source):
    """Check the saved local mesh at its ACBD anchor against source terrain."""
    mesh = unreal.load_asset(ASSET_ROOT+'/'+recipe.MESH_NAME)
    dynamic = unreal.DynamicMesh()
    unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh, dynamic,
        unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD())
    _, vertices, _ = dynamic.get_all_vertex_positions(False)
    points = unreal.GeometryScript_List.convert_vector_list_to_array(vertices)
    anchor = recipe.anchor(source.blocks)
    gaps = []
    for point in points:
        x, y, z = point.x+anchor[0], point.y+anchor[1], point.z+anchor[2]
        height, normal = fitting.terrain_sample(source.blocks, x, y)
        gaps.append((z-height)*normal)
    if not gaps or min(gaps) < -12.1 or max(gaps) > 47.5 or max(gaps) < 40:
        raise RuntimeError('Saved outcrop has lost its fitted surface or local anchor')
    unreal.log('HOLT_ROCK_SAVED_VERIFY vertices=%d relief=%.2f..%.2f' %
               (len(points), min(gaps), max(gaps)))


if __name__ == '__main__':
    build()
