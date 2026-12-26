"""Compose winter's resting cap (winter_cap_graph) onto the saved masters that carry it, outside PIE.

A later rebuild keeps the cap: the shared savers (import_cottage_props.promote, import_shared_town_art.
save_material) call ensure_cap, unless the builder composed one itself (winter_cap=...). This applies it
to the saved graphs in place. A master already composed is stripped and composed again, so a
retuned profile lands. Saving in the editor re-authors each master's surface tier set
(AcSurfaceTierSaveHook).
"""
import importlib
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import require_no_play_session

ROOT = '/Game/Mattekar/Rendition/Holtburg/'
WORLD = '/Game/Mattekar/Rendition/WorldArt/'
SHO = WORLD + 'Sho/'
GHARUNDIM = WORLD + 'Gharundim/'
CAPS = {
    ROOT + 'Tavern/M_Roof': 'shingle',
    ROOT + 'Town/Remaster/M_Roof': 'painted_shingle',
    ROOT + 'Town/Remaster/M_Thatch': 'thatch',
    ROOT + 'Grocer/M_Thatch': 'thatch',
    # Thin ledge caps: the deck rails, the eave fascia (which also boards the shop signs) and the well.
    ROOT + 'Tavern/M_Balcony': 'ledge',
    ROOT + 'Tavern/M_EaveFascia': 'ledge',
    ROOT + 'Fixtures/M_Well': 'ledge',
    # The tile, its eaves and the thatch every Sho building shares (#9590), and the baked far models that replace
    # them: a bake holds its walls too, which the cap's slope leaves bare.
    SHO + 'Smith/M_roof': 'shingle_and_walls',
    SHO + 'Smith/M_eaves': 'shingle_and_walls',
    SHO + 'Fletcher/M_bamboo': 'thatch_and_walls',
    **{SHO + building + '/Distant/M_' + bake: 'shingle_and_walls' for building, bake in (
        ('Arcanum', 'ArcanumExterior'), ('ArcanumB', 'ArcanumBExterior'), ('BlackSwan', 'BlackSwanExterior'),
        ('BlackSwan', 'BlackSwanRoof'), ('Fletcher', 'FletcherExterior'), ('Grocer', 'GrocerExterior'),
        ('Grocer', 'GrocerRoofLower'), ('Inn', 'InnExterior'), ('Jeweler', 'JewelerExterior'),
        ('Jeweler', 'JewelerRoof'), ('Scribe', 'ScribeExterior'), ('Smith', 'SmithExterior'),
        ('Tower', 'TowerExterior'), ('Tower', 'TowerRoofUpper'), ('Trader', 'TraderExterior'))},
    # The rest of the roofs (#9590): the tower houses' slate, the arcanum's straw, the sanctuary's stone roof and the
    # forts' shingle, decks and wall tops.
    ROOT + 'Town/TowerHouse/M_slate': 'shingle_and_walls',
    ROOT + 'Arcanum/M_straw': 'thatch',
    ROOT + 'Town/Sanctuary/M_Shell': 'shingle_and_walls',
    WORLD + 'LytelthorpeLogCottage/M_GreenThatch': 'thatch',
    WORLD + 'CragstoneStructures/Coastal/M_Roof': 'shingle_and_walls',
    # Not M_fort_1 and M_fort_7, a wall's footing and bank: nothing in them looks up but the beds of their stones.
    WORLD + 'SharedFortifications/M_fort_0': 'open_masonry',
    WORLD + 'SharedFortifications/M_fort_4': 'open_masonry',
    WORLD + 'SharedFortifications/M_fort_2': 'open_roof_and_walls',
    WORLD + 'CastleFortifications/M_fort_8': 'open_masonry',
    WORLD + 'CastleFortifications/M_fort_9': 'open_roof_and_walls',
    # Gharu'ndim clay, dome tile and canopy cloth, the roof decks and wall tops beside them, and the baked far models.
    GHARUNDIM + 'Bazaar/M_roof_clay': 'open_roof_and_walls',
    GHARUNDIM + 'Bazaar/M_green': 'open_roof_and_walls',
    GHARUNDIM + 'TowerHouse25E6/M_clay': 'open_roof_and_walls',
    **{GHARUNDIM + finish: 'shingle_and_walls' for finish in (
        # The tile along the edges of the bazaar's roofs, and the boards of open decks. A room's ceiling wears the
        # boards too, but no snow value (#9646).
        'Bazaar/M_roofline_ceramic',
        'Bazaar/M_native_timber',
        'Bazaar/M_dome_tile', 'Bazaar/M_terracotta', 'Bazaar/M_roof_lime', 'Bazaar/M_roofline_cap',
        'BazaarInterior/M_exterior_stone', 'BazaarInterior/M_exterior_plaster',
        'Terrace/M_plaster', 'Terrace/M_coping_cap',
        'Bazaar/Distant/M_Arcade36F', 'Bazaar/Distant/M_Arcade370', 'Bazaar/Distant/M_Arcade371',
        'Bazaar/Distant/M_BazaarExterior', 'Terrace/Distant/M_TerraceExterior')},
    GHARUNDIM + 'BuildingF38/M_canopy_roof': 'shingle',
}


def ensure_cap(mat, path):
    """Compose the cap CAPS names for path onto a finished candidate that does not carry one yet."""
    if path in CAPS:
        import winter_cap_graph as graph
        if not graph.is_composed(mat):
            graph.compose_winter_cap(mat, CAPS[path])


def apply(caps=CAPS):
    require_no_play_session('Composing winter caps')
    import surface_weather_graph
    importlib.reload(surface_weather_graph)
    graph = importlib.reload(importlib.import_module('winter_cap_graph'))
    for path, profile in caps.items():
        mat = unreal.load_asset(path)
        if not isinstance(mat, unreal.Material):
            raise RuntimeError('Not a saved master: ' + path)
        if graph.is_composed(mat):
            graph.strip_winter_cap(mat)
            if graph.is_composed(mat):
                raise RuntimeError('Winter cap did not strip from ' + path)
        graph.compose_winter_cap(mat, profile)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError('Winter cap shader failed on ' + path + ': ' + str(errors))
        if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
            raise RuntimeError('Cannot save ' + path)
        print('WINTER_CAP_SAVED', path, profile)


if __name__ == '__main__':
    apply()
