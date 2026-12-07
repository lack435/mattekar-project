"""Build the nominal all-family Local catalog used by the cookless installer."""

from __future__ import annotations

from pathlib import Path

from tools.biome import provider_catalog_v1 as restored_environment
from tools.characters import restored_part_catalog as restored_parts
from tools.rendition import catalog_v1 as catalog
from tools.rendition import cursor_route_install_v1 as cursor
from tools.rendition import envcell_route_install_v1 as envcell
from tools.rendition import item_icon_route_install_v1 as item_icon
from tools.rendition import particle_route_install_v1 as particle
from tools.rendition import preworld_art_route_install_v1 as preworld_art
from tools.rendition import skeletal_route_install_v1 as skeletal
from tools.rendition import sound_route_install_v1 as sound
from tools.rendition import spell_icon_route_install_v1 as spell_icon
from tools.world_art import restored_terrain_catalog as restored_terrain
from tools.effects import restored_particles_catalog as restored_particles
from tools.interface_art import restored_icons_catalog as restored_icons
from tools.environment import restored_sky_catalog as restored_sky


# restored_terrain is the DAT-derived Restored World Art terrain array datpipe generates on the
# player's machine (issue #1682); the rest are the Classic runtime families.
FAMILIES = (
    skeletal, envcell, sound, particle,
    spell_icon, item_icon, preworld_art, cursor,
    restored_terrain,
)


def build_combined_catalog(output_path: Path, loose_root: Path) -> Path:
    """Write the Local catalog for the loose set at ``loose_root``. The Restored Environment
    bundle is read from that set's biome species bindings (issue #1682)."""
    records: list[catalog.RecordSpec] = []
    bundles: list[catalog.BundleSpec] = []
    specs = [family.family_specs() for family in FAMILIES]
    specs.extend(family.family_specs(loose_root) for family in
                 (restored_environment, restored_particles, restored_icons, restored_sky,
                  restored_parts))
    for family_records, family_bundles in specs:
        records.extend(family_records)
        bundles.extend(family_bundles)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(catalog.build_catalog(tuple(records), tuple(bundles)).data)
    return output_path
