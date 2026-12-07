"""Assemble saved tavern parts into the native streamed presentation asset."""
import importlib
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import holtburg_tavern_exterior_geometry
import holtburg_tavern_architecture
import holtburg_tavern_surface_bindings
from holtburg_tavern_board_placements import placements
from holtburg_tavern_source import validate

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def transform(position=(0, 0, 0), yaw=0, scale=(1, 1, 1), wall=False):
    # The approved comparison frame has source yaw +90 degrees.
    x, y, z = position
    return unreal.Transform(location=unreal.Vector(y, -x, z),
                            rotation=unreal.Rotator(yaw=yaw-90, roll=90 if wall else 0),
                            scale=unreal.Vector(*scale))


def piece(name, transforms):
    mesh = unreal.load_asset(ROOT+'/'+name)
    if not mesh:
        raise RuntimeError('Import the saved asset first: '+name)
    result = unreal.AcTavernPiece()
    result.set_editor_property('mesh', mesh)
    result.set_editor_property('transforms', transforms)
    # The saved render mesh answers camera queries itself (complex-as-simple,
    # two-sided); the camera must not pass inside authored surfaces that extend
    # beyond the retail shell.
    result.set_editor_property('camera_collision', True)
    return result


def part(center, pieces, exterior=False, surfaces=None):
    result = unreal.AcTavernPart()
    result.set_editor_property('exterior', exterior)
    result.set_editor_property('center', unreal.Vector(*center))
    result.set_editor_property('pieces', pieces)
    bindings = []
    for slot, name in (surfaces or {}).items():
        if exterior and name == 'ExteriorPlaster':
            layout = 'Gable' if slot == 4 else 'Panel'
            material = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_'+layout)
        else:
            material = unreal.load_asset(ROOT+'/M_'+name)
        if not material:
            raise RuntimeError('Import the saved material first: '+name)
        binding = unreal.AcTavernSurface()
        binding.set_editor_property('slot', slot)
        binding.set_editor_property('material', material)
        bindings.append(binding)
    result.set_editor_property('surfaces', bindings)
    return result


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before assembling the saved presentation')
    source = validate()
    geometry = importlib.reload(holtburg_tavern_exterior_geometry)
    exterior = [piece('SM_Roof', [transform()]), piece('SM_EaveFascia', [transform()])]
    for i, (_, position, yaw) in enumerate(geometry.balcony(source)):
        exterior.append(piece(f'SM_Balcony_{i}', [transform(position, yaw)]))
    additions = {None: exterior}
    architecture = importlib.reload(holtburg_tavern_architecture)
    for name, _, owner, _, position, yaw in architecture.batches(source):
        additions.setdefault(owner, []).append(piece('SM_'+name, [transform(position, yaw)]))
    # The three main floor cells own their nearest boards. The rear room owns
    # its wall cladding. Runtime visibility and lighting follow those cells.
    centers = [(-600, 0, 450), (0, 0, 155), (650, 0, 450), (-205, -787.5, 155)]
    groups = [{} for _ in centers]
    for key, entries in placements().items():
        for position, yaw, scale, wall in entries:
            midpoint = position[0]+scale[1]*140
            owner = 3 if wall else (0 if midpoint < -250 else 2 if midpoint > 250 else 1)
            groups[owner].setdefault(key, []).append(transform(position, yaw, scale, wall))
    for center, group in zip(centers, groups):
        additions.setdefault(center, []).extend(piece('SM_Board_'+key, instances) for key, instances in group.items())
    exterior_slots = {0: 'Exterior_1', 2: 'Exterior_0', 3: 'ExteriorPlaster',
                      4: 'ExteriorPlaster', 5: 'Exterior_5', 6: 'ExteriorPlaster', 7: 'Exterior_6'}
    parts = [part((0, 0, 0), additions.pop(None), True, exterior_slots)]
    bindings = importlib.reload(holtburg_tavern_surface_bindings)
    for row in bindings.rows():
        parts.append(part(row['center'], additions.pop(row['center'], []), surfaces=row['slots']))
    if additions:
        raise RuntimeError('Architecture has no matching room owner: '+str(list(additions)))
    asset = unreal.load_asset(ROOT+'/DA_Tavern')
    if not asset:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', unreal.AcTavernPresentation)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'DA_Tavern', ROOT, unreal.AcTavernPresentation, factory)
    if not asset:
        raise RuntimeError('Presentation asset creation failed')
    asset.set_editor_property('parts', parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Presentation asset save failed')
    print('TAVERN_PRESENTATION_SAVED', len(parts), 'owned parts')


if __name__ == '__main__':
    build()
