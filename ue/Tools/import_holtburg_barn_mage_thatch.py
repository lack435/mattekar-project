"""Bind layered barn and mage roofs to their existing Holtburg owners."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_grocer_source import validate as grocer_source
from holtburg_town_remaster_source import validate as town_source
from import_holtburg_grocer import configure_thatch_lods

ROOT = '/Game/Mattekar/Rendition/Holtburg'
ROOFS = (('barn', 'hall', 'Barn'), ('mage', 'east', 'Mage'))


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
    owners = {}
    for kind, owner, title in ROOFS:
        matches = [p for p in parts if p.get_editor_property('mesh') and
                   p.get_editor_property('mesh').get_name() == 'SM_Surround_' + owner]
        if len(matches) != 1:
            raise RuntimeError('Expected one roof owner: ' + kind)
        owners[kind] = matches[0]
    recipe = runpy.run_path(str(source / 'barn-mage-thatch.py'))['build']
    for kind, owner, title in ROOFS:
        prefix = ROOT + '/Town/Remaster/SM_' + title + 'Thatch_'
        geometry = recipe(grocer, kind)
        if sum(len(d['triangles']) // 3 for d in geometry.values()) > 61000:
            raise ValueError('Roof exceeds its fitted cottage budget: ' + kind)
        additions = []
        for role, data in geometry.items():
            path = prefix + role
            if len(data['vertices']) > 20000 or len(data['triangles']) > 90000:
                raise ValueError('Thatch part exceeds native import limits: ' + role)
            mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
                [unreal.LinearColor(*p) for p in data['colors']],
                [unreal.Vector2D(*p) for p in data['uvs']], ties if role == 'ridge_ties' else roof, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError('Cannot create roof: ' + path)
            configure_thatch_lods(mesh)
            if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
                raise RuntimeError('Cannot save roof: ' + path)
            additions.append(mesh)
        part = owners[kind]
        existing = [m for m in part.get_editor_property('additions')
                    if m and not m.get_path_name().startswith(prefix)]
        part.set_editor_property('additions', existing + additions)
        print('LAYERED_THATCH_SAVED', kind, len(additions), 'parts, four LODs')
    # Keep the source roof underbodies and every existing material/collision owner.
    asset.set_editor_property('parts', parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot bind barn and mage thatch')


if __name__ == '__main__':
    build()
