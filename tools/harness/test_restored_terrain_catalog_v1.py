"""Restored World Art terrain and Restored Environment as Local providers (issue #1682).

The Local set a player's machine builds must offer WORLD_ART and ENVIRONMENT at Restored (so the
coordinator can elevate both families), the committed Base authority must admit those Local
records, and the Base itself must carry no DAT-derived Restored record for either family.
"""

import hashlib
import json
import tempfile
import unittest
from pathlib import Path

from tools.biome import provider_catalog_v1 as restored_environment
from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog
from tools.rendition import catalog_v2
from tools.rendition import install_record_v1 as install_record
from tools.rendition import production_pack_v1 as production
from tools.rendition.combined_install_v1 import build_combined_catalog
from tools.world_art import restored_terrain_catalog as rtc
from tools.environment import restored_sky_catalog as rsc
from tools.harness.restored_texture_fixtures import write_restored_manifests

_REPO = Path(__file__).resolve().parents[2]
_BASE = _REPO / "ue" / "Content" / "Mattekar" / "Rendition" / "Base"
_REVIEWED_BINDINGS = _REPO / "tools" / "biome" / "data" / "species_bindings_v1.json"


def classic_terrain_array_key() -> catalog.AssetKey:
    """The Classic terrain-array target key, reconstructed independently: classic_catalog
    emits the terrain_splat.json 'array' leaf as _project_key(TEXTURE, "terrain_splat-array"),
    whose _slug() maps the underscore to a dash."""
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.TEXTURE,
        catalog.AssetIdentity.project_slug("terrain-splat-array"),
    )


def catalog_records(data: bytes):
    """(family, rendition, target key, payload key) for every record of a v1 or v2 catalog."""
    schema = int.from_bytes(data[4:6], "little")
    parsed = catalog_v2.parse_mtrd(data).base if schema == 2 else catalog.parse_mtrd(data)
    section = parsed.sections[catalog.SectionKind.RECORDS]
    rows = []
    for index in range(section.count):
        row = catalog.RECORD_STRUCT.unpack_from(section.payload, index * catalog.RECORD_STRUCT.size)
        rows.append((catalog.PresentationFamily(row[3]), catalog.Rendition(row[4]),
                     parsed.keys[row[2]], parsed.keys[row[1]]))
    return rows


def family_mask(rows, family: catalog.PresentationFamily) -> int:
    mask = 0
    for row_family, rendition, _target, _payload in rows:
        if row_family == family:
            mask |= 1 << int(rendition)
    return mask


def write_fixture_loose_root(loose_root: Path) -> Path:
    """Every runtime loose file as placeholder bytes, except the biome species bindings, which
    the Local catalog reads: those are the reviewed bindings the biome producer copies in."""
    for name in production.RUNTIME_LOOSE_FILES:
        path = loose_root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x" + name.encode("ascii"))
    (loose_root / restored_environment.BINDINGS_RELATIVE_PATH).write_bytes(
        _REVIEWED_BINDINGS.read_bytes())
    write_restored_manifests(loose_root)
    return loose_root


class RestoredTerrainFamilyTests(unittest.TestCase):
    def test_one_derived_world_art_restored_record_on_the_classic_target(self):
        records, bundles = rtc.family_specs()
        catalog.build_catalog(records, bundles)
        self.assertEqual((len(records), len(bundles)), (1, 1))
        record = records[0]
        self.assertEqual(record.family, catalog.PresentationFamily.WORLD_ART)
        self.assertEqual(record.rendition, catalog.Rendition.RESTORED)
        self.assertEqual(record.provenance, catalog.ProvenanceKind.DERIVED_DAT)
        self.assertEqual(record.license_id, "local-dat")
        self.assertEqual(record.target_key.canonical_bytes(),
                         classic_terrain_array_key().canonical_bytes())
        self.assertTrue(record.paths[0].startswith("/Game/AcAssets/"))

    def test_the_array_is_a_runtime_loose_artifact(self):
        self.assertIn(rtc.ARTIFACT_NAME, production.RUNTIME_LOOSE_FILES)


