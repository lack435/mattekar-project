"""Build the ADR 0028 P0 Classic-only catalog from current runtime manifests.

This adapter proves legacy key/path/count parity. It does not replace runtime
manifest readers and does not claim ADR 0027's product-family denominator.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import catalog_v1 as catalog
from tools.rendition import artifact_v1 as artifact
from tools.rendition import envelope_v1 as envelope
from tools.rendition import inventory

UE_TOOLS = str(ROOT / "ue" / "Tools")
sys.path.insert(0, UE_TOOLS)
try:
    import manifest_io
finally:
    sys.path.remove(UE_TOOLS)


DID = re.compile(r"0x([0-9A-Fa-f]{8})(?:_p([0-9]+))?\Z")
OBJECT_DID = re.compile(r"(?:^|/)([0-9A-Fa-f]{8})(?:\.|_)")
EXPECTED_PATH_MANIFESTS = {
    "cursor_assets.json",
    "envcell_meshes.json",
    "gfx_meshes.json",
    "item_icon_assets.json",
    "landblock_meshes.json",
    "override_assets.json",
    "palette_assets.json",
    "particle_assets.json",
    "portalspace_assets.json",
    "preworld_art.json",
    "setup_meshes.json",
    "sound_assets.json",
    "spell_icon_assets.json",
    "surface_assets.json",
    "terrain_splat.json",
}


class ClassicCatalogError(RuntimeError):
    """The legacy corpus cannot be represented without unexplained loss."""


def _slug(value: str) -> str:
    result = re.sub(r"[^a-z0-9.-]+", "-", value.lower()).strip("-.")
    if not result:
        result = "unnamed"
    if len(result) > 64:
        result = hashlib.sha256(result.encode("utf-8")).hexdigest()
    return result


def _did(value: str) -> tuple[int, int | None]:
    match = DID.fullmatch(value)
    if match is None:
        raise ClassicCatalogError(f"invalid DID key: {value!r}")
    return int(match.group(1), 16), (int(match.group(2)) if match.group(2) else None)


def _portal_key(kind: catalog.AssetKind, did: int, usage: str | None = None) -> catalog.AssetKey:
    qualifiers = ()
    if usage is not None:
        qualifiers = (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, _slug(usage)),)
    return catalog.AssetKey(
        catalog.Namespace.AC_PORTAL, kind, catalog.AssetIdentity.did32(did), qualifiers
    )


def _project_key(kind: catalog.AssetKind, name: str) -> catalog.AssetKey:
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR, kind, catalog.AssetIdentity.project_slug(_slug(name))
    )


def _walk_paths(value: object, pointer: tuple[str, ...] = ()):
    if isinstance(value, dict):
        for key, child in value.items():
            yield from _walk_paths(child, pointer + (str(key),))
    elif isinstance(value, list):
        for index, child in enumerate(value):
            yield from _walk_paths(child, pointer + (str(index),))
    elif isinstance(value, str) and value.startswith(("/Game/", "/AcBridge/")):
        yield pointer, value


def _stable_preworld_pointer(root: object, pointer: tuple[str, ...]) -> tuple[str, ...]:
    if (len(pointer) >= 3 and pointer[0] in ("heritages", "professions") and
            pointer[1].isdigit() and isinstance(root, dict)):
        entries = root.get(pointer[0])
        index = int(pointer[1])
        if isinstance(entries, list) and 0 <= index < len(entries):
            entry = entries[index]
            if isinstance(entry, dict) and isinstance(entry.get("key"), str):
                return (pointer[0], entry["key"], *pointer[2:])
    return pointer


class ClassicCatalogBuilder:
    def __init__(self, manifest_root: Path):
        self.root = manifest_root
        self.records: list[catalog.RecordSpec] = []
        self.bundle_records: dict[bytes, list[catalog.RecordSpec]] = defaultdict(list)
        self.bundle_keys: dict[bytes, catalog.AssetKey] = {}
        self.composite_preimages: dict[catalog.AssetKey, bytes] = {}
        self.source_references: dict[str, int] = defaultdict(int)
        self.emitted_records: dict[str, int] = defaultdict(int)
        self.seen_records: dict[tuple[bytes, bytes, int, str, bytes, int], bytes] = {}
        self.manifest_hashes: dict[str, bytes] = {}

    def _load(self, name: str) -> object:
        path = self.root / name
        value = inventory._load_json(path)
        self.manifest_hashes[name] = hashlib.sha256(path.read_bytes()).digest()
        return value

    def _composite(
        self,
        kind: catalog.AssetKind,
        recipe: str,
        components: list[catalog.AssetKey],
        parameters: list[tuple[str, str]],
    ) -> catalog.AssetKey:
        key, preimage = catalog.composite_key(kind, recipe, 1, components, parameters)
        previous = self.composite_preimages.setdefault(key, preimage)
        if previous != preimage:
            raise ClassicCatalogError("composite digest collision")
        return key

    def _add(
        self,
        manifest: str,
        key: catalog.AssetKey,
        family: catalog.PresentationFamily,
        path: str,
        expected_class: str,
        source_locator: str,
        *,
        bundle_key: catalog.AssetKey | None = None,
        provenance: catalog.ProvenanceKind = catalog.ProvenanceKind.DERIVED_DAT,
        payload_key: catalog.AssetKey | None = None,
        relation: catalog.ProvidesRelation = catalog.ProvidesRelation.NONE,
        provides_contract: str = "none",
        provides_contract_revision: int = 0,
    ) -> None:
        self.source_references[manifest] += 1
        bundle_key = bundle_key or key
        payload_key = payload_key or key
        dedupe = (
            payload_key.canonical_bytes(), key.canonical_bytes(), int(family), path,
            bundle_key.canonical_bytes(), 0
        )
        authoring = hashlib.sha256(
            b"MattekarLegacyManifestRowV1\0" + manifest.encode("ascii") + b"\0" +
            source_locator.encode("ascii") + b"\0" + path.encode("ascii")
        ).digest()
        row = catalog.RecordSpec(
            payload_key=payload_key,
            target_key=key,
            family=family,
            rendition=catalog.Rendition.CLASSIC,
            expected_class=expected_class,
            paths=(path,),
            bundle_key=bundle_key,
            source_hash=self.manifest_hashes[manifest],
            authoring_hash=authoring,
            recipe_id="legacy-manifest-adapter",
            recipe_revision=1,
            provenance=provenance,
            license_id="local-dat" if provenance != catalog.ProvenanceKind.PROJECT_AUTHORED else "mattekar-mit",
            relation=relation,
            provides_contract=provides_contract,
            provides_contract_revision=provides_contract_revision,
        )
        record_core_id = row.core_id()
        previous = self.seen_records.get(dedupe)
        if previous is not None:
            if previous != record_core_id:
                raise ClassicCatalogError("conflicting duplicate Classic record")
            return
        self.seen_records[dedupe] = record_core_id
        self.records.append(row)
        canonical_bundle = bundle_key.canonical_bytes()
        self.bundle_keys[canonical_bundle] = bundle_key
        self.bundle_records[canonical_bundle].append(row)
        self.emitted_records[manifest] += 1

    def _simple_did_map(
        self, name: str, kind: catalog.AssetKind, family: catalog.PresentationFamily,
        expected_class: str, usage: str | None = None,
    ) -> None:
        value = self._load(name)
        if not isinstance(value, dict):
            raise ClassicCatalogError(f"{name} is not an object")
        for source_key, path in value.items():
            if not isinstance(path, str):
                continue
            did, placement = _did(source_key)
            key = _portal_key(kind, did, usage)
            if placement is not None:
                qualifiers = list(key.qualifiers)
                qualifiers.append(catalog.AssetQualifier(
                    catalog.QualifierTag.PLACEMENT_VARIANT, placement
                ))
                qualifiers.sort(key=lambda row: int(row.tag))
                key = catalog.AssetKey(key.namespace, key.kind, key.identity, tuple(qualifiers))
            self._add(name, key, family, path, expected_class, source_key)

    def add_setup_meshes(self) -> None:
        self._simple_did_map(
            "setup_meshes.json", catalog.AssetKind.SETUP,
            catalog.PresentationFamily.WORLD_ART, "/Script/Engine.StaticMesh",
        )

    def add_gfx_meshes(self) -> None:
        name = "gfx_meshes.json"
        value = self._load(name)
        rows = value.get("gfx") if isinstance(value, dict) else None
        if not isinstance(rows, dict):
            raise ClassicCatalogError("gfx_meshes.json has no gfx object")
        for source_key, row in rows.items():
            if not isinstance(row, dict) or not isinstance(row.get("mesh"), str):
                continue
            did, _ = _did(source_key)
            self._add(name, _portal_key(catalog.AssetKind.GFX_OBJ, did, "piece"),
                      catalog.PresentationFamily.CHARACTERS, row["mesh"],
                      "/Script/Engine.StaticMesh", source_key + "/mesh")

    def add_icons_and_audio(self) -> None:
        for name, section, kind, family, expected, usage in (
            ("item_icon_assets.json", "icons", catalog.AssetKind.ICON,
             catalog.PresentationFamily.INTERFACE_ART, "/Script/Engine.Texture2D", "item"),
            ("spell_icon_assets.json", "icons", catalog.AssetKind.ICON,
             catalog.PresentationFamily.INTERFACE_ART, "/Script/Engine.Texture2D", "spell"),
            ("sound_assets.json", "sounds", catalog.AssetKind.WAVE,
             catalog.PresentationFamily.AUDIO_SOURCES, "/Script/Engine.SoundWave", None),
        ):
            value = self._load(name)
            rows = value.get(section) if isinstance(value, dict) else None
            if not isinstance(rows, dict):
                raise ClassicCatalogError(f"{name} has no {section} object")
            for source_key, path in rows.items():
                if not isinstance(path, str):
                    continue
                did, _ = _did(source_key)
                self._add(name, _portal_key(kind, did, usage), family, path, expected, source_key)

    def add_contextual_manifests(self) -> None:
        adapters = {
            "envcell_meshes.json": (catalog.AssetKind.GFX_OBJ, catalog.PresentationFamily.WORLD_ART,
                                     "/Script/Engine.StaticMesh", "envcell-shape"),
            "landblock_meshes.json": (catalog.AssetKind.GFX_OBJ, catalog.PresentationFamily.WORLD_ART,
                                       "/Script/Engine.StaticMesh", "landblock-mesh"),
        }
        for name, (kind, family, expected, recipe) in adapters.items():
            value = self._load(name)
            if not isinstance(value, dict):
                raise ClassicCatalogError(f"{name} is not an object")
            for source_key, path in value.items():
                if not isinstance(path, str):
                    continue
                key = self._composite(kind, recipe, [], [("source", _slug(source_key))])
                self._add(name, key, family, path, expected, source_key)

    def add_cursor_and_preworld(self) -> None:
        name = "cursor_assets.json"
        value = self._load(name)
        variants = value.get("variants") if isinstance(value, dict) else None
        if not isinstance(variants, list):
            raise ClassicCatalogError("cursor_assets.json has no variants array")
        for index, row in enumerate(variants):
            if not isinstance(row, dict) or not isinstance(row.get("texture"), str):
                continue
            source_value = row.get("source_did")
            components = []
            if isinstance(source_value, str) and DID.fullmatch(source_value):
                components.append(_portal_key(catalog.AssetKind.ICON, int(source_value, 16)))
            params = [("row", hashlib.sha256(json.dumps(
                {key: value for key, value in row.items() if key != "texture"},
                sort_keys=True, separators=(",", ":")
            ).encode("utf-8")).hexdigest())]
            key = self._composite(catalog.AssetKind.UI_ART, "cursor-variant", components, params)
            self._add(name, key, catalog.PresentationFamily.INTERFACE_ART, row["texture"],
                      "/Script/Engine.Texture2D", f"variants/{index}/texture")

        name = "preworld_art.json"
        value = self._load(name)
        for pointer, path in _walk_paths(value):
            pointer = _stable_preworld_pointer(value, pointer)
            match = OBJECT_DID.search(path)
            components = []
            if match:
                components.append(_portal_key(catalog.AssetKind.ICON, int(match.group(1), 16)))
            pointer_hash = hashlib.sha256("/".join(pointer).encode("utf-8")).hexdigest()
            key = self._composite(catalog.AssetKind.UI_ART, "preworld-art", components,
                                  [("pointer", pointer_hash)])
            self._add(name, key, catalog.PresentationFamily.INTERFACE_ART, path,
                      "/Script/Engine.Texture2D", "/".join(pointer))

    def add_material_and_effect_assets(
        self, allowed_missing_manifests: frozenset[str] = frozenset()
    ) -> None:
        specifications = {
            "override_assets.json": catalog.PresentationFamily.CHARACTERS,
            "palette_assets.json": catalog.PresentationFamily.CHARACTERS,
            "particle_assets.json": catalog.PresentationFamily.EFFECTS,
            "portalspace_assets.json": catalog.PresentationFamily.EFFECTS,
            "surface_assets.json": catalog.PresentationFamily.ENVIRONMENT,
            "terrain_splat.json": catalog.PresentationFamily.WORLD_ART,
        }
        for name, family in specifications.items():
            if name in allowed_missing_manifests and not (self.root / name).is_file():
                continue
            value = self._load(name)
            for pointer, path in _walk_paths(value):
                leaf = pointer[-1]
                source_did = next((part for part in reversed(pointer) if DID.fullmatch(part)), None)
                expected = "/Script/Engine.MaterialInterface"
                kind = catalog.AssetKind.EFFECT if family == catalog.PresentationFamily.EFFECTS else catalog.AssetKind.SURFACE
                lower_path = path.lower()
                if "staticmeshes" in lower_path or leaf == "tunnel_mesh" or leaf == "mesh":
                    expected = "/Script/Engine.StaticMesh"
                    kind = catalog.AssetKind.GFX_OBJ
                elif leaf == "array":
                    expected = "/Script/Engine.Texture2DArray"
                    kind = catalog.AssetKind.TEXTURE
                elif ("textures" in pointer or
                      leaf in {"tex", "swirl_outer", "swirl_inner", "index", "idx", "wt"}):
                    expected = "/Script/Engine.Texture2D"
                    kind = catalog.AssetKind.TEXTURE
                elif leaf in {"mpc", "weather_mpc", "biome_motion_mpc"}:
                    expected = "/Script/Engine.MaterialParameterCollection"
                if source_did:
                    did, _ = _did(source_did)
                    key = _portal_key(kind, did, f"{name[:-5]}-{leaf}")
                else:
                    key = _project_key(kind, f"{name[:-5]}-{leaf}")
                provenance = (catalog.ProvenanceKind.DERIVED_DAT if source_did else
                              catalog.ProvenanceKind.PROJECT_AUTHORED)
                self._add(name, key, family, path, expected, "/".join(pointer),
                          provenance=provenance)


    def build(
        self, expected_source_count: int | None = None,
        allowed_extra_manifests: tuple[str, ...] = (),
        allowed_missing_manifests: tuple[str, ...] = (),
    ) -> tuple[catalog.CatalogBuildResult, envelope.PackEnvelope, dict[str, object]]:
        self.add_setup_meshes()
        self.add_gfx_meshes()
        self.add_icons_and_audio()
        self.add_contextual_manifests()
        self.add_cursor_and_preworld()
        allowed_missing = frozenset(allowed_missing_manifests)
        unknown_missing = allowed_missing - EXPECTED_PATH_MANIFESTS
        if unknown_missing:
            raise ClassicCatalogError(
                f"allowed missing manifests are not catalog inputs: {sorted(unknown_missing)}")
        self.add_material_and_effect_assets(allowed_missing)
        present = {path.name for path in self.root.glob("*.json")
                   if any(True for _ in _walk_paths(inventory._load_json(path)))}
        expected_present = ((EXPECTED_PATH_MANIFESTS - allowed_missing) |
                            set(allowed_extra_manifests))
        if present != expected_present:
            raise ClassicCatalogError(
                f"unexplained payload manifest set: missing={sorted(expected_present - present)} "
                f"new={sorted(present - expected_present)}"
            )
        bundles = []
        for canonical_key, rows in self.bundle_records.items():
            members = tuple(sorted(
                (catalog.BundleMemberSpec(row.core_id()) for row in rows),
                key=lambda member: (int(member.kind), member.record_core_id),
            ))
            mask = 0
            for row in rows:
                mask |= 1 << int(row.family)
            bundles.append(catalog.BundleSpec(
                key=self.bundle_keys[canonical_key],
                rendition=catalog.Rendition.CLASSIC,
                family_mask=mask,
                members=members,
                recipe_id="legacy-classic-bundle",
                recipe_revision=1,
            ))
        self.bundles = tuple(bundles)
        result = catalog.build_catalog(self.records, self.bundles, self.composite_preimages)
        provenance_counts = defaultdict(int)
        provenance_names = {
            catalog.ProvenanceKind.DIRECT_DAT: "direct_dat",
            catalog.ProvenanceKind.DERIVED_DAT: "derived_dat",
            catalog.ProvenanceKind.PROJECT_AUTHORED: "project_authored",
            catalog.ProvenanceKind.CLEAN_ROOM: "clean_room",
        }
        for row in self.records:
            provenance_counts[provenance_names[row.provenance]] += 1
        expected_class_counts = defaultdict(int)
        key_shape_counts = defaultdict(int)
        for row in self.records:
            expected_class_counts[row.expected_class] += 1
            key_shape_counts[
                f"{row.payload_key.namespace.name.lower()}/"
                f"{row.payload_key.kind.name.lower()}/"
                f"{row.family.name.lower()}"
            ] += 1
        bundle_family_masks = defaultdict(int)
        for bundle in bundles:
            bundle_family_masks[f"0x{bundle.family_mask:02x}"] += 1
        pack_envelope = envelope.PackEnvelope.create(
            pack_id="classic-parity",
            role=catalog.PackRole.DEVELOPMENT,
            producer_id="mattekar-tools",
            producer_version="1.0.0",
            # Keep the executable-facing Development overlay on the live ADR 0028
            # content contract. Historical P0 fixtures retain their own revision.
            content_contract_min=7,
            content_contract_max=7,
            catalog_bytes=result.data,
            artifact_table_sha256=artifact.ArtifactTable(
                catalog.PackRole.DEVELOPMENT
            ).table_hash(),
            provenance=dict(provenance_counts),
        )
        report = {
            "schema": "mattekar.classic-catalog-parity.v1",
            "catalog_bytes": len(result.data),
            "catalog_sha256": result.catalog_hash.hex(),
            "bundle_count": result.bundle_count,
            "emitted_record_count": result.record_count,
            "path_reference_count": result.path_reference_count,
            "pack_content_id": pack_envelope.value["pack_content_id"],
            "source_path_reference_count": sum(self.source_references.values()),
            "deduplicated_source_reference_count": sum(self.source_references.values()) - result.record_count,
            "expected_class_counts": dict(sorted(expected_class_counts.items())),
            "key_shape_counts": dict(sorted(key_shape_counts.items())),
            "bundle_family_mask_counts": dict(sorted(bundle_family_masks.items())),
            "cross_family_bundle_count": sum(
                count for mask, count in bundle_family_masks.items()
                if int(mask, 16).bit_count() > 1
            ),
            "per_manifest": {
                name: {
                    "emitted_records": self.emitted_records[name],
                    "source_path_references": self.source_references[name],
                }
                for name in sorted(self.source_references)
            },
        }
        if (expected_source_count is not None and
                report["source_path_reference_count"] != expected_source_count):
            raise ClassicCatalogError(
                f"Classic source parity changed: {report['source_path_reference_count']} "
                f"!= {expected_source_count}"
            )
        if result.path_reference_count != result.record_count:
            raise ClassicCatalogError("every P0 Classic record must carry exactly one path")
        return result, pack_envelope, report


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest_root", type=Path)
    parser.add_argument("--catalog", type=Path, required=True)
    parser.add_argument("--envelope", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    result, pack_envelope, report = ClassicCatalogBuilder(args.manifest_root.resolve()).build()
    args.catalog.parent.mkdir(parents=True, exist_ok=True)
    args.catalog.write_bytes(result.data)
    args.envelope.parent.mkdir(parents=True, exist_ok=True)
    args.envelope.write_bytes(pack_envelope.canonical_json())
    manifest_io.write_json_atomic(
        args.report, report, indent=2, encoding="ascii", newline="\n",
        trailing_newline=True, sort_keys=True, allow_nan=False,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
