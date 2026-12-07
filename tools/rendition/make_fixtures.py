"""Generate shared producer/native ADR 0028 P0 parser fixtures."""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import itertools
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import catalog_v1 as catalog
from tools.rendition import artifact_v1 as artifact
from tools.rendition import envelope_v1 as envelope
from tools.rendition import catalog_v2
from tools.rendition import envelope_v2
from tools.rendition import authority_v1 as authority
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import install_record_v1 as install_record
from tools.rendition import active_record_v1 as active_record
from tools.rendition import provider_plan_v1 as provider_plan
from tools.rendition import strict_json


def build_valid() -> bytes:
    strings, _ = catalog.encode_string_section([
        "/Game/AcAssets/UI/ItemIcons/06000133.06000133",
        "/Script/Engine.Texture2D",
    ])
    key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.did32(0x06000133),
    )
    keys, _ = catalog.encode_key_section([key])
    sections = catalog.empty_sections()
    sections[catalog.SectionKind.STRINGS] = strings
    sections[catalog.SectionKind.KEYS] = keys
    return catalog.encode_mtrd(sections)


def _full_specs() -> tuple[list[catalog.RecordSpec], list[catalog.BundleSpec]]:
    key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.did32(0x06000133),
    )
    bundle_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("fixture-bundle"),
    )
    dependency_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug("fixture-dependency"),
    )
    path = "/Game/AcAssets/UI/ItemIcons/06000133.06000133"
    record = catalog.RecordSpec(
        payload_key=key,
        target_key=key,
        family=catalog.PresentationFamily.INTERFACE_ART,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.Texture2D",
        paths=(path,),
        bundle_key=bundle_key,
        source_hash=hashlib.sha256(b"fixture-source").digest(),
        authoring_hash=hashlib.sha256(path.encode("ascii")).digest(),
        recipe_id="fixture-record",
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
    )
    dependency_path = "/Game/AcAssets/World/Fixture.Fixture"
    dependency_record = catalog.RecordSpec(
        payload_key=catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x02000001),
        ),
        target_key=catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x02000001),
        ),
        family=catalog.PresentationFamily.WORLD_ART,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.StaticMesh",
        paths=(dependency_path,),
        bundle_key=dependency_key,
        source_hash=hashlib.sha256(b"dependency-source").digest(),
        authoring_hash=hashlib.sha256(dependency_path.encode("ascii")).digest(),
        recipe_id="fixture-record",
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
    )
    dependency_bundle = catalog.BundleSpec(
        key=dependency_key,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
        members=(catalog.BundleMemberSpec(dependency_record.core_id()),),
        recipe_id="fixture-bundle",
        recipe_revision=1,
    )
    classic_vector = tuple(
        catalog.Rendition.CLASSIC for _ in catalog.PresentationFamily
    )
    bundle = catalog.BundleSpec(
        key=bundle_key,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=(1 << int(catalog.PresentationFamily.INTERFACE_ART)) |
                    (1 << int(catalog.PresentationFamily.WORLD_ART)),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id="fixture-bundle",
        recipe_revision=1,
        dependencies=(catalog.DependencySpec(
            dependency_key, catalog.Rendition.CLASSIC,
            catalog.Rendition.CLASSIC, "fixture-world",
        ),),
        compatibility=(catalog.CompatibilitySpec(classic_vector, classic_vector),),
    )
    return [record, dependency_record], [bundle, dependency_bundle]


def build_valid_full() -> bytes:
    records, bundles = _full_specs()
    return catalog.build_catalog(records, bundles).data


def _dependency_failure_fixture(*, failure: str) -> bytes:
    """Encode a digest-valid catalog that fails graph/closure validation."""
    records, bundles = _full_specs()
    valid = catalog.build_catalog(records, bundles).data
    parsed = catalog.parse_mtrd(valid)
    parent = next(row for row in bundles if row.dependencies)
    child = next(row for row in bundles if not row.dependencies)
    if failure == "missing":
        replacement_key = records[0].payload_key
        replacement = dataclasses.replace(
            parent.dependencies[0], bundle_key=replacement_key)
        changed = dataclasses.replace(parent, dependencies=(replacement,))
    elif failure == "cycle":
        replacement = dataclasses.replace(
            parent.dependencies[0], bundle_key=parent.key)
        changed = dataclasses.replace(parent, dependencies=(replacement,))
    elif failure == "family":
        changed = dataclasses.replace(
            parent,
            family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
        )
    else:
        raise ValueError(f"unknown dependency fixture failure {failure}")

    sections = dict(parsed.sections)
    dependency_payload = bytearray(sections[catalog.SectionKind.DEPENDENCIES].payload)
    if failure != "family":
        key_index = {
            key.canonical_bytes(): index for index, key in enumerate(parsed.keys)
        }
        fields = list(catalog.DEPENDENCY_STRUCT.unpack_from(dependency_payload, 0))
        fields[0] = key_index[replacement.bundle_key.canonical_bytes()]
        catalog.DEPENDENCY_STRUCT.pack_into(dependency_payload, 0, *fields)
        sections[catalog.SectionKind.DEPENDENCIES] = catalog.CatalogSection(
            catalog.SectionKind.DEPENDENCIES,
            bytes(dependency_payload),
            sections[catalog.SectionKind.DEPENDENCIES].count,
        )

    bundle_section = sections[catalog.SectionKind.BUNDLES]
    rows = [
        list(catalog.BUNDLE_STRUCT.unpack_from(
            bundle_section.payload, index * catalog.BUNDLE_STRUCT.size))
        for index in range(bundle_section.count)
    ]
    original_id = parent.core_id()
    for row in rows:
        if row[0] == original_id:
            row[0] = changed.core_id()
            if failure == "family":
                row[3] = changed.family_mask
            break
    else:
        raise ValueError("fixture parent bundle row is missing")
    rows.sort(key=lambda row: row[0])
    sections[catalog.SectionKind.BUNDLES] = catalog.CatalogSection(
        catalog.SectionKind.BUNDLES,
        b"".join(catalog.BUNDLE_STRUCT.pack(*row) for row in rows),
        len(rows),
    )
    # The child is deliberately retained: missing references a non-bundle key,
    # cycle references the parent itself, and family omits the child's closure.
    if child not in bundles:
        raise ValueError("fixture child bundle is missing")
    return catalog.encode_mtrd(sections)


