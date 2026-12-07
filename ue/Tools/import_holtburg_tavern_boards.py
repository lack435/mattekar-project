"""Save one reduced board family outside PIE, without the audition stack."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
from preview_holtburg_tavern_patch import material
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def build(family):
    if family not in ('floor', 'wall'):
        raise ValueError('Choose floor or wall')
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing board assets')
    source = validate()
    geometry = json.loads((source/'relief.json').read_text(encoding='ascii'))
    meshes = {name: data for name, data in geometry.items() if name.startswith(family+'_')}
    if len(meshes) != 8 or any(len(data['triangles'])//3 > 100 for data in meshes.values()):
        raise ValueError('Expected eight runtime boards with at most 100 triangles each')
    textures = {}
    for channel in ('base', 'normal', 'orm'):
        name = 'T_Board_'+family+'_'+channel
        task = unreal.AssetImportTask()
        for key, value in dict(filename=str(source/'maps/study'/f'{family}_{channel}.png'),
                               destination_path=ROOT, destination_name=name,
                               automated=True, replace_existing=True, save=False,
                               factory=unreal.TextureFactory()).items():
            task.set_editor_property(key, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT+'/'+name)
        if not texture:
            raise RuntimeError('Board texture import failed: '+name)
        texture.set_editor_property('srgb', channel == 'base')
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT
                                    if channel == 'base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        texture.set_editor_property('never_stream', False)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Board texture save failed: '+name)
        textures[channel] = texture
    # All branches receive the same family maps. This builds a single-family
    # material without importing the other audition textures or materials.
    transient = material({key: textures for key in ('floor', 'wall', 'stone')},
                         source/'study/relief_surface.hlsl', 0)
    exempt(transient, 'interior')  # The rooms' floor and wall boards.
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(
        transient, ROOT+'/M_Board_'+family)
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Board material save failed')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, data in meshes.items():
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*c) for c in data['colors']],
            [unreal.Vector2D(*uv) for uv in data['uvs']], saved, ROOT+'/SM_Board_'+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Board mesh creation failed: '+name)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction, screen in ((1.0, 1.0), (.4, .15), (.12, .04)):
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
            raise RuntimeError('Board LOD generation failed: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Board mesh save failed: '+name)
    print('TAVERN_BOARDS_SAVED', family, len(meshes), 'meshes; 100 triangles each; three LODs')


if __name__ == '__main__':
    build(sys.argv[1])
