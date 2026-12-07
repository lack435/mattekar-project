"""Rebuild the accepted town pass from public source, with PIE stopped.

The committed Tavern, Grocer, GeneralStore and Town base assets are prerequisites.
No private art checkout, audition placement or temporary script is used.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the town remaster')
    import import_holtburg_town_remaster as town
    from import_holtburg_surrounds import build as surrounds
    from import_holtburg_smith_exterior import build as smith
    from import_holtburg_fletcher_thatch import build as fletcher_roof
    from import_holtburg_barn_mage_thatch import build as other_roofs
    from import_holtburg_barn_iron import build as iron
    from import_holtburg_fletcher_upper import build as fletcher
    from import_holtburg_tailor import build as tailor
    from import_holtburg_mage import build as mage
    from validate_holtburg_town_remaster import validate
    # Base finishes precede fitted building overrides; mage also refits its ridge.
    for step in (surrounds, town.build_surfaces, town.build_props,
                 town.build_smith, town.build_stairs, town.build_upper,
                 town.build_braces, smith, fletcher_roof, other_roofs, iron,
                 fletcher, tailor, mage):
        print('TOWN_REBUILD_STEP', step.__module__, step.__name__)
        step()
        unreal.SystemLibrary.collect_garbage()
    validate()
    print('TOWN_REBUILD_COMPLETE')


if __name__ == '__main__':
    build()
