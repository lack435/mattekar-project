"""Build a bounded saved roof from the public authored payload, outside PIE."""
from pathlib import Path
import importlib
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
import holtburg_tavern_exterior_geometry
from preview_holtburg_tavern_patch import material
from authored_roof_weather import OAK
from holtburg_texture_settings import configure as configure_texture

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'
MAX_ROOF_TRIANGLES = 15000


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before building saved tavern assets')
    source = validate()
    geometry = importlib.reload(holtburg_tavern_exterior_geometry)
    data = geometry.roof(source)
    triangles = len(data['triangles']) // 3
    if triangles > MAX_ROOF_TRIANGLES:
        raise ValueError(f'Roof has {triangles} triangles; budget is {MAX_ROOF_TRIANGLES}')
    maps = {}
    for channel, filename in (('base','shingle-albedo-v1.png'),('normal','shingle-normal-v1.png')):
        task = unreal.AssetImportTask()
        for key,value in dict(filename=str(source/'maps/roof'/filename), destination_path=ROOT,
                              destination_name='T_Roof_'+channel, automated=True, replace_existing=True,
                              save=False, factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT+'/T_Roof_'+channel)
        if not texture:
            raise RuntimeError('Roof texture import failed: '+channel)
        configure_texture(texture, channel == 'base')
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Roof texture save failed')
        maps[channel] = texture
    # Complete the small graph while transient, then publish it once. This avoids
    # repeatedly recompiling a loaded production graph in intermediate states.
    transient = material({'floor':maps},source/'roof/roof.hlsl',0,roof_weather=True)
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(transient,ROOT+'/M_Roof')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Roof material promotion failed')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
        [unreal.LinearColor(*c) for c in data['colors']],
        [unreal.Vector2D(*uv) for uv in data['uvs']],saved,ROOT+'/SM_Roof', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Roof mesh import failed')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    for fraction, screen in ((1.0,1.0),(.5,.45),(.2,.20),(.08,.08)):
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = fraction
        setting.screen_size = screen
        settings.append(setting)
    options.reduction_settings = settings
    if editor.set_lods(mesh,options) < 0 or mesh.get_num_lods() != 4:
        raise RuntimeError('Roof LOD generation failed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Roof save failed')
    print('TAVERN_ROOF_SAVED',triangles,'LOD0 triangles; one material section; four LODs')
    build_fascia(source)


def fascia_material(source):
    """Save M_EaveFascia alone, keeping the meshes that bind it."""
    maps = {channel: unreal.load_asset(ROOT+'/T_Board_wall_'+channel)
            for channel in ('base','normal')}
    if not all(maps.values()):
        raise RuntimeError('Import saved wall-board textures before the fascia')
    transient = material({'floor':maps},source/'eave/fascia.hlsl',0,exterior_weather={'response':OAK})
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(transient,ROOT+'/M_EaveFascia')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Fascia material save failed')
    return saved


def build_fascia(source):
    """Save the accepted 252-triangle fascia through the normal roof import."""
    data = holtburg_tavern_exterior_geometry.fascia(source)
    saved = fascia_material(source)
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
        [unreal.LinearColor(*c) for c in data['colors']],
        [unreal.Vector2D(*uv) for uv in data['uvs']],saved,ROOT+'/SM_EaveFascia', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Fascia mesh creation failed')
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    for fraction, screen in ((1.0,1.0),(.5,.15),(.25,.05)):
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = fraction
        setting.screen_size = screen
        settings.append(setting)
    options.reduction_settings = settings
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if editor.set_lods(mesh,options) < 0 or mesh.get_num_lods() != 3:
        raise RuntimeError('Fascia LOD generation failed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Fascia mesh save failed')
    print('TAVERN_FASCIA_SAVED',len(data['triangles'])//3,'triangles; one batch')


if __name__ == '__main__':
    build()
