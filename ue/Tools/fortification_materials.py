"""Saved, role-specialized finishes for the shared fortification kit."""
import hashlib
import unreal
from import_cottage_props import require, promote, save
from preview_holtburg_tavern_patch import material
from fortification_weather import compose
from fortification_banner_material import build as banner
from material_graph_edit import quiet, require_no_play_session
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT='/Game/Mattekar/Rendition/WorldArt/SharedFortifications/'
HOLT='/Game/Mattekar/Rendition/Holtburg/'


def stone_texture(source):
    task=unreal.AssetImportTask()
    task.filename=str(source/'cleft-stone.png');task.destination_path=ROOT.rstrip('/')
    task.destination_name='T_CleftStone';task.automated=True;task.replace_existing=True
    task.factory=unreal.TextureFactory();task.save=False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture=require(ROOT+'T_CleftStone')
    texture.set_editor_property('srgb',True)
    texture.set_editor_property('never_stream',False)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT)
    save(texture)
    return texture


def surface_key(source,textures,role,sheltered):
    """Everything a finish is built from, so a stale prepared finish is never reused."""
    digest=hashlib.sha256()
    for name in ('wall-surface.hlsl','wall-runoff.hlsl'):
        path=source/name
        digest.update(path.read_bytes() if path.is_file() else b'')
    maps=tuple(sorted((family,channel,tex.get_path_name())
                      for family,channel_maps in textures.items() for channel,tex in channel_maps.items()))
    return (str(source),role,bool(sheltered),maps,digest.hexdigest())


def surface(source,textures,role,sheltered):
    # Building a finish inside a running PIE scene recompiled it over and over
    # while every live primitive's render state was rebuilt, and hung the GPU
    # (#2522). Outside PIE it is built fresh in one batch that compiles once
    # (#2547); inside PIE only a finish prepared before Play is reused.
    key=surface_key(source,textures,role,sheltered)
    prepared=getattr(unreal,'_fort_surface_cache',None)
    if prepared is None:
        prepared=unreal._fort_surface_cache={}
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        cached=prepared.get(key)
        if cached is not None and unreal.SystemLibrary.is_valid(cached):
            return cached
        require_no_play_session('Fort finish role '+str(role))
    result=_build_surface(source,textures,role,sheltered)
    prepared[key]=result
    return result


def _build_surface(source,textures,role,sheltered):
    # Compile the fixed role away: oak and mortar must not evaluate stone
    # triplanar sampling/noise. UVs still hold each piece's accepted atlas crop.
    code=(source/'wall-surface.hlsl').read_text(encoding='ascii')
    code=code.replace('role=floor(UV.x+.0001)','role=Kind')

    def finish(result):
        # Runs inside material()'s batch, so the finish compiles once, complete.
        editing=unreal.MaterialEditingLibrary
        normal=editing.create_material_expression(result,unreal.MaterialExpressionVertexNormalWS)
        for node in editing.get_material_expressions(result):
            if isinstance(node,unreal.MaterialExpressionCustom):
                pin=unreal.CustomInput();pin.set_editor_property('input_name','MeshNormal')
                quiet(node,'inputs',[*node.get_editor_property('inputs'),pin])
                editing.connect_material_expressions(normal,'',node,'MeshNormal')
                quiet(node,'code',node.get_editor_property('code').replace('float3 N=normalize(cross(ddy(P),ddx(P)));','float3 N=normalize(MeshNormal);'))
        specular=editing.create_material_expression(result,unreal.MaterialExpressionConstant)
        quiet(specular,'r',.10 if role in (0,1,4,7) else .25)
        editing.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
        if not sheltered:
            compose(result,source)
            for node in editing.get_material_expressions(result):
                if isinstance(node,unreal.MaterialExpressionCustom):
                    quiet(node,'code',node.get_editor_property('code').replace('floor(UV.x+.0001)',str(float(role))))

    return material(textures,source/'wall-surface.hlsl',role,model_space=True,shader_code=code,
                    extend=finish)


def banner_material(source):
    """The banner cloth (#2770): its owner binds it to the native shell's weather."""
    cloth=weather.compose_exterior(banner(source,(0.,1.,0.)),{'response':weather.PLASTER})
    unreal.MaterialEditingLibrary.recompile_material(cloth)
    return promote(cloth,ROOT+'M_banner_cloth')


def build(source):
    require_no_play_session('Fort material import')
    textures={'floor':{'base':require(HOLT+'Tavern/T_Board_floor_base')},
              'stone':{'base':stone_texture(source)}}
    result={}
    for sheltered,roles in ((False,(0,1,2,4,5,7)),(True,(0,2,4))):
        for role in roles:
            name=('sheltered_' if sheltered else 'fort_')+str(role)
            candidate=surface(source,textures,role,sheltered)
            result[name]=promote(exempt(candidate,'sheltered') if sheltered else candidate,ROOT+'M_'+name)
    result['banner_cloth']=banner_material(source)
    result['banner_iron']=result['fort_5']
    result['stair_oak']=require(HOLT+'Town/TowerHouse/M_oak')
    for role,path in {'iron':'Tavern/WallDecor/M_iron','char':'Fixtures/Props/M_hearth_char',
                      'ember':'Fixtures/Props/M_hearth_ember','flame':'Tavern/WallDecor/M_flame'}.items():
        result['brazier_'+role]=require(HOLT+path)
    return result
