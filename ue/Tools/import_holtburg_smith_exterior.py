"""Fit the smith's exterior oak and bind it to its existing town owner."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_town_remaster_source import validate as town_source

ROOT = '/Game/Mattekar/Rendition/Holtburg'
MESH = ROOT + '/Town/Remaster/SM_SmithExterior'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved framing')
    source, tavern = town_source(), tavern_source()
    material = unreal.load_asset(ROOT + '/Tavern/M_EaveFascia')
    hidden = unreal.load_asset(ROOT + '/Grocer/M_Hidden')
    asset = unreal.load_asset(ROOT + '/Town/DA_Surrounds')
    if not all((material, hidden, asset)):
        raise RuntimeError('Missing accepted oak or town presentation dependencies')
    parts = list(asset.get_editor_property('parts'))
    matches = [p for p in parts if p.get_editor_property('mesh') and
               p.get_editor_property('mesh').get_name() == 'SM_Surround_armorer']
    if len(matches) != 1:
        raise RuntimeError('Expected one smith surround owner')
    data = runpy.run_path(str(source / 'smith-exterior.py'))['build'](tavern)
    if len(data['vertices']) > 10000 or len(data['triangles']) > 9000:
        raise ValueError('Smith exterior exceeds its 3000 triangle budget')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
        [unreal.LinearColor(*p) for p in data['colors']],
        [unreal.Vector2D(*p) for p in data['uvs']], material, MESH, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Cannot create smith framing')
    mesh.set_editor_property('generate_mesh_distance_field', True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [
        unreal.StaticMeshReductionSettings(percent_triangles=p, screen_size=s)
        for p, s in ((1, 1), (.5, .24), (.2, .08))]
    if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
        raise RuntimeError('Smith framing LOD generation failed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save smith framing')
    part = matches[0]
    additions = [m for m in part.get_editor_property('additions')
                 if m and m.get_path_name().split('.')[0] != MESH]
    additions.append(mesh)
    part.set_editor_property('additions', additions)
    # The smith's nine source sections are retained. Only the appended old
    # framing section is suppressed, with the new mesh in the same bundle.
    surfaces = [s for s in part.get_editor_property('surfaces')
                if s.get_editor_property('slot') != 9]
    surface = unreal.AcTavernSurface()
    surface.set_editor_property('slot', 9)
    surface.set_editor_property('material', hidden)
    surfaces.append(surface)
    part.set_editor_property('surfaces', surfaces)
    asset.set_editor_property('parts', parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot bind smith framing')
    print('SMITH_EXTERIOR_SAVED', len(data['triangles']) // 3, 'triangles')


if __name__ == '__main__':
    build()
