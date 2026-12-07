"""Rebuild the accepted forked weeping tree solely from public SourceArt."""
import json
from pathlib import Path
import runpy
import sys
import unreal

TOOLS=Path(__file__).resolve().parent
sys.path.insert(0,str(TOOLS))


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the forked tree')
    result=runpy.run_path(str(TOOLS/'import_temperate_wind_tree.py'),init_globals={
        'TREE_ASSET':'temperate-forked-weeping-tree','TREE_FOLDER':'TemperateCorner',
        'TREE_MATERIAL':'M_temperate_forked_weeping_tree','TREE_BARK':False})
    material,mesh=result['material'],result['mesh']
    from forked_weeping_tree_material import build as build_material
    build_material(material)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    settings=mesh.get_editor_property('nanite_settings')
    settings.enabled=False
    settings.fallback_target=unreal.NaniteFallbackTarget.PERCENT_TRIANGLES
    settings.fallback_percent_triangles=1
    settings.fallback_relative_error=0
    editor.set_nanite_settings(mesh,settings,apply_changes=True)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(
        material_interface=material,material_slot_name='ForkedTree')])
    source=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    counts=[]
    levels=len(json.loads((source/'temperate-forked-weeping-tree.provenance.json').read_text())['lod']['screen_sizes'])
    for level in range(levels):
        name='temperate-forked-weeping-tree'+('-lod'+str(level) if level else '')
        record=json.loads((source/(name+'.provenance.json')).read_text())
        count=mesh.get_num_triangles(level)
        if count!=record['geometry']['triangles'] or editor.get_num_uv_channels(mesh,level)!=3:
            raise RuntimeError('Forked tree LOD topology/UV mismatch: '+str(level))
        counts.append(count)
    for asset in (material,mesh):
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset,only_if_is_dirty=False):
            raise RuntimeError('Cannot save forked tree: '+asset.get_path_name())
    print('FORKED_WEEPING_TREE_SAVED',counts)


if __name__=='__main__':build()
