import dataclasses
import hashlib
import pathlib
import struct
import unittest

from tools.rendition import catalog_v1 as catalog
from tools.rendition import make_fixtures


ROOT = pathlib.Path(__file__).resolve().parents[2]


class AssetKeyV1Tests(unittest.TestCase):
    def test_did_key_has_frozen_bytes_and_diagnostic(self):
        key = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x0200004E),
        )
        self.assertEqual(key.diagnostic(), "ac.portal/setup/0x0200004E")
        self.assertEqual(
            key.canonical_bytes(),
            struct.pack("<HBBBBHHI", 1, 0, 0, 0, 0, 0, 0, 0x0200004E),
        )

    def test_qualifiers_are_typed_sorted_and_unique(self):
        key = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x0200185A),
            (catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 17),),
        )
        self.assertEqual(
            key.diagnostic(), "ac.portal/setup/0x0200185A/placement/17"
        )
        with self.assertRaisesRegex(catalog.CatalogError, "canonical tag order"):
            catalog.AssetKey(
                catalog.Namespace.AC_PORTAL,
                catalog.AssetKind.SETUP,
                catalog.AssetIdentity.did32(1),
                (
                    catalog.AssetQualifier(catalog.QualifierTag.ANIMATION_STATE, 1),
                    catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 2),
                ),
            ).canonical_bytes()
        with self.assertRaisesRegex(catalog.CatalogError, "duplicate"):
            catalog.AssetKey(
                catalog.Namespace.AC_PORTAL,
                catalog.AssetKind.SETUP,
                catalog.AssetIdentity.did32(1),
                (
                    catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 1),
                    catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 2),
                ),
            ).canonical_bytes()

    def test_namespaces_reject_the_wrong_identity_variant(self):
        with self.assertRaisesRegex(catalog.CatalogError, "CompositeDigest"):
            catalog.AssetKey(
                catalog.Namespace.AC_COMPOSITE,
                catalog.AssetKind.ANIMATION,
                catalog.AssetIdentity.did32(0x03000001),
            ).canonical_bytes()
        with self.assertRaisesRegex(catalog.CatalogError, "ProjectSlug"):
            catalog.AssetKey(
                catalog.Namespace.MATTEKAR,
                catalog.AssetKind.UI_ART,
                catalog.AssetIdentity.did32(1),
            ).canonical_bytes()

    def test_raw_integer_enums_do_not_enter_producer_bytes(self):
        with self.assertRaisesRegex(catalog.CatalogError, "unknown enum"):
            catalog.AssetKey(
                99, catalog.AssetKind.SETUP, catalog.AssetIdentity.did32(1)
            ).canonical_bytes()
        with self.assertRaisesRegex(catalog.CatalogError, "unknown enum"):
            catalog.AssetKey(
                catalog.Namespace.AC_PORTAL, 99, catalog.AssetIdentity.did32(1)
            ).canonical_bytes()

    def test_language_locale_is_canonical_ascii(self):
        key = catalog.AssetKey(
            catalog.Namespace.AC_LANGUAGE,
            catalog.AssetKind.UI_ART,
            catalog.AssetIdentity.did32(0x23000001),
            language_locale="en-US",
        )
        self.assertEqual(key.diagnostic(), "ac.language.en-US/ui-art/0x23000001")
        for bad in ("EN-us", "en_US", "en-\N{SNOWMAN}"):
            with self.subTest(bad=bad), self.assertRaises(catalog.CatalogError):
                catalog.AssetKey(
                    catalog.Namespace.AC_LANGUAGE,
                    catalog.AssetKind.UI_ART,
                    catalog.AssetIdentity.did32(1),
                    language_locale=bad,
                ).canonical_bytes()