def _section_offset(data: bytes, kind: catalog.SectionKind) -> int:
    descriptor = catalog.MTRD_HEADER_BYTES + (int(kind) - 1) * catalog.MTRD_SECTION.size
    return catalog.MTRD_SECTION.unpack_from(data, descriptor)[3]


def fixtures() -> dict[str, bytes]:
    valid = build_valid()
    bad_magic = bytearray(valid)
    bad_magic[0:4] = b"NOPE"
    bad_file_bytes = bytearray(valid)
    struct.pack_into("<Q", bad_file_bytes, 8, len(valid) + 1)
    bad_stride = bytearray(valid)
    record_descriptor = catalog.MTRD_HEADER_BYTES + 2 * catalog.MTRD_SECTION.size
    struct.pack_into("<I", bad_stride, record_descriptor + 28, 143)
    valid_full = build_valid_full()
    bad_record_core = bytearray(valid_full)
    bad_record_core[_section_offset(valid_full, catalog.SectionKind.RECORDS)] ^= 1
    bad_record_index = bytearray(valid_full)
    struct.pack_into(
        "<I", bad_record_index,
        _section_offset(valid_full, catalog.SectionKind.RECORDS) + 32,
        0xFFFFFFFF,
    )
    bad_dependency_range = bytearray(valid_full)
    dependency_offset = _section_offset(valid_full, catalog.SectionKind.DEPENDENCIES)
    bad_dependency_range[dependency_offset + 4] = int(catalog.Rendition.REMASTERED)
    bad_dependency_range[dependency_offset + 5] = int(catalog.Rendition.CLASSIC)
    bad_compatibility_digest = bytearray(valid_full)
    bad_compatibility_digest[
        _section_offset(valid_full, catalog.SectionKind.COMPATIBILITY)
    ] ^= 1
    bad_compatibility_upward = bytearray(valid_full)
    compatibility_offset = _section_offset(valid_full, catalog.SectionKind.COMPATIBILITY)
    bad_compatibility_upward[compatibility_offset + 40] = int(catalog.Rendition.REMASTERED)
    bad_dependency_missing = _dependency_failure_fixture(failure="missing")
    bad_dependency_cycle = _dependency_failure_fixture(failure="cycle")
    bad_family_closure = _dependency_failure_fixture(failure="family")
    return {
        "valid-minimal.mtrd": valid,
        "valid-full.mtrd": valid_full,
        "bad-magic.mtrd": bytes(bad_magic),
        "bad-file-bytes.mtrd": bytes(bad_file_bytes),
        "bad-record-stride.mtrd": bytes(bad_stride),
        "bad-record-core-id.mtrd": bytes(bad_record_core),
        "bad-record-index.mtrd": bytes(bad_record_index),
        "bad-dependency-range.mtrd": bytes(bad_dependency_range),
        "bad-dependency-missing.mtrd": bad_dependency_missing,
        "bad-dependency-cycle.mtrd": bad_dependency_cycle,
        "bad-family-closure.mtrd": bad_family_closure,
        "bad-compatibility-digest.mtrd": bytes(bad_compatibility_digest),
        "bad-compatibility-upward.mtrd": bytes(bad_compatibility_upward),
        "truncated.mtrd": valid[:96],
    }


def envelope_fixtures(catalog_bytes: bytes | None = None) -> dict[str, bytes]:
    catalog_bytes = catalog_bytes or build_valid_full()
    valid = envelope.PackEnvelope.create(
        pack_id="fixture-pack",
        role=catalog.PackRole.DEVELOPMENT,
        producer_id="mattekar-tools",
        producer_version="1.0.0",
        content_contract_min=1,
        content_contract_max=1,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=artifact.ArtifactTable(
            catalog.PackRole.DEVELOPMENT
        ).table_hash(),
        provenance={"derived_dat": 2},
    ).canonical_json()
    duplicate = valid.rstrip()[:-1] + b',"pack_id":"duplicate"}\n'
    bad_role = valid.replace(b'"role": 2', b'"role": 1')
    bad_float = valid.replace(b'"role": 2', b'"role": 2.0')
    bad_exponent = valid.replace(b'"catalog_schema": 1', b'"catalog_schema": 1e0')
    bad_negative_zero = valid.replace(b'"clean_room": 0', b'"clean_room": -0')
    surrogate = valid.replace(
        b'"producer_version": "1.0.0"', b'"producer_version": "\\ud800"'
    )
    value = json.loads(valid)
    value["provenance"]["derived_dat"] = 3
    core = envelope.envelope_core_hash(value)
    value["envelope_core_hash"] = core.hex()
    value["pack_content_id"] = envelope.pack_content_id(
        core, bytes.fromhex(value["catalog_sha256"]),
        bytes.fromhex(value["artifact_table_sha256"]),
    ).hex()
    bad_provenance = (json.dumps(
        value, indent=2, sort_keys=True
    ) + "\n").encode("ascii")
    return {
        "valid-envelope.json": valid,
        "bad-envelope-duplicate.json": duplicate,
        "bad-envelope-role.json": bad_role,
        "bad-envelope-float.json": bad_float,
        "bad-envelope-exponent.json": bad_exponent,
        "bad-envelope-negative-zero.json": bad_negative_zero,
        "bad-envelope-provenance.json": bad_provenance,
        "bad-envelope-surrogate.json": surrogate,
    }


