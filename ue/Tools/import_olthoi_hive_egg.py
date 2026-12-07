"""Rebuild the placed Olthoi hive egg from its public, centimetre-scale payload."""
import hashlib
import json
from pathlib import Path
import runpy
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote
from olthoi_fixture_mesh import save_part
from material_graph_edit import require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveEgg'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveEgg/'
ROLES = ('chitin', 'brood', 'lining', 'gel', 'mucus')


def read_payload():
    record = json.loads((SOURCE / 'payload.json').read_bytes())
    if record['schema'] != 'mattekar.olthoi-hive-egg.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid Olthoi hive egg payload')
    for name in ('egg.mesh.json', 'finishes.py', 'motion.py'):
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != record['files'][name]:
            raise ValueError('Olthoi egg payload mismatch: ' + name)
    parts = json.loads((SOURCE / 'egg.mesh.json').read_bytes())
    if set(parts) != set(ROLES) or any(len(levels) != 4 for levels in parts.values()):
        raise ValueError('The egg needs five parts with four authored levels each')
    return parts


def build():
    require_no_play_session('Saving the Olthoi hive egg')
    parts = read_payload()
    finishes = runpy.run_path(str(SOURCE / 'finishes.py'))
    motion = runpy.run_path(str(SOURCE / 'motion.py'))
    for role in ROLES:
        candidate = (motion['mucus_material']() if role == 'mucus'
                     else finishes['create'](role, motion['animate_brood']))
        material = promote(exempt(candidate, 'interior'), ROOT + 'M_' + role)
        save_part(ROOT, role, parts[role], material, distance_field=role == 'chitin')


if __name__ == '__main__':
    build()