class MtrdContainerV1Tests(unittest.TestCase):
    def minimal_image(self):
        strings, _ = catalog.encode_string_section(["/Game/A.A", "/Script/Engine.Texture2D"])
        key = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.TEXTURE,
            catalog.AssetIdentity.did32(0x06000001),
        )
        keys, _ = catalog.encode_key_section([key])
        sections = catalog.empty_sections()
        sections[catalog.SectionKind.STRINGS] = strings
        sections[catalog.SectionKind.KEYS] = keys
        return catalog.encode_mtrd(sections), key

    def test_minimal_container_round_trips(self):
        encoded, key = self.minimal_image()
        parsed = catalog.parse_mtrd(encoded)
        self.assertEqual(parsed.strings, ("/Game/A.A", "/Script/Engine.Texture2D"))
        self.assertEqual(parsed.keys, (key,))
        self.assertEqual(len(encoded) % 8, 0)

    def test_header_truncation_and_wrong_file_length_fail(self):
        encoded, _ = self.minimal_image()
        with self.assertRaises(catalog.CatalogError):
            catalog.parse_mtrd(encoded[:63])
        damaged = bytearray(encoded)
        struct.pack_into("<Q", damaged, 8, len(encoded) + 1)
        with self.assertRaisesRegex(catalog.CatalogError, "header"):
            catalog.parse_mtrd(bytes(damaged))

    def test_overlap_stride_and_nonzero_padding_fail(self):
        encoded, _ = self.minimal_image()
        overlap = bytearray(encoded)
        first_descriptor = catalog.MTRD_HEADER_BYTES
        struct.pack_into("<Q", overlap, first_descriptor + 8, 64)
        with self.assertRaisesRegex(catalog.CatalogError, "overlap"):
            catalog.parse_mtrd(bytes(overlap))

        bad_stride = bytearray(encoded)
        record_descriptor = catalog.MTRD_HEADER_BYTES + 2 * catalog.MTRD_SECTION.size
        struct.pack_into("<I", bad_stride, record_descriptor + 28, 143)
        with self.assertRaisesRegex(catalog.CatalogError, "stride"):
            catalog.parse_mtrd(bytes(bad_stride))

        padded = bytearray(encoded)
        first = catalog.MTRD_SECTION.unpack_from(padded, first_descriptor)
        first_end = first[3] + first[4]
        second_descriptor = first_descriptor + catalog.MTRD_SECTION.size
        second = catalog.MTRD_SECTION.unpack_from(padded, second_descriptor)
        self.assertLess(first_end, second[3])
        padded[first_end] = 1
        with self.assertRaisesRegex(catalog.CatalogError, "padding"):
            catalog.parse_mtrd(bytes(padded))

    def test_variable_sections_reject_duplicate_and_trailing_entries(self):
        duplicate_strings = catalog.CatalogSection(
            catalog.SectionKind.STRINGS,
            struct.pack("<I1sI1s", 1, b"a", 1, b"a"),
            2,
        )
        sections = catalog.empty_sections()
        sections[catalog.SectionKind.STRINGS] = duplicate_strings
        with self.assertRaisesRegex(catalog.CatalogError, "unique"):
            catalog.parse_mtrd(catalog.encode_mtrd(sections))

        trailing = catalog.CatalogSection(
            catalog.SectionKind.STRINGS, struct.pack("<I1s", 1, b"a") + b"x", 1
        )
        sections[catalog.SectionKind.STRINGS] = trailing
        with self.assertRaisesRegex(catalog.CatalogError, "trailing"):
            catalog.parse_mtrd(catalog.encode_mtrd(sections))

    def test_shared_fixture_set_has_one_valid_and_bounded_failures(self):
        images = make_fixtures.fixtures()
        parsed = catalog.parse_mtrd(images["valid-minimal.mtrd"])
        self.assertEqual(len(parsed.keys), 1)
        for name, image in images.items():
            if name in {"valid-minimal.mtrd", "valid-full.mtrd"}:
                catalog.parse_mtrd(image)
                continue
            with self.subTest(name=name), self.assertRaises(catalog.CatalogError):
                catalog.parse_mtrd(image)

    def test_shared_graph_fixtures_reach_the_intended_validator(self):
        images = make_fixtures.fixtures()
        expected = {
            "bad-dependency-missing.mtrd": "closure is missing",
            "bad-dependency-cycle.mtrd": "contains a cycle",
            "bad-family-closure.mtrd": "transitive closure",
        }
        for name, message in expected.items():
            with self.subTest(name=name), self.assertRaisesRegex(
                    catalog.CatalogError, message):
                catalog.parse_mtrd(images[name])


