"""Accepted, Base-owned Remastered portal-space Effects bundle."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path

from tools.rendition import catalog_v1 as catalog


SOURCE = (Path(__file__).resolve().parents[2] / "ue/SourceArt/Mattekar/Rendition/"
          "Effects/R2/PortalSpace")
RECIPE_ID = "remastered-portal-space"
SLOTS = (
    ("tunnel_mesh", "PortalSpaceTunnelV1", "/Script/Engine.StaticMesh"),
    ("backdrop_master", "PortalSpaceBackdropV1", "/Script/Engine.MaterialInterface"),
    ("composite_master", "PortalSpaceCompositeV1", "/Script/Engine.MaterialInterface"),
    ("warp_master", "PortalSpaceWarpV1", "/Script/Engine.MaterialInterface"),
    ("dissolve_master", "PortalSpaceDissolveV1", "/Script/Engine.MaterialInterface"),
)


def _key(slug: str) -> catalog.AssetKey:
    return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.EFFECT,
                            catalog.AssetIdentity.project_slug(slug))


def _lineage_hash(contract: str, path: str, role: str) -> bytes:
    return hashlib.sha256(
        "\0".join((RECIPE_ID, contract, path, role)).encode("ascii")
    ).digest()


def build_specs(authored_root: Path, source_root: Path = SOURCE):
    provenance_bytes = (source_root / "remastered-portal-space.provenance.json").read_bytes()
    provenance = json.loads(provenance_bytes)
    if (provenance.get("status") != "accepted"
            or provenance.get("provenance") != "ProjectAuthored"
            or provenance.get("spdx_license") != "MIT"):
        raise ValueError("portal-space provider requires accepted authored source")
    payload_hash = hashlib.sha256(
        (source_root / "remastered-portal-space.glb").read_bytes()).digest()
    if (payload_hash.hex() != provenance["export"]["sha256"]
            or payload_hash.hex() != provenance.get("promotion", {}).get("sha256")):
        raise ValueError("portal-space provider source does not match provenance")
    row = json.loads((authored_root / "portalspace_assets.json").read_bytes())["renditions"]["remastered"]
    if row.get("setup_did"):
        raise ValueError("accepted portal-space provider must use its authored mesh")
    bundle_key = _key("remastered-portal-space-bundle")
    records = []
    for field, contract, expected_class in SLOTS:
        slug = field.replace("_", "-")
        path = row.get(field)
        if not isinstance(path, str) or not path.startswith("/Game/Mattekar/RuntimeContent/"):
            raise ValueError(f"portal-space provider has an invalid {field}")
        records.append(catalog.RecordSpec(
            payload_key=_key(f"remastered-portal-space-{slug}-payload"),
            target_key=_key(f"portal-space-{slug}"),
            family=catalog.PresentationFamily.EFFECTS,
            rendition=catalog.Rendition.REMASTERED,
            expected_class=expected_class, paths=(path,), bundle_key=bundle_key,
            source_hash=_lineage_hash(contract, path, "source-v1"),
            authoring_hash=_lineage_hash(contract, path, "authoring-v1"),
            recipe_id=RECIPE_ID, recipe_revision=1,
            provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id="MIT",
            relation=catalog.ProvidesRelation.BUNDLE_PART,
            provides_contract=contract, provides_contract_revision=1,
        ))
    vector = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
    vector[int(catalog.PresentationFamily.EFFECTS)] = catalog.Rendition.REMASTERED
    bundle = catalog.BundleSpec(
        key=bundle_key, rendition=catalog.Rendition.REMASTERED,
        family_mask=1 << int(catalog.PresentationFamily.EFFECTS),
        members=tuple(sorted((catalog.BundleMemberSpec(record.core_id()) for record in records),
                             key=lambda member: (int(member.kind), member.record_core_id))),
        compatibility=(catalog.CompatibilitySpec(tuple(vector), tuple(vector)),),
        recipe_id=RECIPE_ID, recipe_revision=1,
    )
    bundle.validate()
    return tuple(records), (bundle,)
