"""Save the dungeon frames and decks using the hall kit and log gate stock."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import drudge_citadel_materials as hall
import dungeon_lod
import import_drudge_citadel as kit
from material_graph_edit import require_no_play_session

SOURCE = hall.SOURCE.with_name('LoadTimber')
ROOT = hall.ROOT + 'LoadTimber/'
FRAMES = {'DEB': 'Corner', 'DEC': 'Knee', 'DED': 'Jamb'}
DECKS = {'0D6': 'Ramp', '9AB': 'Landing'}


def verify():
    record = json.loads((SOURCE / 'payload.json').read_text(encoding='ascii'))
    if record['schema'] != 'mattekar.load-timber.payload.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid load timber payload')
    files = [f'Meshes/{kind}{cut}.mesh.bin' for kind in (*FRAMES, *DECKS) for cut in range(3)]
    for name in files + ['deck.hlsl', 'frame.hlsl']:
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != record['files'][name]:
            raise ValueError('Load timber payload mismatch: ' + name)


def texture(path):
    asset = unreal.load_asset(path)
    if not asset:
        raise RuntimeError('Missing timber stock: ' + path)
    return asset


def build():
    require_no_play_session('Import dungeon timbers')
    verify()
    maps = {key: texture(hall.ROOT + 'Textures/T_' + Path(filename).stem.replace('-', '_'))
            for key, filename in {**hall.TEXTURES, **hall.PASSAGE_TEXTURES}.items()}
    log = '/Game/Mattekar/Rendition/WorldArt/LogPalisades/T_Log'
    frame_maps = dict(maps, LogColour=texture(log + 'Color'), LogGrain=texture(log + 'Normal'))
    report = {}
    for group, bindings, shader, family in (
            (FRAMES, frame_maps, SOURCE / 'frame.hlsl', 'Frame'),
            (DECKS, maps, ('stair_finish.hlsl', SOURCE / 'deck.hlsl'), 'Deck')):
        finish = hall.finish(bindings, overlay=shader, response=hall.weather.OAK)
        material = hall.save_material(finish, ROOT + 'M_' + family)
        for kind, label in group.items():
            for cut in range(3):
                name = label + str(cut)
                levels = kit.levels(kind + str(cut), SOURCE / 'Meshes')
                mesh = kit.lining(name, material, root=ROOT, authored=levels)
                report[name] = dungeon_lod.check(mesh)
    print('LOAD_TIMBER_VERIFIED', json.dumps(report))


if __name__ == '__main__':
    build()