class CatalogBuilderV1Tests(unittest.TestCase):
    def record(self, did, family, path, bundle_key, rendition=catalog.Rendition.CLASSIC):
        key = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.ICON,
            catalog.AssetIdentity.did32(did),
        )
        return catalog.RecordSpec(
            payload_key=key,
            target_key=key,
            family=family,
            rendition=rendition,
            expected_class="/Script/Engine.Texture2D",
            paths=(path,),
            bundle_key=bundle_key,
            source_hash=hashlib.sha256(b"source" + did.to_bytes(4, "little")).digest(),
            authoring_hash=hashlib.sha256(path.encode("ascii")).digest(),
            recipe_id="test-fixture",
            recipe_revision=1,
            provenance=catalog.ProvenanceKind.DERIVED_DAT,
            license_id="local-dat",
        )

    def test_a_record_with_a_mutable_hash_is_never_answered_from_a_stale_core_id(self):
        # core_id and validate are kept on a record whose fields are all immutable; one built
        # with a bytearray must reflect a later change to it, as before the cache existed.
        bundle_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR, catalog.AssetKind.UI_ART,
            catalog.AssetIdentity.project_slug("test-bundle"))
        frozen = self.record(0x06000001, catalog.PresentationFamily.INTERFACE_ART, "/Game/A.A", bundle_key)
        self.assertIs(frozen.core_id(), frozen.core_id())
        mutable_hash = bytearray(frozen.source_hash)
        mutable = dataclasses.replace(frozen, source_hash=mutable_hash)
        first = mutable.core_id()
        self.assertEqual(first, frozen.core_id())
        mutable_hash[0] ^= 0xFF
        self.assertNotEqual(mutable.core_id(), first)

    def test_a_record_naming_a_key_with_mutable_qualifiers_sees_a_change_to_them(self):
        qualifiers = [catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 1)]
        key = catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.ICON,
                               catalog.AssetIdentity.did32(0x06000001), qualifiers)
        bundle_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR, catalog.AssetKind.UI_ART,
            catalog.AssetIdentity.project_slug("test-bundle"))
        record = dataclasses.replace(
            self.record(0x06000001, catalog.PresentationFamily.INTERFACE_ART, "/Game/A.A", bundle_key),
            payload_key=key, target_key=key)
        first = record.core_id()
        qualifiers[0] = catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 2)
        self.assertNotEqual(record.core_id(), first)
        self.assertNotEqual(key.canonical_bytes(), catalog.AssetKey(
            catalog.Namespace.AC_PORTAL, catalog.AssetKind.ICON,
            catalog.AssetIdentity.did32(0x06000001),
            (catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 1),)).canonical_bytes())
        # Validation is not skipped either: a qualifier that breaks the key fails again.
        qualifiers[0] = catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, -1)
        with self.assertRaises(catalog.CatalogError):
            record.validate()

    def test_record_and_bundle_tables_are_input_order_independent(self):
        bundle_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.UI_ART,
            catalog.AssetIdentity.project_slug("test-bundle"),
        )
        a = self.record(
            0x06000001, catalog.PresentationFamily.INTERFACE_ART,
            "/Game/A.A", bundle_key,
        )
        b = self.record(
            0x06000002, catalog.PresentationFamily.INTERFACE_ART,
            "/Game/B.B", bundle_key,
        )
        members = tuple(sorted((
            catalog.BundleMemberSpec(a.core_id()),
            catalog.BundleMemberSpec(b.core_id()),
        ), key=lambda row: (int(row.kind), row.record_core_id)))
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.CLASSIC,
            family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
            members=members,
            recipe_id="test-bundle",
            recipe_revision=1,
        )
        first = catalog.build_catalog([a, b], [bundle])
        second = catalog.build_catalog([b, a], [bundle])
        self.assertEqual(first.data, second.data)
        self.assertEqual(first.catalog_hash, hashlib.sha256(first.data).digest())
        self.assertEqual(first.record_count, 2)
        self.assertEqual(first.bundle_count, 1)
        self.assertEqual(first.path_reference_count, 2)

    def test_bundle_family_mask_is_derived_not_trusted(self):
        bundle_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.UI_ART,
            catalog.AssetIdentity.project_slug("bad-mask"),
        )
        row = self.record(
            0x06000001, catalog.PresentationFamily.INTERFACE_ART,
            "/Game/A.A", bundle_key,
        )
        bundle = catalog.BundleSpec(
            key=bundle_key,
            rendition=catalog.Rendition.CLASSIC,
            family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
            members=(catalog.BundleMemberSpec(row.core_id()),),
            recipe_id="test-bundle",
            recipe_revision=1,
        )
        with self.assertRaisesRegex(catalog.CatalogError, "family mask"):
            catalog.build_catalog([row], [bundle])

    def test_dependencies_and_compatibility_are_frozen_and_round_trip(self):
        dependency_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug("dependency"),
        )
        root_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug("root"),
        )
        dependency_record = self.record(
            0x06000001, catalog.PresentationFamily.WORLD_ART,
            "/Game/Dependency.Dependency", dependency_key,
        )
        root_record = self.record(
            0x06000002, catalog.PresentationFamily.INTERFACE_ART,
            "/Game/Root.Root", root_key,
        )
        dependency_bundle = catalog.BundleSpec(
            key=dependency_key, rendition=catalog.Rendition.CLASSIC,
            family_mask=1 << int(catalog.PresentationFamily.WORLD_ART),
            members=(catalog.BundleMemberSpec(dependency_record.core_id()),),
            recipe_id="test-bundle", recipe_revision=1,
        )
        requested = tuple(catalog.Rendition.REMASTERED for _ in catalog.PresentationFamily)
        effective = tuple(catalog.Rendition.CLASSIC for _ in catalog.PresentationFamily)
        compatibility = catalog.CompatibilitySpec(requested, effective)
        root_bundle = catalog.BundleSpec(
            key=root_key, rendition=catalog.Rendition.CLASSIC,
            family_mask=(1 << int(catalog.PresentationFamily.WORLD_ART)) |
                        (1 << int(catalog.PresentationFamily.INTERFACE_ART)) | 0xFF,
            members=(catalog.BundleMemberSpec(root_record.core_id()),),
            recipe_id="test-bundle", recipe_revision=1,
            dependencies=(catalog.DependencySpec(
                dependency_key, catalog.Rendition.CLASSIC,
                catalog.Rendition.REMASTERED, "world-base",
            ),),
            compatibility=(compatibility,),
        )
        built = catalog.build_catalog(
            [root_record, dependency_record], [root_bundle, dependency_bundle]
        )
        parsed = catalog.parse_mtrd(built.data)
        self.assertEqual(parsed.sections[catalog.SectionKind.DEPENDENCIES].count, 1)
        self.assertEqual(parsed.sections[catalog.SectionKind.COMPATIBILITY].count, 1)

    def test_dependency_missing_cycle_and_upward_tuple_reject(self):
        a_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug("cycle-a"),
        )
        b_key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug("cycle-b"),
        )
        a_record = self.record(
            0x06000001, catalog.PresentationFamily.WORLD_ART, "/Game/A.A", a_key
        )
        b_record = self.record(
            0x06000002, catalog.PresentationFamily.WORLD_ART, "/Game/B.B", b_key
        )
        dependency = lambda key: catalog.DependencySpec(
            key, catalog.Rendition.CLASSIC, catalog.Rendition.CLASSIC, "required"
        )
        a_bundle = catalog.BundleSpec(
            a_key, catalog.Rendition.CLASSIC, 1,
            (catalog.BundleMemberSpec(a_record.core_id()),), "test", 1,
            dependencies=(dependency(b_key),),
        )
        with self.assertRaisesRegex(catalog.CatalogError, "no candidate"):
            catalog.build_catalog([a_record], [a_bundle])
        b_bundle = catalog.BundleSpec(
            b_key, catalog.Rendition.CLASSIC, 1,
            (catalog.BundleMemberSpec(b_record.core_id()),), "test", 1,
            dependencies=(dependency(a_key),),
        )
        with self.assertRaisesRegex(catalog.CatalogError, "cycle"):
            catalog.build_catalog([a_record, b_record], [a_bundle, b_bundle])
        requested = tuple(catalog.Rendition.CLASSIC for _ in catalog.PresentationFamily)
        effective = (catalog.Rendition.REMASTERED,) + requested[1:]
        with self.assertRaisesRegex(catalog.CatalogError, "promotes"):
            catalog.CompatibilitySpec(requested, effective).core_id()

    def test_same_bundle_key_may_have_multiple_renditions(self):
        key = catalog.AssetKey(
            catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
            catalog.AssetIdentity.project_slug("multi-rendition"),
        )
        classic = self.record(
            0x06000001, catalog.PresentationFamily.WORLD_ART,
            "/Game/Classic.Classic", key, catalog.Rendition.CLASSIC,
        )
        restored = self.record(
            0x06000002, catalog.PresentationFamily.WORLD_ART,
            "/Game/Restored.Restored", key, catalog.Rendition.RESTORED,
        )
        bundles = [
            catalog.BundleSpec(
                key, rendition, 1, (catalog.BundleMemberSpec(record.core_id()),),
                "test", 1,
            )
            for rendition, record in (
                (catalog.Rendition.CLASSIC, classic),
                (catalog.Rendition.RESTORED, restored),
            )
        ]
        built = catalog.build_catalog([classic, restored], bundles)
        self.assertEqual(built.bundle_count, 2)

    def test_composite_digest_matches_the_frozen_preimage(self):
        setup = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,
            catalog.AssetIdentity.did32(0x0200185A),
        )
        animation = catalog.AssetKey(
            catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.ANIMATION,
            catalog.AssetIdentity.did32(0x03001234),
        )
        key, preimage = catalog.composite_key(
            catalog.AssetKind.ANIMATION,
            "setup-animation-state",
            1,
            [setup, animation],
            [("state", "10000003")],
        )
        self.assertEqual(key.identity.value, hashlib.sha256(preimage).digest())
        self.assertTrue(key.diagnostic().startswith("ac.composite/animation/"))
        self.assertEqual(len(key.diagnostic().rsplit("/", 1)[1]), 64)

    def test_project_slugs_do_not_normalize(self):
        valid = catalog.AssetKey(
            catalog.Namespace.MATTEKAR,
            catalog.AssetKind.ENVIRONMENT_PROFILE,
            catalog.AssetIdentity.project_slug("volcanic-v1"),
        )
        self.assertEqual(
            valid.diagnostic(), "mattekar/environment-profile/volcanic-v1"
        )
        for bad in ("Volcanic", "has_space", "-leading", "x" * 65):
            with self.subTest(bad=bad), self.assertRaises(catalog.CatalogError):
                catalog.AssetKey(
                    catalog.Namespace.MATTEKAR,
                    catalog.AssetKind.ENVIRONMENT_PROFILE,
                    catalog.AssetIdentity.project_slug(bad),
                ).canonical_bytes()


if __name__ == "__main__":
    unittest.main()
