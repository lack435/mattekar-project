"""Rebuild the torn cloth and hide hangings from public SourceArt with PIE stopped."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hanging_cloth_motion
import rigid_world_art
from import_rail_furnishings import import_map
from outdoor_sky_share import share_sky
from tools.world_art import temperate_tree_catalog as trees

ROOT = '/Game/Mattekar/Rendition/WorldArt/TornHangings'
SOURCE = trees.SOURCE.with_name('TornHangings')
# Axe hides are cut from their own painted sheet. The other cloths share one.
PENNONS = ('ochre-pennon', 'split-pennon')
# Great standards that only the server plants. AcAuthoredPropCatalog names them, so no catalog lists them.
GREAT = ('great-hand', 'great-web', 'great-flame')
BLIGHT = 'blight-standard'


def hang(node, bindings):
    hanging_cloth_motion.hang(bindings['P'].get_outer(), bindings, building=True)
    return ''


def gild(node, bindings):
    for name in ('OldBrass', 'FootStone', 'FootStoneRelief'):
        skin = import_map(ROOT, SOURCE, 'T_' + name, unreal.TextureCompressionSettings.TC_BC7, name != 'FootStoneRelief')
        paint = node(unreal.MaterialExpressionTextureObject)
        paint.set_editor_property('texture', skin)
        bindings[name] = paint
    finishes = ''.join((SOURCE / name).read_text(encoding='ascii') for name in ('brass.hlsl', 'stone.hlsl'))
    return hang(node, bindings) + 'const float BrassCode = 15;\n' + finishes


def build_pennons():
    paint = import_map(ROOT, SOURCE, 'T_AxePelt', unreal.TextureCompressionSettings.TC_BC7, True)
    finish = rigid_world_art.material(ROOT, SOURCE / 'axe-pelt.hlsl', devices=paint, master='M_AxePennon',
                                      finish=hang, cutout=True, metal=True)
    for asset in PENNONS:
        rigid_world_art.install(asset, finish, ROOT, SOURCE)


def import_blight_paint(name):
    return import_map(ROOT, SOURCE, 'T_Blight' + name, unreal.TextureCompressionSettings.TC_BC7, True)


def skin(node, bindings):
    for name in ('Sinew', 'Amber', 'Shell'):
        paint = node(unreal.MaterialExpressionTextureObject)
        paint.set_editor_property('texture', import_blight_paint(name))
        bindings[name + 'Map'] = paint
    hanging_cloth_motion.hang(bindings['P'].get_outer(), bindings)
    return ''


def build_blight():
    finish = rigid_world_art.material(ROOT, SOURCE / 'blight.hlsl', devices=import_blight_paint('Banner'),
                                      master='M_BlightStandard', finish=skin, cutout=True, motion=share_sky)
    rigid_world_art.install(BLIGHT, finish, ROOT, SOURCE)


def build():
    cloths = {key: asset for key, asset in trees.TORN_HANGINGS.items() if asset not in PENNONS}
    rigid_world_art.build('TornHangings', 'fibre.hlsl', cloths, finish=gild, metal=True,
                          motion=share_sky)
    for asset in GREAT:
        rigid_world_art.install(asset, unreal.load_asset(ROOT + '/M_TornHangings'), ROOT, SOURCE)
    build_pennons()
    build_blight()


if __name__ == '__main__':
    build()
