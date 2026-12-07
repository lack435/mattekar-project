"""Validate saved wall-art dependencies, ownership and presentation-only collision."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_wall_decor_source import validate as validate_source
from holtburg_wall_decor_placement import PLACEMENTS, PLACEMENT_ASSETS

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor'


def validate():
    validate_source()
    data = unreal.load_asset(ROOT + '/DA_WallDecor')
    tavern = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/DA_Tavern')
    if not data or not tavern:
        raise RuntimeError('Missing native tavern presentation')
    owners = [p.get_editor_property('center') for p in tavern.get_editor_property('parts')
              if not p.get_editor_property('exterior')]
    lights = 0
    for part in data.get_editor_property('parts'):
        if not any(part.get_editor_property('center').equals(center) for center in owners):
            raise RuntimeError('Decoration room has no native tavern owner')
        lights += len(part.get_editor_property('torch_locations'))
        for piece in part.get_editor_property('pieces'):
            if piece.get_editor_property('camera_collision') or not piece.get_editor_property('transforms'):
                raise RuntimeError('Decoration must be placed and collision-free')
            mesh = piece.get_editor_property('mesh')
            if not mesh or mesh.get_num_lods() != 3:
                raise RuntimeError('Decoration mesh or distance LODs missing')
    if lights != sum(PLACEMENT_ASSETS.get(name, name) == 'torch' for name in PLACEMENTS):
        raise RuntimeError('Saved torch lighting is incomplete')
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                    include_hard_package_references=True)
    pending = [ROOT + '/DA_WallDecor']
    checked = set()
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or not path.startswith('/Game/'):
            continue
        if not path.startswith(ROOT + '/'):
            raise RuntimeError('Wall decoration dependency outside promoted payload: ' + path)
        if not unreal.load_asset(path):
            raise RuntimeError('Missing saved dependency: ' + path)
        checked.add(path)
        pending.extend(str(p) for p in registry.get_dependencies(path, options))
    print('WALL_DECOR_VALIDATED', len(checked), 'self-contained packages;', lights, 'torches')


if __name__ == '__main__':
    validate()
