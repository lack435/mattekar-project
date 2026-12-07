"""Import Holtburg's shared wall finishes from promoted, self-contained sources."""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material
from holtburg_town_remaster_source import validate
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT='/Game/Mattekar/Rendition/Holtburg/Town/Remaster'
TAVERN='/Game/Mattekar/Rendition/Holtburg/Tavern'
SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/TownRemaster'
# Weather intent (#2770). These finishes get wet once their owner binds them to the native
# object's weather: a building's exterior slot, an outdoor trade prop, a crafting station. Unbound
# (an interior reusing a shared finish, an env-cell prop) they stay dry. Room-only finishes are
# declared interior.
WEATHER={'Panel_14':{'response':weather.IRON},'Panel_26':{'response':weather.PLASTER},
         'Panel_27':{'response':weather.PLASTER},'Planks':{'response':weather.OAK},
         'Joinery':{'response':weather.OAK},'CarvedStone':{'response':weather.STONE},
         'ForgeStone':{'response':weather.STONE},'StraightStairs':{'response':weather.OAK},
         'KneeBrace':{'response':weather.OAK},'Bedroll':{'response':weather.PLASTER},
         'Cowhide':{'response':weather.OAK},'Backpack':{'response':weather.OAK},
         'BarnStraw':{'response':weather.PLASTER},'FletchingForge':{'response':weather.OAK},
         'TradeGoods':{'response':weather.OAK},'Necklace':{'response':weather.IRON}}
INTERIOR=('Panel_6','Panel_7','Panel_8','Panel_9','Panel_10','SmithWalls','SmithBoards')


def finish(name,textures,shader,kind=0,**options):
    """The unsaved M_<name> with its declared weather intent."""
    candidate=material(textures,shader,kind,exterior_weather=WEATHER.get(name),**options)
    return exempt(candidate,'interior') if name in INTERIOR else candidate


def save(candidate,name):
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:raise RuntimeError(name+': '+'; '.join(errors))
    path=ROOT+'/M_'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):unreal.load_asset(path)
    saved=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,path)
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):raise RuntimeError('Cannot save '+name)
    print('TOWN_MATERIAL_SAVED',name)
    return saved


def tavern_maps(families):
    maps={key:{channel:unreal.load_asset(TAVERN+'/T_'+asset+'_'+channel) for channel in ('base','normal','orm')}
          for key,asset in families}
    if not all(tex for family in maps.values() for tex in family.values()):
        raise RuntimeError('Missing accepted tavern maps')
    return maps


def import_prop(path,mat):
    payload=json.loads(path.read_text());data=payload['mesh'];name=payload['name']
    asset_path=ROOT+'/SM_'+name
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']],mat,asset_path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Cannot create '+name)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    mesh_tools=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    settings=unreal.StaticMeshReductionOptions()
    settings.set_editor_property('auto_compute_lod_screen_size',False)
    settings.set_editor_property('reduction_settings',[
        unreal.StaticMeshReductionSettings(percent_triangles=p,screen_size=s)
        for p,s in ((1,1),(.5,.25),(.20,.08))])
    if mesh_tools.set_lods(mesh,settings)<0 or mesh.get_num_lods()!=3:raise RuntimeError('LOD failure '+name)
    # Physical UVs must survive the large finish-band offsets without stripes.
    for lod in range(3):
        settings=mesh_tools.get_lod_build_settings(mesh,lod)
        settings.set_editor_property('use_full_precision_u_vs',True)
        mesh_tools.set_lod_build_settings(mesh,lod,settings)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):raise RuntimeError('Cannot save '+name)
    print('TOWN_PROP_SAVED',name,len(data['triangles'])//3)


def bedroll_material():
    from holtburg_bedroll_material import build
    return save(build(SOURCE,WEATHER['Bedroll']),'Bedroll')


def build_bedroll():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved bedroll')
    import_prop(SOURCE/'Props/sleeping_mat.json',bedroll_material())


def cowhide_material():
    return save(finish('Cowhide',{},SOURCE/'cowhide.hlsl',model_space=True),'Cowhide')


def build_cowhide():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved cowhide')
    import_prop(SOURCE/'Props/hide_roll.json',cowhide_material())


def backpack_material():
    return save(finish('Backpack',{},SOURCE/'backpack.hlsl',model_space=True),'Backpack')


def build_backpack():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved backpack')
    import_prop(SOURCE/'Props/backpack.json',backpack_material())


def build_stalls():
    """Refresh the two barn partitions without reimporting other trade goods."""
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved stalls')
    mat=unreal.load_asset(ROOT+'/M_TradeGoods')
    if not mat:raise RuntimeError('Missing accepted trade material')
    for name in ('short_rail','long_rail'):
        import_prop(SOURCE/('Props/'+name+'.json'),mat)


def straw_material(reimport=True):
    """reimport=False rebuilds the finish from the saved straw maps."""
    from holtburg_straw_material import build
    textures={}
    for channel in ('base','normal'):
        name='T_BarnStraw_'+channel
        if not reimport:
            textures[channel]=unreal.load_asset(ROOT+'/'+name)
            if not textures[channel]:raise RuntimeError('Missing straw '+channel)
            continue
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(SOURCE/('straw_'+channel+'.png')),destination_path=ROOT,
                              destination_name=name,automated=True,replace_existing=True,save=True).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=unreal.load_asset(ROOT+'/'+name)
        if not texture:raise RuntimeError('Missing straw '+channel)
        texture.set_editor_property('srgb',channel=='base')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP
                                   if channel=='normal' else unreal.TextureCompressionSettings.TC_DEFAULT)
        texture.set_editor_property('max_texture_size',1024)
        texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):raise RuntimeError('Save straw '+channel)
        textures[channel]=texture
    return save(build(SOURCE,textures,WEATHER['BarnStraw']),'BarnStraw')


