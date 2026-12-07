"""Shipped town wear tier (`MattekarBiomeTownWearIndexV1`, ADR 0030 section 15, issue #2620).

Town wear (ACBW v2, `tools/biome/town_wear.py`) is generated once for every town in the world
on a developer machine and ships in the Base beside the other biome tiers:
`<Content>/Mattekar/Rendition/BiomeTownWear/acbw_0000_255.acbw`. Like the ground-cover field
tier it is ONE chunk covering the whole 255x255 world (chunk side 255, origin 0x0000): the
artifact stores only the town landblocks, so the whole world is a small file.

The tier is bound to the Base identity by ONE loose sidecar, `rendition_biome_town_wear.json`;
version marker `biome_town_wear_tier_version.txt` names the ACBW format version, the wear
recipe revision, the chunk side and the world town index the scope came from (`towns=`).
The mechanics are `biome_tier_v1.BiomeTier`.
"""

from __future__ import annotations

from tools.rendition import biome_tier_v1 as biome_tier


class BiomeTownWearTierError(ValueError):
    """The shipped town wear directory or its index is malformed or does not bind."""


def _source_versions() -> biome_tier.VersionMarker:
    from tools.biome import town_index_v1 as town_index
    from tools.biome import town_wear
    from tools.biome import town_wear_v2 as codec
    return biome_tier.VersionMarker(codec.VERSION, town_wear.RECIPE_REVISION, SPEC.chunk_side, 0,
                                    town_index.load().tag())


SPEC = biome_tier.TierSpec(
    label="biome town wear",
    schema="mattekar.biome-town-wear-index.v1",
    sidecar_name="rendition_biome_town_wear.json",
    directory_name="BiomeTownWear",
    version_marker_name="biome_town_wear_tier_version.txt",
    marker_tier_line="tier=town-wear",
    chunk_prefix="acbw",
    chunk_extension="acbw",
    error_class=BiomeTownWearTierError,
    source_versions=_source_versions,
    chunk_side=255,
)
TIER = biome_tier.BiomeTier(SPEC)
biome_tier.export_surface(TIER, globals())
