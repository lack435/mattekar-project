"""Restored Characters part provider catalog (ADR 0027 Restored, ADR 0032; issue #2722).

datpipe's export-runtime-restored-parts writes runtime-restored-parts.accontent (one ACPJ v1
joint table per human and creature Setup, Kind Skeleton variant 1) and runtime-restored-parts.json
beside it. A Restored request composes the outfit from Restored pieces, which the game rounds from
each part's Classic mesh the first time a character wears it (recipe revision 4: every creature is a
provider, and a joint the Setup's own animations pull apart stays rigid). Each Setup row becomes one
Restored CHARACTERS provider on the Classic rig's Setup key; see setup_provider_catalog.
"""

from __future__ import annotations

from pathlib import Path

from tools.characters import setup_provider_catalog as providers
from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "restored-part-v1"
RECIPE_REVISION = 4
MANIFEST_NAME = "runtime-restored-parts.json"
MANIFEST_SCHEMA = "mattekar.runtime-restored-parts.v1"
ARCHIVE_NAME = "runtime-restored-parts.accontent"
PROVIDES_CONTRACT = "CharacterRestoredPartsV1"
FAMILY = providers.SetupFamily(
    label="restored part", schema=MANIFEST_SCHEMA, recipe_id=RECIPE_ID,
    recipe_revision=RECIPE_REVISION, rows_key="setups", usage="CharacterParts",
    slug_prefix="restored-character-parts", contract=PROVIDES_CONTRACT)

RestoredPartCatalogError = providers.SetupProviderCatalogError
setup_key = providers.setup_key


def build_specs(manifest_bytes: bytes) -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """One Restored CHARACTERS record and bundle per Setup in the manifest."""
    return providers.build_specs(FAMILY, manifest_bytes)


def family_specs(loose_root: Path) -> tuple[
        tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    """The restored part providers for the Local set assembled from ``loose_root``."""
    try:
        manifest_bytes = (loose_root / MANIFEST_NAME).read_bytes()
    except OSError as exc:
        raise RestoredPartCatalogError("restored part manifest is unavailable") from exc
    return build_specs(manifest_bytes)
