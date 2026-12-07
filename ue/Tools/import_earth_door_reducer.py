"""Import the accepted public earth reducer without the private authoring checkout."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_earth_plaster_transition import EARTH, mesh
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/DoorReducer'
ROOT = EARTH + 'DoorReducer/'


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.earth-door-reducer.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid earth reducer payload identity or license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Earth reducer payload mismatch: ' + name)
    return json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Importing the earth doorway reducer')
    rows = payload()
    material = unreal.load_asset(EARTH + 'M_Earth')
    if not material or set(rows) != {'Part'+str(part) for part in range(5)} | {'Part0Earth'}:
        raise RuntimeError('The shared earth material, five source pieces and earth mouth are required')
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        assets = {name: mesh(name, row, {'Earth': material}, source=SOURCE, root=ROOT)
                  for name, row in rows.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('EARTH_REDUCER_SAVED', {name: [asset.get_num_triangles(level) for level in range(4)]
                                 for name, asset in assets.items()})
    return assets


if __name__ == '__main__':
    build()
