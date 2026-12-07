"""Import the self-contained authored alcove body with the shared earth finish."""
import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

import unreal

from import_earth_plaster_transition import EARTH, ROOT, mesh
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Alcove'


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.earth-alcove.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid earth alcove payload identity or license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Earth alcove payload mismatch: ' + name)
    return json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))


def build():
    require_no_play_session('Importing the closed earth alcove')
    row = payload()['Alcove']
    material = unreal.load_asset(EARTH + 'M_Earth')
    if not material:
        raise RuntimeError('The shared authored earth finish must be installed first')
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        asset = mesh('Alcove', row, {'Earth': material}, source=SOURCE, root=ROOT)
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('EARTH_ALCOVE_SAVED', [asset.get_num_triangles(i) for i in range(4)])
    return asset


if __name__ == '__main__':
    build()
