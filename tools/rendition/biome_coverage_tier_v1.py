"""Shipped Remastered compact-coverage tier (`MattekarBiomeCoverageIndexV1`, issue #1295).

Compact biome coverage (ACBC v3, `tools/biome/compact_coverage_v1.py`) is baked once for the
whole exterior world on a developer machine and shipped in the Base as a directory of regional
chunk files, one canonical square region each, beside the Base sidecars:
`<Content>/Mattekar/Rendition/BiomeCoverage/acbc_<origin>_<side>.acbc`. The runtime enumerates
the directory, routes a landblock to its chunk by origin, and opens each chunk lazily
(`FAcBiomeCompactCoverageArtifact::OpenTier`), so a corner recipe change re-ships the chunks it
touched, a few megabytes, rather than one world artifact.

The tier is bound to the Base identity by ONE loose sidecar, `rendition_biome_coverage.json`;
version marker `biome_coverage_tier_version.txt` names the ACBC format version, the coverage
recipe revision and the chunk side. The mechanics are `biome_tier_v1.BiomeTier`; this module
is the compact-coverage instance and exports the shared module surface.
"""

from __future__ import annotations

from tools.rendition import biome_tier_v1 as biome_tier


class BiomeCoverageTierError(ValueError):
    """The shipped biome coverage directory or its index is malformed or does not bind."""


def _source_versions() -> biome_tier.VersionMarker:
    from tools.biome import compact_coverage_v1 as compact
    from tools.biome import ground_cover_fields_v1 as ground_fields
    from tools.biome import town_index_v1 as town_index
    return biome_tier.VersionMarker(
        compact.VERSION, compact.RECIPE_REVISION, biome_tier.WORLD_CHUNK_SIDE,
        ground_fields.load().tag(compact.FIELD_CHANNELS), town_index.load().tag())


SPEC = biome_tier.TierSpec(
    label="biome coverage",
    schema="mattekar.biome-coverage-index.v1",
    sidecar_name="rendition_biome_coverage.json",
    directory_name="BiomeCoverage",
    version_marker_name="biome_coverage_tier_version.txt",
    marker_tier_line="tier=compact-coverage",
    chunk_prefix="acbc",
    chunk_extension="acbc",
    error_class=BiomeCoverageTierError,
    source_versions=_source_versions,
)
TIER = biome_tier.BiomeTier(SPEC)
biome_tier.export_surface(TIER, globals())
