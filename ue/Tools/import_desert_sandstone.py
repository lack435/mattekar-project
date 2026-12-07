"""Save the permanent family from public SourceArt; no art-lab dependency."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.desert_sandstone_catalog import SOURCE, ASSET_ROOT, validate_source, validate_cluster_grounding
from import_trader_shack import create_mesh
from import_shared_town_art import save_material
from material_graph_edit import model_normal, quiet
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather


def finish():
    maps = {}
    for channel,filename in (('base','sandstone-base.png'),('relief','sandstone-surface.png')):
        task = unreal.AssetImportTask()
        for name,value in dict(filename=str(SOURCE/filename),destination_path=ASSET_ROOT,
            destination_name='T_Sandstone_'+channel,automated=True,replace_existing=True,
            save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(name,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ASSET_ROOT+'/T_Sandstone_'+channel)
        if not texture:
            raise RuntimeError('Cannot import sandstone '+channel)
        texture.set_editor_property('srgb',channel=='base')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT
            if channel=='base' else unreal.TextureCompressionSettings.TC_BC7)
        texture.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
        texture.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
        texture.set_editor_property('never_stream',False)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=False):
            raise RuntimeError('Cannot save sandstone '+channel)
        maps[channel] = texture
    def extend(candidate):
        editing = unreal.MaterialEditingLibrary
        instance = editing.create_material_expression(candidate,unreal.MaterialExpressionPerInstanceCustomData)
        quiet(instance,'data_index',2)
        quiet(instance,'const_default_value',0)
        primitive = editing.create_material_expression(candidate,unreal.MaterialExpressionScalarParameter)
        quiet(primitive,'parameter_name','SandstonePlacementSeed')
        quiet(primitive,'default_value',0)
        quiet(primitive,'use_custom_primitive_data',True)
        quiet(primitive,'primitive_data_index',7)
        combined = editing.create_material_expression(candidate,unreal.MaterialExpressionAdd)
        interpolated = editing.create_material_expression(candidate,unreal.MaterialExpressionVertexInterpolator)
        surface = model_normal(candidate)
        pin = unreal.CustomInput()
        quiet(pin,'input_name','InstanceSeed')
        quiet(surface,'inputs',[*surface.get_editor_property('inputs'),pin])
        for source,destination,input_name in ((instance,combined,'A'),(primitive,combined,'B'),
            (combined,interpolated,''),(interpolated,surface,'InstanceSeed')):
            if not editing.connect_material_expressions(source,'',destination,input_name):
                raise RuntimeError('Cannot bind sandstone placement seed')
        quiet(candidate,'two_sided',False)
        quiet(candidate,'dithered_lod_transition',True)
    candidate = material({'stone':maps},SOURCE/'sandstone.hlsl',0,model_space=True,
        exterior_weather={'response':weather.STONE},extend=extend)
    return save_material(candidate,ASSET_ROOT+'/M_DesertSandstone')


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing permanent sandstone')
    payload = validate_source()
    surface = finish()
    for asset,spec in payload['assets'].items():
        build_mesh(asset,spec,surface)
    print('SANDSTONE_IMPORT_PASS',len(payload['routes']),'routes;',
          unreal.MaterialEditingLibrary.get_statistics(surface))


def build_mesh(asset,spec,surface):
    """Rebuild one family member while retaining the saved shared finish."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding sandstone meshes')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    data = json.loads((SOURCE/spec['file']).read_bytes())
    if spec['canonical_identity']=='0200068B':
        for geometry in data['lods']:
            validate_cluster_grounding(geometry)
    path = f'{ASSET_ROOT}/{asset}/StaticMeshes/{asset}'
    mesh = create_mesh(data['lods'][0],surface,path)
    for level,geometry in enumerate(data['lods'][1:],1):
        scratch = create_mesh(geometry,surface,'')
        if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
            raise RuntimeError('Cannot install sandstone LOD '+asset)
    if mesh.get_num_lods()!=4 or not editor.set_lod_screen_sizes(mesh,spec['screen_sizes']):
        raise RuntimeError('Cannot configure sandstone LODs '+asset)
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    actual = [mesh.get_num_triangles(level) for level in range(4)]
    if actual!=spec['triangles'] or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Sandstone import changed topology or sections '+asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+path)
    print('SANDSTONE_SAVED',asset,actual)


if __name__=='__main__':
    build()