def p2_spell_icon_preview_fixtures() -> dict[str, bytes]:
    """Build the small real-catalog fixture used by the first P2 owner slice."""
    icon_key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.ICON,
        catalog.AssetIdentity.did32(0x060029C7),
        (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, "spell"),),
    )
    bundle_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("p2-spell-icon-preview"),
    )
    path = "/Game/AcAssets/UI/SpellIcons/060029C7.060029C7"
    record = catalog.RecordSpec(
        payload_key=icon_key,
        target_key=icon_key,
        family=catalog.PresentationFamily.INTERFACE_ART,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.Texture2D",
        paths=(path,),
        bundle_key=bundle_key,
        source_hash=hashlib.sha256(b"p2-spell-icon-source").digest(),
        authoring_hash=hashlib.sha256(path.encode("ascii")).digest(),
        recipe_id="p2-spell-icon-preview",
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
    )
    bundle = catalog.BundleSpec(
        key=bundle_key,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id="p2-spell-icon-preview",
        recipe_revision=1,
    )
    catalog_bytes = catalog_v2.build_catalog(
        [record], [bundle],
        catalog_v2.cooked_only_representations([record], [bundle])).data
    envelope_bytes = envelope_v2.PackEnvelope.create(
        pack_id="p2-spell-icon-preview",
        role=catalog.PackRole.DEVELOPMENT,
        producer_id="mattekar-tools",
        producer_version="1.0.0",
        content_contract_min=8,
        content_contract_max=8,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=artifact.ArtifactTable(
            catalog.PackRole.DEVELOPMENT
        ).table_hash(),
        provenance={"derived_dat": 1},
    ).canonical_json()
    return {
        "rendition_catalog.bin": catalog_bytes,
        "rendition_pack.json": envelope_bytes,
    }


def restored_terrain_local_fixtures() -> dict[str, bytes]:
    """The Local catalog slice the player's installer adds for Restored World Art terrain
    (issue #1682); the native discovery test merges it with the committed Base."""
    from tools.world_art import restored_terrain_catalog

    records, bundles = restored_terrain_catalog.family_specs()
    return {"rendition_catalog.bin": catalog.build_catalog(records, bundles).data}


def restored_environment_local_fixtures() -> dict[str, bytes]:
    """The Local catalog slice the player's installer adds for Restored Environment (issue #1682),
    built from the reviewed species bindings; the native discovery test merges it with the
    committed Base and resolves the biome bundle."""
    from tools.biome import provider_catalog_v1

    bindings = Path(__file__).resolve().parents[1] / "biome" / "data" / "species_bindings_v1.json"
    records, bundles = provider_catalog_v1.build_specs(bindings.read_bytes())
    return {"rendition_catalog.bin": catalog.build_catalog(records, bundles).data}


def p2_setup_mesh_preview_fixtures() -> dict[str, bytes]:
    """Build canonical and placement-variant Setup rows for the static P2 owner."""
    setup_did = 0x0200004E
    canonical_key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(setup_did),
    )
    placement_key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(setup_did),
        (catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 101),),
    )
    specs = (
        (canonical_key, "canonical", "/Game/AcAssets/setup_0200004E/setup_0200004E.setup_0200004E"),
        (placement_key, "placement-101", "/Game/AcAssets/setup_0200004E_p101/setup_0200004E_p101.setup_0200004E_p101"),
    )
    records = []
    bundles = []
    for key, suffix, path in specs:
        bundle_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug(f"p2-setup-mesh-{suffix}"),
        )
        record = catalog.RecordSpec(
            payload_key=key,
            target_key=key,
            family=catalog.PresentationFamily.WORLD_ART,
            rendition=catalog.Rendition.CLASSIC,
            expected_class="/Script/Engine.StaticMesh",
            paths=(path,),
            bundle_key=bundle_key,
            source_hash=hashlib.sha256(f"p2-setup-mesh-{suffix}-source".encode("ascii")).digest(),
            authoring_hash=hashlib.sha256(path.encode("ascii")).digest(),
            recipe_id="p2-setup-mesh-preview",
            recipe_revision=1,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
        )
        records.append(record)
        bundles.append(catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.CLASSIC,
            family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
            members=(catalog.BundleMemberSpec(record.core_id()),),
            recipe_id="p2-setup-mesh-preview",
            recipe_revision=1,
        ))
    catalog_bytes = catalog_v2.build_catalog(
        records, bundles,
        catalog_v2.cooked_only_representations(records, bundles)).data
    envelope_bytes = envelope_v2.PackEnvelope.create(
        pack_id="p2-setup-mesh-preview",
        role=catalog.PackRole.DEVELOPMENT,
        producer_id="mattekar-tools",
        producer_version="1.0.0",
        content_contract_min=8,
        content_contract_max=8,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=artifact.ArtifactTable(
            catalog.PackRole.DEVELOPMENT
        ).table_hash(),
        provenance={"derived_dat": len(records)},
    ).canonical_json()
    return {
        "rendition_catalog.bin": catalog_bytes,
        "rendition_pack.json": envelope_bytes,
    }


def _slot(name: str, data: bytes) -> artifact.ArtifactEntry:
    return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())


def _valid_authority() -> authority.BaseAuthorityPolicy:
    key = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(0x0200004E),
    )
    return authority.BaseAuthorityPolicy.create(
        content_contract_revision=7,
        scope_defaults=[authority.ScopeDefault(
            catalog.Namespace.MATTEKAR, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED, authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL,
        )],
        exact_overrides=[authority.ExactOverride(
            key, catalog.PresentationFamily.WORLD_ART, catalog.Rendition.REMASTERED,
            authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE,
        )],
    )