class RestoredLocalSetTests(unittest.TestCase):
    """Build the Local set the player's installer builds, from a fixture loose root."""

    def _local_set(self, root: Path):
        loose_root = write_fixture_loose_root(root / "AcAssets")
        catalog_path = build_combined_catalog(
            root / "work" / install_record.CATALOG_NAME, loose_root)
        return production.assemble_local_candidate(
            catalog_path=catalog_path,
            loose_root=loose_root,
            work_root=root / "work",
            built_against_base_content_id=hashlib.sha256(b"base").digest(),
            corpus=hashlib.sha256(catalog_path.read_bytes()).digest(),
            commit_generation=1,
        )

    def _local_rows(self):
        with tempfile.TemporaryDirectory() as temporary:
            candidate = self._local_set(Path(temporary))
            local_catalog = candidate.sources[install_record.CATALOG_NAME].read_bytes()
            loose_names = {entry.relative_name for entry in candidate.install.loose}
        return catalog_records(local_catalog), loose_names

    def test_local_set_offers_restored_world_art_admitted_by_the_committed_base(self):
        rows, loose_names = self._local_rows()
        self.assertIn(f"AcAssets/{rtc.ARTIFACT_NAME}", loose_names)
        self.assertTrue(family_mask(rows, catalog.PresentationFamily.WORLD_ART)
                        & (1 << int(catalog.Rendition.RESTORED)))

        policy = authority.parse((_BASE / authority.SIDECAR_NAME).read_bytes())
        restored = [(family, rendition, key) for family, rendition, key, _payload in rows
                    if family == catalog.PresentationFamily.WORLD_ART
                    and rendition == catalog.Rendition.RESTORED]
        self.assertEqual(len(restored), 1)
        for family, rendition, key in restored:
            self.assertEqual(policy.resolve(key, family, rendition),
                             authority.AuthorityMode.LOCAL_ONLY)

    def test_local_set_offers_restored_environment_admitted_by_the_committed_base(self):
        rows, loose_names = self._local_rows()
        self.assertIn(f"AcAssets/{restored_environment.BINDINGS_RELATIVE_PATH.as_posix()}",
                      loose_names)
        self.assertTrue(family_mask(rows, catalog.PresentationFamily.ENVIRONMENT)
                        & (1 << int(catalog.Rendition.RESTORED)))

        policy = authority.parse((_BASE / authority.SIDECAR_NAME).read_bytes())
        restored = [(family, rendition, key, payload) for family, rendition, key, payload in rows
                    if family == catalog.PresentationFamily.ENVIRONMENT
                    and rendition == catalog.Rendition.RESTORED]
        # Bound species plus the placement-set parent and the Restored star tile; omissions have
        # no mesh catalog row.
        self.assertEqual(len(restored), len(json.loads(_REVIEWED_BINDINGS.read_bytes())["records"]) + 2)
        for family, rendition, key, _payload in restored:
            self.assertEqual(policy.resolve(key, family, rendition),
                             authority.AuthorityMode.LOCAL_ONLY)
        setups = {payload.identity.value for _family, _rendition, _key, payload in restored
                  if payload.namespace == catalog.Namespace.AC_PORTAL
                  and payload.kind == catalog.AssetKind.SETUP}
        self.assertEqual(setups, {
            int(row["setup_did"], 16)
            for row in json.loads(_REVIEWED_BINDINGS.read_bytes())["records"]})

    def test_committed_base_carries_no_dat_derived_restored_record(self):
        # DAT-derived Restored terrain and Environment are generated on the player's machine
        # (ADR 0004); the Base only authorizes them.
        rows = catalog_records((_BASE / "rendition_catalog.bin").read_bytes())
        self.assertFalse(any(
            family in (catalog.PresentationFamily.WORLD_ART, catalog.PresentationFamily.ENVIRONMENT,
                       catalog.PresentationFamily.EFFECTS, catalog.PresentationFamily.INTERFACE_ART)
            and rendition == catalog.Rendition.RESTORED
            for family, rendition, _key, _payload in rows))

    def test_local_set_offers_restored_particles_and_icons_admitted_by_base(self):
        rows, loose_names = self._local_rows()
        self.assertIn("AcAssets/runtime-restored-textures.accontent", loose_names)
        policy = authority.parse((_BASE / authority.SIDECAR_NAME).read_bytes())
        for family, expected in ((catalog.PresentationFamily.EFFECTS, 3),
                                 (catalog.PresentationFamily.INTERFACE_ART, 2)):
            self.assertTrue(family_mask(rows, family) & (1 << int(catalog.Rendition.RESTORED)))
            restored = [key for row_family, rendition, key, _ in rows
                        if row_family == family and rendition == catalog.Rendition.RESTORED]
            self.assertEqual(len(restored), expected)
            for key in restored:
                self.assertEqual(policy.resolve(key, family, catalog.Rendition.RESTORED),
                                 authority.AuthorityMode.LOCAL_ONLY)

    def test_local_set_offers_the_restored_star_tile_admitted_by_base(self):
        rows, loose_names = self._local_rows()
        self.assertIn(f"AcAssets/{rsc.MANIFEST_NAME}", loose_names)
        policy = authority.parse((_BASE / authority.SIDECAR_NAME).read_bytes())
        (target, family, rendition), = rsc.production_authority_targets()
        offered = [key for row_family, row_rendition, key, _ in rows
                   if (row_family, row_rendition) == (family, rendition)
                   and key.canonical_bytes() == target.canonical_bytes()]
        self.assertEqual(len(offered), 1)
        self.assertEqual(policy.resolve(offered[0], family, rendition),
                         authority.AuthorityMode.LOCAL_ONLY)


if __name__ == "__main__":
    unittest.main()
