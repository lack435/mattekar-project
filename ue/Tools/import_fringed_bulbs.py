"""Import the fringed bulbs from the public payload in a stopped editor."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))

from tools.world_art.fringed_bulb_catalog import ASSET_ROOT, SOURCE, mesh_path, validate_source
from import_desert_sandstone import smooth_mesh
from import_shared_town_art import save_material
from material_graph_edit import batch, interpolated, mesh_position, quiet, require_no_play_session, surface_node
from preview_holtburg_tavern_patch import SURFACE_OUTPUTS
import authored_roof_weather as weather


def import_map(channel):
    name = 'T_FringedBulb'+channel.title()
    task = unreal.AssetImportTask()
    for key,value in dict(filename=str(SOURCE/('bulb-'+channel+'.png')),destination_path=ASSET_ROOT,
                          destination_name=name,automated=True,replace_existing=True,save=False,
                          factory=unreal.TextureFactory()).items():
        task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ASSET_ROOT+'/'+name)
    if not texture:
        raise RuntimeError('Cannot import '+name)
    # Both textures contain linear masks.
    texture.set_editor_property('srgb',False)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('never_stream',False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)
    return texture


def finish():
    # Each setup uses a different integer UV tile on the same master.
    # The vertex alpha varies continuously from the skin to each free tip.
    skin,relief = (import_map(channel) for channel in ('skin','surface'))
    mat = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    with batch(mat):
        quiet(mat,'used_with_instanced_static_meshes',True)
        quiet(mat,'two_sided',False)
        # Closed shells have their own back faces. Only their thin tissue
        # transmits incident light, using the foliage shading model.
        quiet(mat,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(mat,'dithered_lod_transition',True)
        quiet(mat,'tangent_space_normal',False)

        def node(cls):
            return editing.create_material_expression(mat,cls)

        def texture(asset):
            expr = node(unreal.MaterialExpressionTextureObject)
            expr.set_editor_property('texture',asset)
            return expr

        world = node(unreal.MaterialExpressionWorldPosition)
        bindings = dict(P=interpolated(mat,world),Model=interpolated(mat,mesh_position(mat,world)),
                        ModelNormal=interpolated(mat,node(unreal.MaterialExpressionPreSkinnedNormal)),
                        UV=node(unreal.MaterialExpressionTextureCoordinate),
                        Seed=node(unreal.MaterialExpressionPerInstanceRandom),
                        Tip=(node(unreal.MaterialExpressionVertexColor),'A'),
                        Skin=texture(skin),Relief=texture(relief))
        surface = surface_node(mat,(SOURCE/'skin.hlsl').read_text(encoding='ascii'),
                               bindings,SURFACE_OUTPUTS+(('Transmission',3),))
        properties = unreal.MaterialProperty
        for name,prop in (('Colour',properties.MP_BASE_COLOR),('Normal',properties.MP_NORMAL),
                          ('Roughness',properties.MP_ROUGHNESS),('AO',properties.MP_AMBIENT_OCCLUSION),
                          ('Metallic',properties.MP_METALLIC),('Transmission',properties.MP_SUBSURFACE_COLOR)):
            if not editing.connect_material_property(surface[name],'',prop):
                raise RuntimeError('Cannot connect '+name)
        spec = node(unreal.MaterialExpressionConstant)
        quiet(spec,'r',.26)
        if not editing.connect_material_property(spec,'',properties.MP_SPECULAR):
            raise RuntimeError('Cannot connect wax specular')
        wax = dict(weather.OAK,SurfacePorosity=.29,SurfaceWetDarkeningTarget=.81,SurfaceWetRoughnessTarget=.31)
        weather.compose_exterior(mat,{'response':wax,'allow_snow':True})
    return save_material(mat,ASSET_ROOT+'/M_FringedBulb')


def build_mesh(asset,spec,surface):
    path = mesh_path(asset).split('.')[0]
    levels = json.loads((SOURCE/(asset+'.mesh.json')).read_bytes())
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if len(levels)!=4:
        raise ValueError('Incomplete chain '+asset)
    for level,data in enumerate(levels):
        points = data['vertices']
        tips = data['tip']
        if (len(tips)!=len(points) or any(not 0<=v<=1 for v in tips) or len(data['triangles'])!=3*spec['triangles'][level]
                or any(i<0 or i>=len(points) for i in data['triangles'])):
            raise ValueError('Invalid geometry '+asset)
        data['colors'] = [(1,1,1,t) for t in tips]
        tile = ('green','red','blue','button').index(asset)
        data['uvs'] = [(tile+.5+x/250,z/250) for x,y,z in points]
        if level==0:
            mesh = smooth_mesh(data,surface,path)
        else:
            scratch = smooth_mesh(data,surface,'')
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install LOD '+asset)
    if mesh.get_num_lods()!=4 or not editor.set_lod_screen_sizes(mesh,spec['screen_sizes']):
        raise RuntimeError('Cannot configure LODs '+asset)
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh,level)
        settings.recompute_normals = False
        settings.use_mikk_t_space = False
        settings.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh,level,settings)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    counts = [mesh.get_num_triangles(level) for level in range(4)]
    if counts!=spec['triangles'] or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Topology or section count changed '+asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+path)
    print('FRINGE_SAVED',asset,counts)


def build():
    require_no_play_session('importing fringed bulbs')
    payload = validate_source()
    surface = finish()
    for asset,spec in payload['assets'].items():
        build_mesh(asset,spec,surface)
    print('FRINGE_IMPORT_PASS')


if __name__=='__main__':
    build()
