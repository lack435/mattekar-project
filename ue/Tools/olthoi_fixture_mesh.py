"""Save four authored dungeon fixture LODs with their vertex fields and measured swaps."""
import unreal

import dungeon_lod
from import_cottage_props import require, save


def create_level(data, material, path):
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        require(path)
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
        [unreal.LinearColor(*c) for c in data['colors']], [unreal.Vector2D(*uv) for uv in data['uvs']],
        material, path)
    if not mesh:
        raise RuntimeError('Cannot build ' + path)
    return mesh


def save_part(root, role, levels, material, *, distance_field):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    mesh = create_level(levels[0], material, root + 'SM_' + role)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1., screen_size=1.)]
    if editor.set_lods(mesh, options) != 1:
        raise RuntimeError('Cannot initialize ' + role)
    for tier, data in enumerate(levels[1:], start=1):
        # The scratch package supplies the source mesh description for SetLodFromStaticMesh.
        scratch = create_level(data, material, root + 'SM_ImportLOD')
        try:
            if editor.set_lod_from_static_mesh(mesh, tier, scratch, 0, True) != tier:
                raise RuntimeError('Cannot fit authored LOD for ' + role)
        finally:
            unreal.EditorAssetLibrary.delete_loaded_asset(scratch)
    mesh.set_editor_property('generate_mesh_distance_field', distance_field)
    for tier in range(4):
        settings = editor.get_lod_build_settings(mesh, tier)
        settings.use_full_precision_u_vs = True
        settings.recompute_normals = False
        settings.recompute_tangents = False
        settings.use_mikk_t_space = False
        if tier == 0:
            settings.max_lumen_mesh_cards = 12 if distance_field else 0
        editor.set_lod_build_settings(mesh, tier, settings)
    counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if len(counts) != 4 or not all(a > b > 0 for a, b in zip(counts, counts[1:])) or mesh.get_material(0) != material:
        raise RuntimeError('Invalid saved fixture levels or material for ' + role)
    swaps = dungeon_lod.apply(mesh)
    save(mesh)
    print('Saved', mesh.get_path_name(), counts, swaps)