def _base_pack():
    catalog_bytes = build_valid_full()
    policy_bytes = _valid_authority().canonical_json()
    trio = [_slot("Mattekar-Windows.pak", b"pak"),
            _slot("Mattekar-Windows.utoc", b"utoc"),
            _slot("Mattekar-Windows.ucas", b"ucas")]
    loose = [_slot(authority.SIDECAR_NAME, policy_bytes),
             _slot("Content/BaseThing.uasset", b"thing")]
    table = artifact.ArtifactTable(
        catalog.PackRole.BASE, tuple(trio),
        tuple(sorted(loose, key=lambda entry: entry.relative_name.encode("ascii"))))
    parcel = envelope.PackEnvelope.create(
        pack_id="base-pack", role=catalog.PackRole.BASE, producer_id="mattekar-tools",
        producer_version="1.0.0", content_contract_min=1, content_contract_max=10,
        catalog_bytes=catalog_bytes, artifact_table_sha256=table.table_hash(),
        provenance={"derived_dat": 2})
    envelope_bytes = parcel.canonical_json()
    manifest = base_manifest.BasePackManifest.create(
        content_contract_revision=7, content_contract_min=1, content_contract_max=10,
        base_pack_id="base-pack", base_content_id=parcel.value["pack_content_id"],
        envelope=_slot(base_manifest.ENVELOPE_NAME, envelope_bytes),
        catalog_slot=_slot(base_manifest.CATALOG_NAME, catalog_bytes),
        containers=trio, loose=loose)
    return manifest, envelope_bytes, catalog_bytes, policy_bytes


def _local_pack(cookless: bool = False):
    catalog_bytes = build_valid_full()
    # cookless: a Local set with zero containers (loose corpora only, rev 8);
    # otherwise the hybrid pakchunk1 trio.
    trio = [] if cookless else [
        _slot("pakchunk1-Windows.pak", b"pak"),
        _slot("pakchunk1-Windows.utoc", b"utoc"),
        _slot("pakchunk1-Windows.ucas", b"ucas")]
    loose = [_slot("AcAssets/thing.uasset", b"thing")]
    table = artifact.ArtifactTable(catalog.PackRole.LOCAL, tuple(trio), tuple(loose))
    parcel = envelope.PackEnvelope.create(
        pack_id="local-pack", role=catalog.PackRole.LOCAL, producer_id="mattekar-tools",
        producer_version="1.0.0", content_contract_min=1, content_contract_max=10,
        catalog_bytes=catalog_bytes, artifact_table_sha256=table.table_hash(),
        provenance={"derived_dat": 2})
    envelope_bytes = parcel.canonical_json()
    capability = install_record.RequiredCapability(
        catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                         catalog.AssetIdentity.project_slug("base-cap")),
        hashlib.sha256(b"cap").digest())
    record = install_record.InstallRecord.create(
        state=install_record.InstallState.COMPLETE,
        accepted_contract_revision=8 if cookless else 7,
        accepted_contract_min=1, accepted_contract_max=10,
        built_against_base_content_id=hashlib.sha256(b"base").digest(),
        required_capabilities=[capability], local_pack_id="local-pack",
        local_content_id=parcel.value["pack_content_id"],
        envelope=_slot(install_record.ENVELOPE_NAME, envelope_bytes),
        catalog_slot=_slot(install_record.CATALOG_NAME, catalog_bytes),
        containers=trio, loose=loose, producer_id="mattekar-tools",
        producer_version="1.0.0", corpus_id=hashlib.sha256(b"corpus").digest(),
        commit_generation=5)
    return record, envelope_bytes, catalog_bytes


def _canon(value) -> bytes:
    return strict_json.canonical_bytes(value, label="fixture")


def _compact(value) -> bytes:
    return (json.dumps(
        value, sort_keys=True, ensure_ascii=True, allow_nan=False,
        separators=(",", ":")) + "\n").encode("ascii")


def _load(data: bytes) -> dict:
    return json.loads(data.decode("ascii"))


def _dup(data: bytes) -> bytes:
    body = data.decode("ascii").rstrip()
    return (body[:-1] + ', "schema": "duplicate"}\n').encode("ascii")


def _flip_hex(value: str) -> str:
    return value[:-1] + ("0" if value[-1] != "0" else "1")


