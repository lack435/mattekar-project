"""ADR 0031 P2 Base-authorized dedicated-water provider bundles."""

from __future__ import annotations

import hashlib

from tools.rendition import catalog_v1 as catalog


RECIPE_ID = "adr0031-p2-dedicated-water"
TARGET_KEY = catalog.AssetKey(
    catalog.Namespace.MATTEKAR,
    catalog.AssetKind.WATER_BODY_CLASS,
    catalog.AssetIdentity.project_slug("managed-exterior-type-10-water"),
)
MATERIAL_PATH = "/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"


def _key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.WATER_BODY_CLASS,
        catalog.AssetIdentity.project_slug(slug),
    )


def _digest(*values: str) -> bytes:
    return hashlib.sha256("\0".join(values).encode("ascii")).digest()


def _record(slug: str, target: catalog.AssetKey, rendition: catalog.Rendition,
            bundle: catalog.AssetKey, contract: str, expected_class: str,
            path: str) -> catalog.RecordSpec:
    return catalog.RecordSpec(
        payload_key=_key(f"{slug}-payload"),
        target_key=target,
        family=catalog.PresentationFamily.WATER,
        rendition=rendition,
        expected_class=expected_class,
        paths=(path,),
        bundle_key=bundle,
        source_hash=_digest(RECIPE_ID, rendition.name, contract, path, "source-v1"),
        authoring_hash=_digest(RECIPE_ID, rendition.name, contract, path, "authoring-v1"),
        recipe_id=RECIPE_ID,
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED,
        license_id="MIT",
        relation=catalog.ProvidesRelation.BUNDLE_PART,
        provides_contract=contract,
        provides_contract_revision=1,
    )


def build_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    records: list[catalog.RecordSpec] = []
    bundles: list[catalog.BundleSpec] = []
    for rendition, label in (
        (catalog.Rendition.RESTORED, "restored"),
        (catalog.Rendition.REMASTERED, "remastered"),
    ):
        bundle_key = _key(f"p2-{label}-water-bundle")
        route_path = (
            f"/Game/Mattekar/RuntimeContent/Water/DA_AcWaterRoute_{label.title()}."
            f"DA_AcWaterRoute_{label.title()}"
        )
        rows = (
            _record(f"p2-{label}-water-bundle", TARGET_KEY, rendition, bundle_key,
                    "WaterPresentationBundleV1", "/Script/Engine.DataAsset", route_path),
            _record(f"p2-{label}-water-route", _key(f"p2-{label}-water-route"),
                    rendition, bundle_key,
                    "WaterRouteDefinitionV1", "/Script/Engine.DataAsset", route_path),
            _record(f"p2-{label}-water-material", _key(f"p2-{label}-water-material"),
                    rendition, bundle_key, "WaterSurfaceMaterialV1",
                    "/Script/Engine.MaterialInterface", MATERIAL_PATH),
            _record(f"p2-{label}-surface-response", _key(f"p2-{label}-surface-response"),
                    rendition, bundle_key, "WaterSurfaceResponseV1",
                    "/Script/Engine.MaterialInterface", MATERIAL_PATH),
        )
        records.extend(rows)
        requested = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
        requested[int(catalog.PresentationFamily.WATER)] = rendition
        compatibility_rows = [catalog.CompatibilitySpec(
            tuple(requested), tuple(requested))]
        if rendition == catalog.Rendition.RESTORED:
            remastered_request = list(requested)
            remastered_request[int(catalog.PresentationFamily.WATER)] = (
                catalog.Rendition.REMASTERED)
            compatibility_rows.append(catalog.CompatibilitySpec(
                tuple(remastered_request), tuple(requested)))
        bundles.append(catalog.BundleSpec(
            key=bundle_key,
            rendition=rendition,
            family_mask=1 << int(catalog.PresentationFamily.WATER),
            members=tuple(sorted(
                (catalog.BundleMemberSpec(row.core_id()) for row in rows),
                key=lambda member: (int(member.kind), member.record_core_id),
            )),
            compatibility=tuple(compatibility_rows),
            recipe_id=RECIPE_ID,
            recipe_revision=1,
        ))
    return tuple(records), tuple(bundles)


def production_authority_targets():
    records, _ = build_specs()
    return tuple((record.target_key, record.family, record.rendition) for record in records)
