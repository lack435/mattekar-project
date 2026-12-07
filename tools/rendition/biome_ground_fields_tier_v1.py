"""Shipped ground-cover field tier (`MattekarBiomeGroundFieldsIndexV1`, ADR 0049).

The ground-cover override fields (ACBG v1, `tools/biome/ground_cover_fields_v1.py`) rasterized
from the checked-in ground-cover regions ship in the Base as a fourth tier beside the meshrep
cache, compact coverage and family dressing, so the runtime reads the same fields the bakes did:
`<Content>/Mattekar/Rendition/BiomeGroundFields/acbg_0000_255.acbg`. Unlike the regional world
tiers it is ONE chunk covering the whole 255x255 world (chunk side 255, origin 0x0000): the
raster stores only the blocks a region touches, so the whole world is a small file.

The tier is bound to the Base identity by ONE loose sidecar, `rendition_biome_ground_fields.json`;
version marker `biome_ground_fields_tier_version.txt` names the ACBG format version, the raster
revision, the chunk side and the tag of every channel the raster stores (no `fields=` line when
no region exists). The mechanics are `biome_tier_v1.BiomeTier`.
"""

from __future__ import annotations

from tools.rendition import biome_tier_v1 as biome_tier


class BiomeGroundFieldsTierError(ValueError):
    """The shipped ground-cover field directory or its index is malformed or does not bind."""


def _source_versions() -> biome_tier.VersionMarker:
    from tools.biome import ground_cover_fields_v1 as ground_fields
    from tools.biome import ground_cover_regions_v1 as regions
    return biome_tier.VersionMarker(
        ground_fields.VERSION, ground_fields.RASTER_REVISION, SPEC.chunk_side,
        ground_fields.load().tag(channel.name for channel in regions.CHANNELS))


SPEC = biome_tier.TierSpec(
    label="biome ground fields",
    schema="mattekar.biome-ground-fields-index.v1",
    sidecar_name="rendition_biome_ground_fields.json",
    directory_name="BiomeGroundFields",
    version_marker_name="biome_ground_fields_tier_version.txt",
    marker_tier_line="tier=ground-fields",
    chunk_prefix="acbg",
    chunk_extension="acbg",
    error_class=BiomeGroundFieldsTierError,
    source_versions=_source_versions,
    chunk_side=255,
)
TIER = biome_tier.BiomeTier(SPEC)
biome_tier.export_surface(TIER, globals())