def record_fixture_specs():
    """Return (name, bytes, record_kind, expected_ok) for the shared record fixtures."""
    specs = []

    valid_authority = _valid_authority().canonical_json()
    authority_value = _load(valid_authority)
    checksum_bad = dict(authority_value)
    checksum_bad["policy_checksum"] = _flip_hex(authority_value["policy_checksum"])
    unknown_mode = _load(valid_authority)
    unknown_mode["scope_defaults"] = [{
        "namespace": 5, "kind": None, "family": 0, "rendition": 0, "mode": 7}]
    coexistence = _load(valid_authority)
    coexistence["scope_defaults"] = [{
        "namespace": 0, "kind": None, "family": 0, "rendition": 2, "mode": 0}]
    overlap = _load(valid_authority)
    overlap["scope_defaults"] = [
        {"namespace": 5, "kind": None, "family": 0, "rendition": 0, "mode": 0},
        {"namespace": 5, "kind": 0, "family": 0, "rendition": 0, "mode": 0}]
    dup_exact = _load(valid_authority)
    dup_exact["exact_overrides"] = authority_value["exact_overrides"] * 2
    string_revision = _load(valid_authority)
    string_revision["content_contract_revision"] = "7"
    schema_case = _load(valid_authority)
    schema_case["schema"] = "MATTEKAR.RENDITION-AUTHORITY.V1"
    specs += [
        ("valid-authority.json", valid_authority, "authority", True),
        ("bad-authority-schema-case.json", _canon(schema_case), "authority", False),
        ("bad-authority-duplicate.json", _dup(valid_authority), "authority", False),
        ("bad-authority-checksum.json", _canon(checksum_bad), "authority", False),
        ("bad-authority-unknown-mode.json", _canon(unknown_mode), "authority", False),
        ("bad-authority-coexistence.json", _canon(coexistence), "authority", False),
        ("bad-authority-overlap.json", _canon(overlap), "authority", False),
        ("bad-authority-dup-exact.json", _canon(dup_exact), "authority", False),
        ("bad-authority-string-revision.json", _canon(string_revision), "authority", False),
    ]

    manifest = _base_pack()[0]
    valid_manifest = manifest.canonical_json()
    manifest_value = _load(valid_manifest)
    manifest_checksum = dict(manifest_value)
    manifest_checksum["manifest_checksum"] = _flip_hex(manifest_value["manifest_checksum"])
    reserved = _load(valid_manifest)
    reserved["loose"] = manifest_value["loose"] + [
        {"name": "rendition_manifest.json", "bytes": 1, "sha256": "00" * 32}]
    reserved_case = _load(valid_manifest)
    reserved_case["loose"] = manifest_value["loose"] + [
        {"name": "RENDITION_MANIFEST.JSON", "bytes": 1, "sha256": "00" * 32}]
    bad_envelope_name = _load(valid_manifest)
    bad_envelope_name["envelope"] = dict(manifest_value["envelope"], name="other.json")
    unsorted_loose = _load(valid_manifest)
    unsorted_loose["loose"] = list(reversed(manifest_value["loose"]))
    suffix_case = _load(valid_manifest)
    suffix_case["containers"][0]["name"] = "Mattekar-Windows.PAK"
    specs += [
        ("valid-base-manifest.json", valid_manifest, "manifest", True),
        ("bad-base-manifest-suffix-case.json", _canon(suffix_case), "manifest", False),
        ("bad-base-manifest-duplicate.json", _dup(valid_manifest), "manifest", False),
        ("bad-base-manifest-checksum.json", _canon(manifest_checksum), "manifest", False),
        ("bad-base-manifest-reserved.json", _canon(reserved), "manifest", False),
        ("bad-base-manifest-reserved-case.json", _canon(reserved_case), "manifest", False),
        ("bad-base-manifest-envelope-name.json", _canon(bad_envelope_name), "manifest", False),
        ("bad-base-manifest-unsorted.json", _canon(unsorted_loose), "manifest", False),
    ]

    record = _local_pack()[0]
    valid_install = record.canonical_json()
    install_value = _load(valid_install)
    install_checksum = dict(install_value)
    install_checksum["install_record_checksum"] = _flip_hex(install_value["install_record_checksum"])
    install_reserved = _load(valid_install)
    install_reserved["loose"] = install_value["loose"] + [
        {"name": "install.json", "bytes": 1, "sha256": "00" * 32}]
    install_version = _load(valid_install)
    install_version["record_version"] = 2
    dup_capability = _load(valid_install)
    dup_capability["required_capabilities"] = install_value["required_capabilities"] * 2
    number_packid = _load(valid_install)
    number_packid["local_pack_id"] = 5
    member_case = _load(valid_install)
    member_case["State"] = member_case.pop("state")
    # Cookless (zero-container) Local record is valid at rev 8; a partial trio
    # (two containers) is rejected -- the 0-or-3 rule.
    cookless_install = _local_pack(cookless=True)[0].canonical_json()
    partial_trio = _load(valid_install)
    partial_trio["containers"] = install_value["containers"][:2]
    specs += [
        ("valid-install.json", valid_install, "install", True),
        ("valid-install-cookless.json", cookless_install, "install", True),
        ("bad-install-partial-trio.json", _canon(partial_trio), "install", False),
        ("bad-install-member-case.json", _canon(member_case), "install", False),
        ("bad-install-duplicate.json", _dup(valid_install), "install", False),
        ("bad-install-checksum.json", _canon(install_checksum), "install", False),
        ("bad-install-reserved.json", _canon(install_reserved), "install", False),
        ("bad-install-version.json", _canon(install_version), "install", False),
        ("bad-install-dup-capability.json", _canon(dup_capability), "install", False),
        ("bad-install-number-packid.json", _canon(number_packid), "install", False),
    ]

    active = active_record.ActivePackRecord.create(
        commit_generation=record.value["commit_generation"],
        pack_id=record.value["local_pack_id"],
        content_id=record.value["local_content_id"],
        install_record_sha256=hashlib.sha256(valid_install).digest())
    valid_active = active.canonical_json()
    active_value = _load(valid_active)
    active_checksum = dict(active_value)
    active_checksum["active_checksum"] = _flip_hex(active_value["active_checksum"])
    bad_setpath = _load(valid_active)
    bad_setpath["set_relative_path"] = "Sets/deadbeef"
    bad_previous = _load(valid_active)
    bad_previous["previous_content_id"] = _flip_hex(active_value["content_id"])
    bad_previous["previous_generation"] = active_value["commit_generation"]
    active_version = _load(valid_active)
    active_version["record_version"] = 2
    string_generation = _load(valid_active)
    string_generation["commit_generation"] = "5"
    specs += [
        ("valid-active.json", valid_active, "active", True),
        ("bad-active-duplicate.json", _dup(valid_active), "active", False),
        ("bad-active-checksum.json", _canon(active_checksum), "active", False),
        ("bad-active-setpath.json", _canon(bad_setpath), "active", False),
        ("bad-active-previous.json", _canon(bad_previous), "active", False),
        ("bad-active-version.json", _canon(active_version), "active", False),
        ("bad-active-string-generation.json", _canon(string_generation), "active", False),
    ]
    return specs


def record_fixtures() -> dict[str, bytes]:
    return {name: payload for name, payload, _kind, _ok in record_fixture_specs()}