def build_straw():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved straw')
    import_prop(SOURCE/'Props/hay.json',straw_material())


def trade_material(name,finish_code=''):
    import importlib
    import holtburg_trade_material
    build=importlib.reload(holtburg_trade_material).build
    return build(SOURCE,TAVERN,finish_code,WEATHER[name])


def fletching_material():
    return save(trade_material('FletchingForge',(SOURCE/'fletching.hlsl').read_text(encoding='ascii')),
                'FletchingForge')


def necklace_material():
    from import_shared_town_art import save_material
    return save_material(trade_material('Necklace',(SOURCE/'necklace.hlsl').read_text(encoding='ascii')),
                         ROOT+'/M_Necklace')


def build_fletching():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved fletching bench')
    import_prop(SOURCE/'Props/fletching_forge.json',fletching_material())


def build_braces():
    """Match the retained diagonal brace to the surrounding rough oak posts."""
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved brace material')
    brace_material()


def brace_material():
    maps=tavern_maps((('floor','Board_floor'),))
    return save(finish('KneeBrace',maps,SOURCE/'knee-brace.hlsl',model_space=True),'KneeBrace')


def surface_materials(maps):
    """The town wall panels and the shared timber and carved stone."""
    for kind in (6,7,8,9,10,14,26,27):
        save(finish('Panel_'+str(kind),maps,SOURCE/'surfaces.hlsl',kind),'Panel_'+str(kind))
    for name,shader,kind in [('Planks','timber.hlsl',0),('Joinery','timber.hlsl',1),
                             ('CarvedStone','carved-stone.hlsl',0)]:
        save(finish(name,maps,SOURCE/shader,kind),name)


def build_surfaces():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved materials')
    maps=tavern_maps((('floor','Board_floor'),('stone','Plaster')))
    from import_holtburg_barn_iron import build_materials as iron_materials
    iron_materials(SOURCE)
    surface_materials(maps)
    roof=material({'floor':maps['floor']},SOURCE/'roof.hlsl',0,roof_weather=True)
    saved=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(roof,ROOT+'/M_Roof')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Cannot save town roof')
    print('TOWN_SURFACES_IMPORT_COMPLETE')
    reeds={channel:unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Grocer/T_Thatch_'+channel)
           for channel in ('base','normal')}
    if not all(reeds.values()):raise RuntimeError('Missing accepted cottage thatch maps')
    candidate=material({'thatch':reeds},SOURCE/'thatch.hlsl',0,roof_weather=True)
    saved=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,ROOT+'/M_Thatch')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):raise RuntimeError('Thatch')


