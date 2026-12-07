"""Import the accepted public lower earth crossing boundary kit without the private authoring checkout."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_earth_plaster_transition import EARTH, mesh
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/LowerCrossing'
ROOT = EARTH + 'LowerCrossing/'


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.earth-lower-crossing.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid earth crossing payload identity or license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Earth crossing payload mismatch: ' + name)
    return json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Importing the lower earth crossing boundaries')
    rows = payload()
    material = unreal.load_asset(EARTH + 'M_Earth')
    cut = unreal.load_asset(EARTH + 'CutEarth/M_CutEarth')
    if not cut or not material or set(rows) != {'AlcoveEarth', 'NativeMouth'}:
        raise RuntimeError('The shared earth finish and two new boundary pieces are required')
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        assets = {name: mesh(name, row, {'Earth': material, 'CutEarth': cut}, source=SOURCE, root=ROOT)
                  for name, row in rows.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('EARTH_LOWER_CROSSING_SAVED', {name: [asset.get_num_triangles(level) for level in range(4)]
                                  for name, asset in assets.items()})
    return assets


if __name__ == '__main__':
    build()
