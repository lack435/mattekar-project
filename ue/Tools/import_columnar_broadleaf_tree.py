"""Import the authored columnar-tree candidate and its saved material/LOD chain."""
import json
from pathlib import Path
import runpy
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
ASSET = 'temperate-columnar-broadleaf-tree'
ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
MATERIAL = ROOT+'/M_ColumnarBroadleafTree'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the columnar tree')
    runpy.run_path(str(HERE/'import_temperate_wind_tree.py'),run_name='__main__',init_globals={
        'TREE_ASSET':ASSET,'TREE_FOLDER':'TemperateCorner','TREE_MATERIAL':'M_ColumnarBroadleafTree'})
    mesh = unreal.load_asset(ROOT+'/'+ASSET+'/StaticMeshes/'+ASSET)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    body = mesh.get_editor_property('body_setup')
    capsule = unreal.KSphylElem()
    capsule.set_editor_property('radius',22.0)
    capsule.set_editor_property('length',180.0)
    capsule.set_editor_property('center',unreal.Vector(0,0,112))
    geometry = unreal.KAggregateGeom()
    geometry.set_editor_property('sphyl_elems',[capsule])
    body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
    body.set_editor_property('never_needs_cooked_collision_data',False)
    body.set_editor_property('agg_geom',geometry)
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    expected = [json.loads((source/(ASSET+('-lod'+str(i) if i else '')+'.provenance.json')).read_bytes())['geometry']['triangles'] for i in range(4)]
    actual = [mesh.get_num_triangles(i) for i in range(4)]
    if actual!=expected or any(mesh.get_num_sections(i)!=1 or editor.get_num_uv_channels(mesh,i)!=3 for i in range(4)):
        raise RuntimeError('Columnar tree lost its authored topology, section or pivot UVs')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save columnar tree')
    for folder in ('Materials','Textures'):
        path = ROOT+'/'+ASSET+'/'+folder
        if unreal.EditorAssetLibrary.does_directory_exist(path):
            unreal.EditorAssetLibrary.delete_directory(path)
    material = unreal.load_asset(MATERIAL)
    from import_giant_desert_shrub import apply_leaf_normal,apply_shrub_motion
    apply_leaf_normal(material,source,asset=ASSET,texture_path=ROOT+'/T_ColumnarBroadleafLeafNormal')
    # Reuse the established rooted sway; this taller tree's source alpha caps at .30
    # instead of .42, limiting its crown rotation to about 10 degrees and <=140 cm.
    apply_shrub_motion(material)
    print('COLUMNAR_IMPORT_PASS',actual,unreal.MaterialEditingLibrary.get_statistics(material))


if __name__=='__main__':
    build()