def provider_plan_fixture_specs():
    """Return (name, bytes, expected_ok) for shared provider/plan fixtures."""
    base = provider_plan.AcceptedPack(catalog.PackRole.BASE, "base", b"b" * 32)
    local = provider_plan.AcceptedPack(catalog.PackRole.LOCAL, "local", b"l" * 32)
    packs = [base, local]
    snapshot = provider_plan.catalog_snapshot_id(7, packs)
    mesh_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug("mesh"))
    texture_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.TEXTURE,
        catalog.AssetIdentity.project_slug("texture"))
    target_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug("target"))
    second_target_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("a"))
    dependencies = [
        provider_plan.ResolvedDependency(
            "mesh", mesh_key, catalog.Rendition.RESTORED, base.content_id, b"1" * 32),
        provider_plan.ResolvedDependency(
            "texture", texture_key, catalog.Rendition.CLASSIC, local.content_id, b"2" * 32),
    ]
    provider_id = provider_plan.provider_candidate_id(b"c" * 32, local.content_id, dependencies)
    base_provider_id = provider_plan.provider_candidate_id(b"d" * 32, base.content_id)
    requested = [catalog.Rendition.CLASSIC] * len(catalog.PresentationFamily)
    requested[int(catalog.PresentationFamily.WORLD_ART)] = catalog.Rendition.REMASTERED
    effective = list(requested)
    effective[int(catalog.PresentationFamily.WORLD_ART)] = catalog.Rendition.RESTORED
    assignment = provider_plan.TargetAssignment(
        catalog.PresentationFamily.WORLD_ART, target_key, provider_id)
    reason = provider_plan.ReasonRow(
        catalog.PresentationFamily.WORLD_ART, target_key, provider_plan.PlanReason.COMMON_LOWER)
    second_assignment = provider_plan.TargetAssignment(
        catalog.PresentationFamily.INTERFACE_ART, second_target_key, base_provider_id)
    second_reason = provider_plan.ReasonRow(
        catalog.PresentationFamily.INTERFACE_ART, second_target_key,
        provider_plan.PlanReason.EXACT)
    assignments = [second_assignment, assignment]
    reasons = [second_reason, reason]
    plan_hash = provider_plan.plan_hash(
        snapshot, requested, effective, None, assignments, reasons)
    chain_id = provider_plan.plan_chain_id([plan_hash])

    def vector_case(mask, requested_case, available, expected_effective, expected_reason,
                    compatibility=(), expected_tuple_id=None):
        return {
            "family_mask": mask,
            "requested": [int(row) for row in requested_case],
            "available": [[int(item) for item in row] for row in available],
            "compatibility": [{
                "requested": [int(item) for item in row.requested],
                "effective": [int(item) for item in row.effective],
            } for row in compatibility],
            "expected_effective": None if expected_effective is None else
                [int(row) for row in expected_effective],
            "expected_tuple_id": None if expected_tuple_id is None else expected_tuple_id.hex(),
            "expected_reason": int(expected_reason),
        }

    resolution_cases = []
    families = tuple(catalog.PresentationFamily)
    renditions = tuple(catalog.Rendition)
    for left, right in itertools.combinations(families, 2):
        mask = (1 << int(left)) | (1 << int(right))
        for left_request, right_request in itertools.product(renditions, repeat=2):
            requested_case = [catalog.Rendition.CLASSIC] * len(families)
            requested_case[int(left)] = left_request
            requested_case[int(right)] = right_request
            requested_case = tuple(requested_case)
            resolution_cases.append(vector_case(
                mask, requested_case, [requested_case], requested_case,
                provider_plan.PlanReason.EXACT))

            common = min(left_request, right_request)
            lower = list(requested_case)
            lower[int(left)] = common
            lower[int(right)] = common
            lower = tuple(lower)
            resolution_cases.append(vector_case(
                mask, requested_case, [lower], lower,
                provider_plan.PlanReason.EXACT if lower == requested_case else
                provider_plan.PlanReason.COMMON_LOWER))

            higher = list(requested_case)
            higher[int(left)] = catalog.Rendition.REMASTERED
            higher[int(right)] = catalog.Rendition.REMASTERED
            higher = tuple(higher)
            resolution_cases.append(vector_case(
                mask, requested_case, [higher],
                requested_case if higher == requested_case else None,
                provider_plan.PlanReason.EXACT if higher == requested_case else
                provider_plan.PlanReason.TERMINAL_MISSING))

    three_requested = [catalog.Rendition.CLASSIC] * len(families)
    three_requested[int(catalog.PresentationFamily.WORLD_ART)] = catalog.Rendition.REMASTERED
    three_requested[int(catalog.PresentationFamily.CHARACTERS)] = catalog.Rendition.RESTORED
    three_requested[int(catalog.PresentationFamily.ANIMATION)] = catalog.Rendition.REMASTERED
    three_requested = tuple(three_requested)
    three_effective = list(three_requested)
    three_effective[int(catalog.PresentationFamily.WORLD_ART)] = catalog.Rendition.RESTORED
    three_effective[int(catalog.PresentationFamily.ANIMATION)] = catalog.Rendition.CLASSIC
    three_effective = tuple(three_effective)
    three_tuple = catalog.CompatibilitySpec(three_requested, three_effective)
    resolution_cases.append(vector_case(
        (1 << int(catalog.PresentationFamily.WORLD_ART)) |
        (1 << int(catalog.PresentationFamily.CHARACTERS)) |
        (1 << int(catalog.PresentationFamily.ANIMATION)),
        three_requested, [three_effective], three_effective,
        provider_plan.PlanReason.EXPLICIT_TUPLE, [three_tuple], three_tuple.core_id()))
    all_requested = tuple(catalog.Rendition.REMASTERED for _ in families)
    all_restored = tuple(catalog.Rendition.RESTORED for _ in families)
    resolution_cases.append(vector_case(
        0xFF, all_requested, [all_restored], all_restored,
        provider_plan.PlanReason.COMMON_LOWER))

    def provider_case(mask, targets, dependency_masks, choices, expected_role,
                      compatibility=(), closure_ids=None):
        if closure_ids is None:
            closure_ids = [b"k" * 32] * len(choices)
        return {
            "family_mask": mask,
            "targets": [{
                "family": int(family), "mode": int(mode),
                "target_key": strict_json.key_to_json(target_key),
            } for family, mode, target_key in targets],
            "dependency_family_masks": list(dependency_masks),
            "compatibility": [{
                "requested": [int(item) for item in row.requested],
                "effective": [int(item) for item in row.effective],
            } for row in compatibility],
            "choices": [{"role": int(role), "closure_id": closure_id.hex()}
                        for role, closure_id in zip(choices, closure_ids)],
            "expected_role": None if expected_role is None else int(expected_role),
        }

    world_bit = 1 << int(catalog.PresentationFamily.WORLD_ART)
    interface_bit = 1 << int(catalog.PresentationFamily.INTERFACE_ART)
    character_bit = 1 << int(catalog.PresentationFamily.CHARACTERS)
    animation_bit = 1 << int(catalog.PresentationFamily.ANIMATION)
    effects_bit = 1 << int(catalog.PresentationFamily.EFFECTS)
    provider_world_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug("provider-world"))
    provider_interface_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("provider-interface"))
    provider_character_key = catalog.AssetKey(
        catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug("provider-character"))
    provider_compat_requested = [catalog.Rendition.CLASSIC] * len(families)
    provider_compat_requested[int(catalog.PresentationFamily.EFFECTS)] = \
        catalog.Rendition.RESTORED
    provider_compat_effective = list(provider_compat_requested)
    provider_compat_effective[int(catalog.PresentationFamily.EFFECTS)] = \
        catalog.Rendition.CLASSIC
    provider_compatibility = catalog.CompatibilitySpec(
        tuple(provider_compat_requested), tuple(provider_compat_effective))
    provider_cases = [
        provider_case(
            world_bit,
            [(catalog.PresentationFamily.WORLD_ART,
              authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE, provider_world_key)], (),
            [catalog.PackRole.BASE, catalog.PackRole.LOCAL], catalog.PackRole.LOCAL),
        provider_case(
            world_bit | interface_bit,
            [(catalog.PresentationFamily.WORLD_ART,
              authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE, provider_world_key),
             (catalog.PresentationFamily.INTERFACE_ART,
              authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL, provider_interface_key)], (),
            [catalog.PackRole.BASE, catalog.PackRole.LOCAL], None),
        provider_case(
            world_bit,
            [(catalog.PresentationFamily.WORLD_ART,
              authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE, provider_world_key)], (),
            [catalog.PackRole.LOCAL, catalog.PackRole.LOCAL], None),
        provider_case(
            character_bit,
            [(catalog.PresentationFamily.CHARACTERS, authority.AuthorityMode.LOCAL_ONLY,
              provider_character_key)],
            [animation_bit], [catalog.PackRole.LOCAL], None),
        provider_case(
            character_bit | animation_bit | effects_bit,
            [(catalog.PresentationFamily.CHARACTERS, authority.AuthorityMode.BASE_ONLY,
              provider_character_key)],
            [animation_bit], [catalog.PackRole.BASE], catalog.PackRole.BASE,
            [provider_compatibility]),
        provider_case(
            world_bit,
            [(catalog.PresentationFamily.WORLD_ART, authority.AuthorityMode.LOCAL_ONLY,
              provider_world_key)], (),
            [catalog.PackRole.BASE], None),
        provider_case(
            0,
            [(catalog.PresentationFamily.WORLD_ART, authority.AuthorityMode.BASE_ONLY,
              provider_world_key)], (), [catalog.PackRole.BASE], None),
        provider_case(world_bit, [], (), [catalog.PackRole.BASE], None),
        provider_case(
            world_bit,
            [(catalog.PresentationFamily.WORLD_ART, authority.AuthorityMode.BASE_ONLY,
              provider_world_key),
             (catalog.PresentationFamily.WORLD_ART, authority.AuthorityMode.BASE_ONLY,
              provider_world_key)], (), [catalog.PackRole.BASE], None),
        provider_case(
            world_bit | interface_bit,
            [(catalog.PresentationFamily.INTERFACE_ART, authority.AuthorityMode.BASE_ONLY,
              provider_interface_key),
             (catalog.PresentationFamily.WORLD_ART, authority.AuthorityMode.BASE_ONLY,
              provider_world_key)], (), [catalog.PackRole.BASE], None),
        provider_case(
            world_bit,
            [(catalog.PresentationFamily.WORLD_ART,
              authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL, provider_world_key)], (),
            [catalog.PackRole.BASE, catalog.PackRole.LOCAL], None,
            closure_ids=[b"k" * 32, b"m" * 32]),
    ]

    def pack_json(row):
        return {"role": int(row.role), "pack_id": row.pack_id,
                "content_id": row.content_id.hex()}

    def dependency_json(row):
        return {
            "label": row.label,
            "bundle_key": strict_json.key_to_json(row.bundle_key),
            "rendition": int(row.rendition),
            "pack_content_id": row.pack_content_id.hex(),
            "provider_candidate_id": row.provider_candidate_id.hex(),
        }

    valid = {
        "schema": provider_plan.FIXTURE_SCHEMA,
        "content_contract_revision": 7,
        "packs": [pack_json(row) for row in packs],
        "catalog_snapshot_id": snapshot.hex(),
          "provider_candidates": [
              {
                  "candidate_core_id": (b"c" * 32).hex(),
                  "pack_content_id": local.content_id.hex(),
                  "dependencies": [dependency_json(row) for row in dependencies],
                  "provider_candidate_id": provider_id.hex(),
              },
              {
                  "candidate_core_id": (b"d" * 32).hex(),
                  "pack_content_id": base.content_id.hex(),
                  "dependencies": [],
                  "provider_candidate_id": base_provider_id.hex(),
              },
          ],
        "requested": [int(row) for row in requested],
        "effective": [int(row) for row in effective],
        "selected_tuple_id": None,
          "assignments": [{
              "family": int(row.family),
              "target_key": strict_json.key_to_json(row.target_key),
              "provider_candidate_id": row.provider_candidate_id.hex(),
          } for row in assignments],
          "reasons": [{
              "family": int(row.family),
              "target_key": strict_json.key_to_json(row.target_key),
              "reason": int(row.reason),
          } for row in reasons],
        "plan_hash": plan_hash.hex(),
        "fallback_chain": [plan_hash.hex()],
          "plan_chain_id": chain_id.hex(),
          "provider_cases": provider_cases,
          "resolution_cases": resolution_cases,
    }
    reordered = json.loads(_canon(valid).decode("ascii"))
    reordered["packs"] = list(reversed(reordered["packs"]))
    reordered["provider_candidates"][0]["dependencies"] = list(reversed(
        reordered["provider_candidates"][0]["dependencies"]))
    reordered["provider_candidates"] = list(reversed(reordered["provider_candidates"]))
    reordered["assignments"] = list(reversed(reordered["assignments"]))
    reordered["reasons"] = list(reversed(reordered["reasons"]))
    reordered["provider_cases"] = list(reversed(reordered["provider_cases"]))
    reordered["resolution_cases"] = list(reversed(reordered["resolution_cases"][:3]))

    def invalid_copy():
        result = json.loads(_canon(valid).decode("ascii"))
        result["resolution_cases"] = result["resolution_cases"][:1]
        return result

    bad_snapshot = invalid_copy()
    bad_snapshot["catalog_snapshot_id"] = _flip_hex(valid["catalog_snapshot_id"])
    bad_provider = invalid_copy()
    bad_provider["provider_candidates"][0]["provider_candidate_id"] = _flip_hex(
        valid["provider_candidates"][0]["provider_candidate_id"])
    upward = invalid_copy()
    upward["requested"][int(catalog.PresentationFamily.WORLD_ART)] = int(catalog.Rendition.CLASSIC)
    bad_reason = invalid_copy()
    bad_reason["reasons"][0]["reason"] = 8
    duplicate_assignment = invalid_copy()
    duplicate_assignment["assignments"] *= 2
    unknown_assignment = invalid_copy()
    unknown_assignment["assignments"][0]["provider_candidate_id"] = (b"u" * 32).hex()
    bad_mask = invalid_copy()
    bad_mask["resolution_cases"][0]["family_mask"] = 0
    hidden_tuple = invalid_copy()
    hidden_case = hidden_tuple["resolution_cases"][0]
    hidden_case["family_mask"] = 1 << int(catalog.PresentationFamily.CHARACTERS)
    hidden_case["requested"] = [0] * len(catalog.PresentationFamily)
    hidden_case["requested"][int(catalog.PresentationFamily.ANIMATION)] = 2
    hidden_effective = list(hidden_case["requested"])
    hidden_effective[int(catalog.PresentationFamily.ANIMATION)] = 1
    hidden_case["available"] = [hidden_effective]
    hidden_case["compatibility"] = [{
        "requested": hidden_case["requested"], "effective": hidden_effective}]
    exact_invalid_tuple = invalid_copy()
    exact_case = exact_invalid_tuple["resolution_cases"][0]
    promoted = list(exact_case["requested"])
    promoted[int(catalog.PresentationFamily.ANIMATION)] = 1
    exact_case["compatibility"] = [{
        "requested": exact_case["requested"], "effective": promoted}]
    return [
        ("valid-provider-plan.json", _compact(valid), True),
        ("valid-provider-plan-reordered.json", _compact(reordered), True),
        ("bad-provider-plan-snapshot.json", _compact(bad_snapshot), False),
        ("bad-provider-plan-provider.json", _compact(bad_provider), False),
        ("bad-provider-plan-upward.json", _compact(upward), False),
        ("bad-provider-plan-reason.json", _compact(bad_reason), False),
        ("bad-provider-plan-duplicate-assignment.json", _compact(duplicate_assignment), False),
        ("bad-provider-plan-unknown-assignment.json", _compact(unknown_assignment), False),
        ("bad-provider-plan-family-mask.json", _compact(bad_mask), False),
        ("bad-provider-plan-hidden-tuple-family.json", _compact(hidden_tuple), False),
        ("bad-provider-plan-exact-invalid-tuple.json", _compact(exact_invalid_tuple), False),
    ]


