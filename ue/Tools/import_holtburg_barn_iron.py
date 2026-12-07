"""Forge texture and opaque relief for the Holtburg barn loft's iron band."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_town_remaster_source import validate
from preview_holtburg_tavern_patch import material
from material_weather_intent import exempt,exterior
import authored_roof_weather as weather

ROOT='/Game/Mattekar/Rendition/Holtburg/Town'


def build_materials(source,reimport=True):
    """reimport=False rebuilds both finishes from the saved iron maps."""
    maps={}
    for channel in ('base','normal','rough'):
        name='T_BlackIron_'+channel
        if not reimport:
            maps[channel]=unreal.load_asset(ROOT+'/Remaster/'+name)
            if not maps[channel]:raise RuntimeError('Missing iron '+channel)
            continue
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(source/('iron_'+channel+'.png')),destination_path=ROOT+'/Remaster',
                              destination_name=name,automated=True,replace_existing=True,save=True).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex=unreal.load_asset(ROOT+'/Remaster/'+name)
        if not tex:raise RuntimeError('Missing iron '+channel)
        compression={'base':unreal.TextureCompressionSettings.TC_DEFAULT,
                     'normal':unreal.TextureCompressionSettings.TC_NORMALMAP,
                     'rough':unreal.TextureCompressionSettings.TC_GRAYSCALE}[channel]
        tex.set_editor_property('compression_settings',compression)
        tex.set_editor_property('srgb',channel=='base')
        tex.set_editor_property('max_texture_size',1024)
        tex.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        if not unreal.EditorAssetLibrary.save_loaded_asset(tex):raise RuntimeError('Save iron '+channel)
        maps[channel]=tex
    saved={}
    for name,kind in (('M_Panel_13',13),('M_BarnIronRivets',1)):
        path=ROOT+'/Remaster/'+name
        if unreal.EditorAssetLibrary.does_asset_exist(path):unreal.load_asset(path)
        candidate=material({'iron':maps},source/'iron-band.hlsl',kind)
        if kind==1:
            # The exterior-owned relief sits entirely inside the barn. It does not
            # receive the source cell's ambient CPD, so supply its diffuse fill here.
            mel=unreal.MaterialEditingLibrary
            colour=mel.get_material_property_input_node(candidate,unreal.MaterialProperty.MP_BASE_COLOR)
            level=mel.create_material_expression(candidate,unreal.MaterialExpressionConstant)
            level.set_editor_property('r',.80)
            fill=mel.create_material_expression(candidate,unreal.MaterialExpressionMultiply)
            mel.connect_material_expressions(colour,'',fill,'A')
            mel.connect_material_expressions(level,'',fill,'B')
            mel.connect_material_property(fill,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            mel.recompile_material(candidate)
        # The loft band sits inside the barn (#2770). The rivet relief is worn by placements open
        # to the sky too, so it composes the gated stage, which stays dry under a roof (#4596).
        if kind==1:exterior(candidate,weather.IRON)
        else:exempt(candidate,'interior')
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
        if errors:raise RuntimeError(name+': '+'; '.join(errors))
        mat=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,path)
        if not mat or not unreal.EditorAssetLibrary.save_loaded_asset(mat):raise RuntimeError('Save '+name)
        saved[name]=mat
    return saved


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved iron')
    source=validate()
    asset=unreal.load_asset(ROOT+'/DA_Surrounds')
    if not asset:raise RuntimeError('Missing town surrounds')
    parts=list(asset.get_editor_property('parts'))
    owners=[p for p in parts if p.get_editor_property('mesh') and
            p.get_editor_property('mesh').get_name()=='SM_Surround_hall']
    if len(owners)!=1:raise RuntimeError('Expected one barn presentation owner')
    mats=build_materials(source)
    data=runpy.run_path(str(source/'barn-iron.py'))['build']()
    if len(data['triangles'])>15000:raise ValueError('Iron relief exceeds 5000 triangles')
    path=ROOT+'/Remaster/SM_BarnIron'
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
        [unreal.LinearColor(*p) for p in data['colors']],
        [unreal.Vector2D(*p) for p in data['uvs']],mats['M_BarnIronRivets'],path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Cannot create barn iron relief')
    subsystem=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    settings=unreal.StaticMeshReductionOptions()
    settings.set_editor_property('auto_compute_lod_screen_size',False)
    settings.set_editor_property('reduction_settings',[
        unreal.StaticMeshReductionSettings(percent_triangles=p,screen_size=s)
        for p,s in ((1,1),(.5,.2),(.2,.06))])
    if subsystem.set_lods(mesh,settings)<0 or mesh.get_num_lods()!=3:raise RuntimeError('Iron LODs')
    for lod in range(3):
        setting=subsystem.get_lod_build_settings(mesh,lod)
        setting.set_editor_property('use_full_precision_u_vs',True)
        subsystem.set_lod_build_settings(mesh,lod,setting)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):raise RuntimeError('Save barn iron')
    owner=owners[0]
    previous=[m for m in owner.get_editor_property('additions') if m and m.get_path_name()!=mesh.get_path_name()]
    owner.set_editor_property('additions',previous+[mesh])
    asset.set_editor_property('parts',parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):raise RuntimeError('Bind barn iron')
    print('BARN_IRON_SAVED',len(data['triangles'])//3,'triangles')


if __name__=='__main__':build()
