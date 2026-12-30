"""Add or refresh the seasonal vegetation response on saved masters (ADR 0062).

Run in a running editor outside PIE (the save hook then refreshes each master's surface tier set):
    py <repo>/ue/Tools/apply_winter_vegetation.py
Append --trees to refresh Spring crowns and Winter tree responses without saving bushes or ferns.
Append --broadleaf to limit the refresh to deciduous masters.
Append --ferns to refresh only the fern masters.
Append --only=<asset>[,<asset>] to refresh just those masters by catalog key (temperate-wetland-leaves).
It patches the saved graphs in place, so everything else in them is unchanged; a full re-import through each
master's importer adds the same response.
"""
import importlib
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import material_graph_edit
import seasonal_vegetation_material as winter
import temperate_broadleaf_material

# The editor keeps imported modules: pick up an edited response on a re-run.
winter = importlib.reload(winter)
temperate_broadleaf_material = importlib.reload(temperate_broadleaf_material)

ROOT = '/Game/Mattekar/Rendition/WorldArt/'
MASTERS = (
    ('SnowTrees/M_DarkmossFir', 'darkmoss-fir'),
    ('TemperateCorner/M_PerkyTieredFir', 'temperate-perky-tiered-fir'),
    ('TemperateCorner/M_PerkyGreenFir', 'temperate-perky-green-fir'),
    ('TemperateCorner/M_PerkySapling', 'temperate-perky-sapling'),
    ('TemperateCorner/M_PerkyLargeSapling', 'temperate-perky-large-sapling'),
    ('TemperateCorner/M_PerkyBlueFir', 'temperate-perky-blue-fir'),
    ('TemperateCorner/M_WeatheredOchreFir', 'temperate-weathered-ochre-fir'),
    ('TemperateCorner/M_HangingGreatFir', 'temperate-hanging-great-fir'),
    ('TemperateCorner/M_PerkyTallFir', 'temperate-perky-tall-fir'),
    ('TemperateCorner/M_PerkyGiantFir', 'temperate-perky-giant-fir'),
    ('TemperateCorner/M_StandPerkyGreenFir', 'temperate-perky-green-fir'),
    ('TemperateCorner/M_StandPerkyBlueFir', 'temperate-perky-blue-fir'),
    ('TemperateCorner/M_StandWeatheredOchreFir', 'temperate-weathered-ochre-fir'),
    ('JungleCanopy/M_JungleCanopy', 'jungle-canopy'),
    ('RedGiants/M_RedGiants', 'red-spire'),
    ('TemperateCorner/M_BentEvergreenLeaves', 'temperate-bent-evergreen-leaves'),
    ('TemperateBroadleaf/M_TemperateBroadleaf', 'temperate-wind-broadleaf'),
    ('TemperateCorner/M_WoodlandBroadleafTree', 'temperate-woodland-broadleaf-tree'),
    ('TemperateCorner/M_OpenBroadleafTree', 'temperate-open-broadleaf-tree'),
    ('TemperateCorner/M_WideBroadleafTree', 'temperate-wide-broadleaf-tree'),
    ('TemperateCorner/M_RoundBroadleafTree', 'temperate-round-broadleaf-tree'),
    ('TemperateCorner/M_ColumnarBroadleafTree', 'temperate-columnar-broadleaf-tree'),
    ('TemperateCorner/M_AcademyUprightBroadleafTree', 'academy-upright-broadleaf-tree'),
    ('TemperateCorner/M_temperate_twin_trunk_broadleaf', 'temperate-twin-trunk-broadleaf'),
    ('TemperateCorner/M_temperate_small_twin_broadleaf', 'temperate-small-twin-broadleaf'),
    ('TemperateCorner/M_temperate_marae_broadleaf', 'temperate-marae-broadleaf'),
    ('TemperateCorner/M_temperate_forked_weeping_tree', 'temperate-forked-weeping-tree'),
    ('TemperateCorner/M_temperate_green_birch', 'temperate-green-birch'),
    ('TemperateCorner/M_temperate_autumn_birch', 'temperate-autumn-birch'),
    ('TemperateCorner/M_SwampYellowLeaves', 'temperate-wetland-leaves'),
    ('TemperateCorner/M_SwampGreenSprayLeaves', 'temperate-wetland-leaves'),
    ('TemperateCorner/M_SwampYellowSprayLeaves', 'temperate-wetland-leaves'),
    ('TemperateCorner/M_WaterOvalSprayLeaves', 'temperate-wetland-leaves'),
    ('TallForks/M_ForkLeaves', 'temperate-wetland-leaves'),
    ('TallForks/M_RedBoleSprayLeaves', 'temperate-wetland-leaves'),
    ('TemperateCorner/M_SwampYellowBark', 'temperate-wetland-bark'),
    ('TemperateCorner/M_SwampLargeGreenBark', 'temperate-wetland-bark'),
    ('TallForks/M_RiverForkBark', 'temperate-wetland-bark'),
    ('TallForks/M_HighFanBark', 'temperate-wetland-bark'),
    ('TallForks/M_RedBole', 'temperate-wetland-bark'),
    ('TemperateCorner/M_temperate_low_bush', 'temperate-low-bush'),
    ('TemperateCorner/M_temperate_violet_bush', 'temperate-violet-bush'),
    ('TemperateCorner/M_temperate_gold_bush', 'temperate-gold-bush'),
    ('TemperateCorner/M_FloweringMounds', 'flowering-mounds'),
    ('TemperateCorner/M_YaraqAppleTree', 'yaraq-apple-tree'),
    ('ForestTallFern/M_ForestTallFern', 'forest-tall-fern'),
    ('TemperateCorner/M_GiantFern', 'temperate-giant-fern'),
    ('TemperateCorner/M_temperate_world_fern', 'temperate-world-fern'),
)


def main():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None:
        raise RuntimeError('Stop PIE before editing tree masters')
    only = {key for arg in sys.argv if arg.startswith('--only=') for key in arg[len('--only='):].split(',')}
    unknown = only - {asset for _path, asset in MASTERS}
    if unknown:
        raise RuntimeError('Unknown masters: ' + ', '.join(sorted(unknown)))
    for path, asset in MASTERS:
        if only and asset not in only:
            continue
        if '--ferns' in sys.argv and asset not in winter.FERNS:
            continue
        if '--broadleaf' in sys.argv and asset not in (
                winter.VERTEX_LEAF_BROADLEAF + winter.UV_LEAF_BROADLEAF + winter.LEAF_ONLY_BROADLEAF +
                winter.WETLAND_BARK):
            continue
        if '--trees' in sys.argv and asset in winter.BLOOM_BUSHES + winter.FERNS:
            continue
        material = unreal.load_asset(ROOT + path)
        if not isinstance(material, unreal.Material):
            raise RuntimeError('Missing tree master ' + path)
        # A live conifer node gains its tip pin before that pin can be wired.
        # Compile the complete graph once, and only save a successful build.
        with material_graph_edit.batch(material) as build:
            if asset == 'temperate-wind-broadleaf':
                temperate_broadleaf_material.apply(material)
            winter.apply(material, asset)
        if build.errors:
            raise RuntimeError(f'{path}: {build.errors}')
        if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError('Save failed: ' + path)
        unreal.log('WINTER_VEGETATION PASS ' + material.get_path_name())


main()
