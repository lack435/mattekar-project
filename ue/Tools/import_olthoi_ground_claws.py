"""Rebuild the placed Olthoi ground claws from the accepted cuticle and four authored tiers."""
import hashlib
import json
from pathlib import Path
import runpy
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote
from material_graph_edit import require_no_play_session
from material_weather_intent import exempt
from olthoi_fixture_mesh import save_part

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGroundClaws'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGroundClaws/'


def build():
    require_no_play_session('Saving the Olthoi ground claws')
    record = json.loads((SOURCE / 'payload.json').read_bytes())
    if record['schema'] != 'mattekar.olthoi-ground-claws.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid Olthoi ground claw payload')
    for name in ('claws.mesh.json', 'finish.py'):
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != record['files'][name]:
            raise ValueError('Claw payload mismatch: ' + name)
    levels = json.loads((SOURCE / 'claws.mesh.json').read_bytes())
    if len(levels) != 4:
        raise ValueError('The claw cluster requires four authored levels')
    finish = runpy.run_path(str(SOURCE / 'finish.py'))['create']()
    material = promote(exempt(finish, 'interior'), ROOT + 'M_cuticle')
    save_part(ROOT, 'claws', levels, material, distance_field=True)


if __name__ == '__main__':
    build()
