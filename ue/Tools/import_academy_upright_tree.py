"""Rebuild the accepted upright tree exclusively from public SourceArt."""
import json
from pathlib import Path
import runpy
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
ASSET = 'academy-upright-broadleaf-tree'
ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
MATERIAL = ROOT + '/M_AcademyUprightBroadleafTree'
MESH = ROOT + '/' + ASSET + '/StaticMeshes/' + ASSET


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the Academy tree')
    source = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    record = json.loads((source / (ASSET + '.provenance.json')).read_bytes())
    if record['status'] != 'accepted' or record['target_setups'] != ['0x020002F1']:
        raise ValueError('Expected the accepted upright tree identity')
    runpy.run_path(str(HERE / 'import_temperate_wind_tree.py'), run_name='__main__', init_globals={
        'TREE_ASSET': ASSET, 'TREE_FOLDER': 'TemperateCorner',
        'TREE_MATERIAL': 'M_AcademyUprightBroadleafTree'})
    mesh = unreal.load_asset(MESH)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    expected = [json.loads((source / (ASSET + ('-lod' + str(i) if i else '') + '.provenance.json')).read_bytes())['geometry']['triangles'] for i in range(4)]
    actual = [mesh.get_num_triangles(i) for i in range(4)]
    if (actual != expected or any(mesh.get_num_sections(i) != 1 or editor.get_num_uv_channels(mesh, i) != 3 for i in range(4))):
        raise RuntimeError('Academy tree topology, section or semantic UVs changed during import')
    # Presentation camera queries use the established narrow tree core. AC physics
    # continues to own movement; leaves never become a dense triangle collider.
    editor.remove_collisions(mesh)
    capsule = unreal.KSphylElem()
    capsule.set_editor_property('radius', 22.0)
    capsule.set_editor_property('length', 180.0)
    capsule.set_editor_property('center', unreal.Vector(0, 0, 112))
    geometry = unreal.KAggregateGeom()
    geometry.set_editor_property('sphyl_elems', [capsule])
    body = mesh.get_editor_property('body_setup')
    body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
    body.set_editor_property('never_needs_cooked_collision_data', False)
    body.set_editor_property('agg_geom', geometry)
    mesh.set_editor_property('lod_for_collision', 3)
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    for folder in ('Materials', 'Textures'):
        path = ROOT + '/' + ASSET + '/' + folder
        if unreal.EditorAssetLibrary.does_directory_exist(path):
            unreal.EditorAssetLibrary.delete_directory(path)
    material = unreal.load_asset(MATERIAL)
    from import_giant_desert_shrub import apply_leaf_normal, apply_shrub_motion
    apply_leaf_normal(material, source, asset=ASSET, texture_path=ROOT + '/T_AcademyUprightLeafNormal')
    apply_shrub_motion(material)
    from academy_upright_tree_material import configure
    configure(material, dict(palette_tint=record['needle_atlas']['tint'],
        bark_value_scale=record['bark_surface']['value_scale'],
        canopy_shade_exponent=record['leaf_surface']['shade_exponent'],
        leaf_subsurface_scale=record['leaf_surface']['subsurface_scale']))
    unreal.MaterialEditingLibrary.recompile_material(material)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Academy tree material shaders: ' + str(errors))
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
    print('ACADEMY_TREE_IMPORT_PASS', actual, unreal.MaterialEditingLibrary.get_statistics(material))


if __name__ == '__main__':
    build()