def provider_plan_fixtures() -> dict[str, bytes]:
    return {name: payload for name, payload, _ok in provider_plan_fixture_specs()}


def write_fixtures(output: Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    expected = fixtures()
    expected.update(envelope_fixtures(expected["valid-full.mtrd"]))
    expected.update(record_fixtures())
    expected.update(provider_plan_fixtures())
    for path in (*output.glob("*.mtrd"), *output.glob("*.json")):
        if path.name not in expected:
            path.unlink()
    for name, payload in expected.items():
        (output / name).write_bytes(payload)
    preview_output = output / "p2-spell-icon-preview"
    preview_output.mkdir(parents=True, exist_ok=True)
    preview_expected = p2_spell_icon_preview_fixtures()
    for path in preview_output.iterdir():
        if path.is_file() and path.name not in preview_expected:
            path.unlink()
    for name, payload in preview_expected.items():
        (preview_output / name).write_bytes(payload)
    setup_preview_output = output / "p2-setup-mesh-preview"
    setup_preview_output.mkdir(parents=True, exist_ok=True)
    setup_preview_expected = p2_setup_mesh_preview_fixtures()
    for path in setup_preview_output.iterdir():
        if path.is_file() and path.name not in setup_preview_expected:
            path.unlink()
    for name, payload in setup_preview_expected.items():
        (setup_preview_output / name).write_bytes(payload)
    terrain_output = output / "restored-terrain-local"
    terrain_output.mkdir(parents=True, exist_ok=True)
    for name, payload in restored_terrain_local_fixtures().items():
        (terrain_output / name).write_bytes(payload)
    environment_output = output / "restored-environment-local"
    environment_output.mkdir(parents=True, exist_ok=True)
    for name, payload in restored_environment_local_fixtures().items():
        (environment_output / name).write_bytes(payload)


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    write_fixtures(args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