def build_props():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved meshes')
    task=unreal.AssetImportTask()
    for key,value in dict(filename=str(SOURCE/'merchant-painting-v1.png'),destination_path=ROOT,
                          destination_name='T_MerchantPainting',automated=True,replace_existing=True,save=True).items():
        task.set_editor_property(key,value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture=unreal.load_asset(ROOT+'/T_MerchantPainting')
    if not texture:raise RuntimeError('Painting texture import failed')
    texture.set_editor_property('max_texture_size',1024)
    texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    unreal.EditorAssetLibrary.save_loaded_asset(texture)
    mat=save(trade_material('TradeGoods'),'TradeGoods')
    finishes={'necklace':necklace_material(),'sleeping_mat':bedroll_material(),'hide_roll':cowhide_material(),
              'backpack':backpack_material(),'hay':straw_material(),
              'fletching_forge':fletching_material()}
    for path in sorted((SOURCE/'Props').glob('*.json')):
        import_prop(path,finishes.get(path.stem,mat))
    print('TOWN_PROPS_IMPORT_COMPLETE')


def build_smith():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved materials')
    smith_materials()


def smith_materials():
    maps=tavern_maps((('wall','Board_wall'),('floor','Board_floor'),('stone','Stone')))
    tavern=SOURCE.parent/'Tavern/study/tavern_surface.hlsl'
    code=tavern.read_text(encoding='ascii')+'\n'+(SOURCE/'smith-opening.hlsl').read_text(encoding='ascii')
    save(finish('SmithWalls',maps,None,1,model_space=True,shader_code=code),'SmithWalls')
    save(finish('ForgeStone',{'stone':maps['stone']},SOURCE/'forge-stone.hlsl'),'ForgeStone')


def build_stairs():
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved materials')
    stairs_material()


def stairs_material():
    maps=tavern_maps((('floor','Board_floor'),))
    return save(finish('StraightStairs',maps,SOURCE/'stairs-straight.hlsl',model_space=True),'StraightStairs')


def smith_boards_material():
    maps=tavern_maps((('floor','Board_floor'),))
    code=(SOURCE/'timber.hlsl').read_text(encoding='ascii')+'\n'+(SOURCE/'smith-boards.hlsl').read_text(encoding='ascii')
    return save(finish('SmithBoards',maps,None,model_space=True,shader_code=code),'SmithBoards')


def build_materials():
    """Rebuild every town remaster finish from the saved textures, leaving meshes, textures and
    presentation data untouched (#2770). The editor's save hook authors the tier sets (issue #4591)."""
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding saved materials')
    from import_holtburg_barn_iron import build_materials as iron_materials
    iron_materials(SOURCE,reimport=False)
    surface_materials(tavern_maps((('floor','Board_floor'),('stone','Plaster'))))
    smith_materials()
    stairs_material()
    brace_material()
    smith_boards_material()
    for build in (bedroll_material,cowhide_material,backpack_material,fletching_material,necklace_material):
        build()
    straw_material(reimport=False)
    save(trade_material('TradeGoods'),'TradeGoods')
    print('TOWN_MATERIALS_REBUILT')


def build_upper():
    """Fit the shared oak beam module to the smith's upper room."""
    import runpy
    from holtburg_tavern_source import validate as validate_tavern
    validate(SOURCE)
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved architecture')
    smith_boards_material()
    parts=runpy.run_path(str(SOURCE/'smith-upper.py'))['build'](validate_tavern())
    mat=unreal.load_asset(TAVERN+'/M_EaveFascia')
    if not mat:raise RuntimeError('Missing accepted bevelled oak material')
    mesh_tools=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,data in parts.items():
        asset_path=ROOT+'/SM_'+name
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']],mat,asset_path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:raise RuntimeError('Cannot create '+name)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        settings=unreal.StaticMeshReductionOptions()
        settings.set_editor_property('auto_compute_lod_screen_size',False)
        settings.set_editor_property('reduction_settings',[
            unreal.StaticMeshReductionSettings(percent_triangles=p,screen_size=s)
            for p,s in ((1,1),(.45,.24),(.16,.08))])
        if mesh_tools.set_lods(mesh,settings)<0 or mesh.get_num_lods()!=3:raise RuntimeError('LOD failure '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):raise RuntimeError('Cannot save '+name)
        print('SMITH_UPPER_SAVED',name,len(data['triangles'])//3)


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='props':build_props()
    elif len(sys.argv)>1 and sys.argv[1]=='bedroll':build_bedroll()
    elif len(sys.argv)>1 and sys.argv[1]=='cowhide':build_cowhide()
    elif len(sys.argv)>1 and sys.argv[1]=='backpack':build_backpack()
    elif len(sys.argv)>1 and sys.argv[1]=='stalls':build_stalls()
    elif len(sys.argv)>1 and sys.argv[1]=='straw':build_straw()
    elif len(sys.argv)>1 and sys.argv[1]=='fletching':build_fletching()
    elif len(sys.argv)>1 and sys.argv[1]=='braces':build_braces()
    elif len(sys.argv)>1 and sys.argv[1]=='smith':build_smith()
    elif len(sys.argv)>1 and sys.argv[1]=='stairs':build_stairs()
    elif len(sys.argv)>1 and sys.argv[1]=='upper':build_upper()
    elif len(sys.argv)>1 and sys.argv[1]=='materials':build_materials()
    else:build_surfaces()
