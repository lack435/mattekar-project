"""Fit the grocer's layered reeds to the fletcher's retained roof underbody."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_grocer_source import validate as grocer_source
from holtburg_town_remaster_source import validate as town_source
from import_holtburg_grocer import configure_thatch_lods

ROOT = '/Game/Mattekar/Rendition/Holtburg'
PREFIX = ROOT + '/Town/Remaster/SM_FletcherThatch_'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved thatch')
    source, grocer = town_source(), grocer_source()
    roof = unreal.load_asset(ROOT + '/Grocer/M_Thatch')
    ties = unreal.load_asset(ROOT + '/Tavern/M_EaveFascia')
    asset = unreal.load_asset(ROOT + '/Town/DA_Surrounds')
    if not all((roof, ties, asset)):
        raise RuntimeError('Missing accepted thatch or town presentation dependencies')
    parts = list(asset.get_editor_property('parts'))
    matches = [p for p in parts if p.get_editor_property('mesh') and
               p.get_editor_property('mesh').get_name() == 'SM_Surround_cottage']
    if len(matches) != 1:
        raise RuntimeError('Expected one fletcher surround owner')
    geometry = runpy.run_path(str(source / 'fletcher-thatch.py'))['build'](grocer)
    if sum(len(d['triangles']) // 3 for d in geometry.values()) > 61000:
        raise ValueError('Fletcher thatch exceeds its fitted cottage roof budget')
    additions = []
    for role, data in geometry.items():
        path = PREFIX + role
        if len(data['vertices']) > 20000 or len(data['triangles']) > 90000:
            raise ValueError('Thatch part exceeds native import limits: ' + role)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*p) for p in data['colors']],
            [unreal.Vector2D(*p) for p in data['uvs']], ties if role == 'ridge_ties' else roof, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot create fletcher thatch: ' + role)
        configure_thatch_lods(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save fletcher thatch: ' + role)
        additions.append(mesh)
    part = matches[0]
    # Retain the roof underbody to close the deep soffit against the old walls.
    # Existing source surfaces, collision and the rough sills stay with their owner.
    existing = [m for m in part.get_editor_property('additions')
                if m and not m.get_path_name().startswith(PREFIX)]
    part.set_editor_property('additions', existing + additions)
    asset.set_editor_property('parts', parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot bind fletcher thatch')
    print('FLETCHER_THATCH_SAVED', len(additions), 'parts, four LODs, retained roof underbody')


if __name__ == '__main__':
    build()
