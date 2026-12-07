"""Save accepted menhirs from the public, hash-checked SourceArt payload."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.ancient_menhir_catalog import SOURCE, ASSET_ROOT, validate_source
from import_trader_shack import create_mesh
from import_shared_town_art import save_material
from material_graph_edit import model_normal, quiet
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent menhirs')
    payload = validate_source()
    maps = {channel:unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/DesertSandstone/T_Sandstone_'+channel)
            for channel in ('base','relief')}
    if not all(maps.values()):
        raise RuntimeError('Missing shared authored chipped-rock textures')
    def extend(candidate):
        model_normal(candidate)
        quiet(candidate,'two_sided',False)
        quiet(candidate,'dithered_lod_transition',True)
    candidate = material({'stone':maps},SOURCE/'stone.hlsl',1,model_space=True,
                         exterior_weather={'response':weather.STONE},extend=extend)
    surface = save_material(candidate,ASSET_ROOT+'/M_Stone')
    for asset,spec in payload['assets'].items():
        build_mesh(asset,spec,surface)
    print('MENHIR_IMPORT_PASS',len(payload['routes']),'routes',
          unreal.MaterialEditingLibrary.get_statistics(surface))


def build_mesh(asset,spec,surface):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    levels = json.loads((SOURCE/spec['file']).read_bytes())['lods']
    path = ASSET_ROOT+'/'+asset
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.load_asset(path)
    mesh = create_mesh(levels[0],surface,path)
    for index,geometry in enumerate(levels[1:],1):
        scratch = create_mesh(geometry,surface,'')
        if editor.set_lod_from_static_mesh(mesh,index,scratch,0,True)!=index:
            raise RuntimeError('Cannot install menhir LOD '+asset)
    if mesh.get_num_lods()!=4 or not editor.set_lod_screen_sizes(mesh,spec['screen_sizes']):
        raise RuntimeError('Cannot configure menhir LODs '+asset)
    for index in range(4):
        settings = editor.get_lod_build_settings(mesh,index)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh,index,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    actual = [mesh.get_num_triangles(index) for index in range(4)]
    if actual!=spec['triangles'] or any(mesh.get_num_sections(index)!=1 for index in range(4)):
        raise RuntimeError('Menhir import changed topology or sections '+asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+path)
    print('MENHIR_SAVED',asset,actual)


if __name__=='__main__':
    build()
