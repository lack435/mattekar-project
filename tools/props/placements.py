"""Where props stand, by the heritage of the town around them: a hint for a prop's ``heritage``.

A landblock takes the heritage whose signature lamps stand in it most (the interior light recipe's Aluvian and
Gharu'ndim lamps, and the Sho lanterns); a landblock with none (a dungeon, the wilds) is 'none'. It is a coarse
hint: a prop used in many towns shares one mesh, and the retail art (a Gharu'ndim brush motif) says more than a
count. Reads the world exports in ue/Content/AcAssets (interior cell statics and landblock objects).
"""
import collections
import json
from pathlib import Path

from tools.lighting.prefab_light_inventory import read_envcells, read_placements

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT / 'ue' / 'Content' / 'AcAssets'
RECIPE = ROOT / 'tools' / 'lighting' / 'interior_light_recipe.json'
SHO_LANTERNS = (0x0200033A, 0x02000337, 0x02000338)


def signature_lamps():
    recipe = json.loads(RECIPE.read_text(encoding='utf-8'))
    lamps = {int(lamp, 16): name for name, heritage in recipe['heritages'].items() for lamp in heritage['lamps']}
    lamps.update({lamp: 'sho' for lamp in SHO_LANTERNS})
    return lamps


def statics(assets=ASSETS):
    """(landblock, model) for every interior cell static and landblock object."""
    for word, _, _, _, _, _, cell_statics in read_envcells(assets / 'landblock_envcells.bin'):
        for model, _, _ in cell_statics:
            yield word, model
    for word, model, _, _ in read_placements(assets / 'landblock_objects.bin'):
        yield word, model


def by_heritage(models, assets=ASSETS):
    """model -> {heritage: placements}, most first, for the given models."""
    lamps = signature_lamps()
    rows = list(statics(assets))
    votes = collections.defaultdict(collections.Counter)
    for word, model in rows:
        if model in lamps:
            votes[word][lamps[model]] += 1
    heritage = {word: counts.most_common(1)[0][0] for word, counts in votes.items()}
    wanted = set(models)
    split = collections.defaultdict(collections.Counter)
    for word, model in rows:
        if model in wanted:
            split[model][heritage.get(word, 'none')] += 1
    return {model: dict(counts.most_common()) for model, counts in split.items()}
