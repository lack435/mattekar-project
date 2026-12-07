"""Build saved architectural pieces from the approved dimensional recipes."""
import importlib
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
import holtburg_tavern_architecture

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing architecture')
    rows = importlib.reload(holtburg_tavern_architecture).batches(validate())
    # Validate the entire batch before creating assets.
    materials = {name: unreal.load_asset(ROOT+'/M_'+name) for _, name, *_ in rows}
    materials['Gable_0'] = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_TavernGable')
    missing = [name for name, material in materials.items() if not material]
    if missing:
        raise RuntimeError('Import material batches first: '+', '.join(missing))
    if any(len(data['triangles'])//3 > 15000 for _, _, _, data, _, _ in rows):
        raise ValueError('An architecture piece exceeds 15000 triangles')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, role, _, data, _, _ in rows:
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*c) for c in data['colors']],
            [unreal.Vector2D(*uv) for uv in data['uvs']], materials[role], ROOT+'/SM_'+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Mesh creation failed: '+name)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction, screen in ((1.0, 1.0), (.5, .2), (.2, .07)):
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
            raise RuntimeError('LOD generation failed: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Mesh save failed: '+name)
        print('TAVERN_ARCHITECTURE_SAVED', name, len(data['triangles'])//3)


if __name__ == '__main__':
    build()
