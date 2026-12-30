"""The dungeon LOD rule (#3931): the dungeon kits' floors over the shared rule (lod_budget.py).

Dungeons are corridors and small rooms behind aggressive culling, and envcells reached
from the overworld have short sightlines too, so GPU cost is a small concern there.
MIN_SWAP_CM therefore holds each level through normal room distances even when a swap
would be cheap to hide.

Fixtures (a lantern, a brazier) stand apart with no joint to a neighbour, also stand in
town streets, and can be dense, so FIXTURE_MIN_SWAP_CM asks less of them. The pixel
budget is the same.
"""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_budget
from lod_budget import (BUDGET_PX, CAMERA_FOV_DEGREES, MINIMUM_STEP, distance_for_move,  # noqa: F401
                        distance_for_size, move_px, screen_sizes, strayed_shares, surface_distances,
                        surface_move, typical_move)

MIN_SWAP_CM = (2500.0, 6000.0, 15000.0)
FIXTURE_MIN_SWAP_CM = (1000.0, 2500.0, 6000.0)
# A heavy mesh's first reduced level must keep its surface: at most MOST_STRAYED of either level may
# lie farther than STRAY_CM from the other. The p95 move cannot see a lost edge or a small web, and
# where it does see a broken level it only swaps later, so the mesh draws in full from everywhere.
# A light mesh reduces to a hundred triangles or so, strays by nature, and costs nothing in full.
HEAVY_TRIANGLES = 40000
STRAY_CM = 5.0
MOST_STRAYED = .02
# Every kit folder under WorldArt/Dungeons is one of these. Saving a mesh enforces its
# floors, and a harness test fails on a kit folder listed in neither.
KIT_FLOORS = {'EarthTunnel': MIN_SWAP_CM, 'FurnishedChamber': MIN_SWAP_CM, 'TombOfTheDead': MIN_SWAP_CM,
              'IronGrating': MIN_SWAP_CM, 'Mines': MIN_SWAP_CM,
              'SanctuaryEarthen': MIN_SWAP_CM, 'SanctuaryDropWatchtower': MIN_SWAP_CM,
              'OlthoiHive': MIN_SWAP_CM, 'OlthoiTunnel': MIN_SWAP_CM, 'OlthoiGallery': MIN_SWAP_CM,
             'OlthoiCeiling': MIN_SWAP_CM, 'DrudgeCitadel': MIN_SWAP_CM, 'TimberBridge': MIN_SWAP_CM,
              'StandingLantern': FIXTURE_MIN_SWAP_CM, 'StoneBrazier': FIXTURE_MIN_SWAP_CM,
                 'SanctuaryTablet': FIXTURE_MIN_SWAP_CM, 'OlthoiAcidBasin': FIXTURE_MIN_SWAP_CM,
                'OlthoiLightOrgan': FIXTURE_MIN_SWAP_CM, 'AcademyRug': FIXTURE_MIN_SWAP_CM,
                 'AcademyWorldMap': FIXTURE_MIN_SWAP_CM, 'AcademyWideMap': FIXTURE_MIN_SWAP_CM,
              'OlthoiMembraneDoor': FIXTURE_MIN_SWAP_CM, 'OlthoiAcidGeyser': FIXTURE_MIN_SWAP_CM,
              'OlthoiHiveDripstone': FIXTURE_MIN_SWAP_CM, 'OlthoiHiveEgg': FIXTURE_MIN_SWAP_CM,
              'OlthoiGroundClaws': FIXTURE_MIN_SWAP_CM, 'OlthoiWideRoomSpines': MIN_SWAP_CM}
EXEMPT_KITS = {'MossGarden': 'donors only; generated cells set their own thresholds and meet the rule',
               'Sanctuary': 'its dungeon geometry has little to reduce'}


def swap_distances(moves_cm, floors=MIN_SWAP_CM):
    """Swap distance per level after LOD0, given the surface move at each swap."""
    return lod_budget.swap_distances(moves_cm, floors)
