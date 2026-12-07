"""Shipped Remastered family-dressing tier (`MattekarBiomeFamilyDressingIndexV1`, issue #1295).

World-wide family dressing (ACBK v1, `tools/biome/family_dressing_v1.py`) is baked once for the
whole exterior world on a developer machine and shipped in the Base as a third tier beside the
meshrep cache and compact coverage:
`<Content>/Mattekar/Rendition/BiomeFamilyDressing/acbk_<origin>_<side>.acbk`. The runtime
enumerates the directory, routes a landblock to its chunk by origin and opens each chunk lazily
(`FAcBiomeFamilyDressingArtifact::OpenTier`).

The tier is bound to the Base identity by ONE loose sidecar, `rendition_biome_family_dressing.json`;
version marker `biome_family_dressing_tier_version.txt` names the ACBK format version, a 32-bit
tag of the producer's recipe hash (the recipe is identified by a hash, not an integer revision; the
tag moves whenever the hash does) and the chunk side. The mechanics are `biome_tier_v1.BiomeTier`.
"""

from __future__ import annotations

from tools.rendition import biome_tier_v1 as biome_tier


class BiomeFamilyDressingTierError(ValueError):
    """The shipped family dressing directory or its index is malformed or does not bind."""


def recipe_tag() -> int:
    """The producer's recipe identity as the marker's integer: the first four bytes of
    family_dressing_v1.recipe_hash(), big-endian."""
    from tools.biome import family_dressing_v1 as dressing
    return int.from_bytes(dressing.recipe_hash()[:4], "big")


def _source_versions() -> biome_tier.VersionMarker:
    from tools.biome import family_dressing_v1 as dressing
    from tools.biome import ground_cover_fields_v1 as ground_fields
    from tools.biome import town_index_v1 as town_index
    return biome_tier.VersionMarker(dressing.VERSION, recipe_tag(), biome_tier.WORLD_CHUNK_SIDE,
                                    ground_fields.load().tag(dressing.FIELD_CHANNELS),
                                    town_index.load().tag())


SPEC = biome_tier.TierSpec(
    label="biome family dressing",
    schema="mattekar.biome-family-dressing-index.v1",
    sidecar_name="rendition_biome_family_dressing.json",
    directory_name="BiomeFamilyDressing",
    version_marker_name="biome_family_dressing_tier_version.txt",
    marker_tier_line="tier=family-dressing",
    chunk_prefix="acbk",
    chunk_extension="acbk",
    error_class=BiomeFamilyDressingTierError,
    source_versions=_source_versions,
)
TIER = biome_tier.BiomeTier(SPEC)
biome_tier.export_surface(TIER, globals())
