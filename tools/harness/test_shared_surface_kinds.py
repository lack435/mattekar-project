"""Offline tests for source-authored shared surface parent classification."""

import json
import pathlib
import sys
import tempfile
import unittest


REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))

from shared_surface_kinds import (classify_surviving_surface_parent,  # noqa: E402
                                  is_shared_surface_name,
                                  load_shared_surface_kinds,
                                  require_complete_shared_surface_masters,
                                  resolve_shared_surface_master)


class SharedSurfaceKindsTests(unittest.TestCase):
    def write_chunk(self, root, index, materials):
        path = pathlib.Path(root) / f"shared_materials_{index:03d}.gltf"
        path.write_text(json.dumps({"materials": materials}), encoding="ascii")

    def test_glTF_default_and_explicit_alpha_modes_map_to_parent_kinds(self):
        with tempfile.TemporaryDirectory() as root:
            self.write_chunk(root, 0, [
                {"name": "surface_0x08000001"},
                {"name": "surface_0x08000002", "alphaMode": "MASK"},
                {"name": "surface_0x08000003", "alphaMode": "blend"},
            ])
            self.assertEqual(load_shared_surface_kinds(root), {
                "surface_0x08000001": "Opaque",
                "surface_0x08000002": "Mask",
                "surface_0x08000003": "Blend",
            })

    def test_conflicting_duplicate_kind_fails_before_parent_rebuild(self):
        with tempfile.TemporaryDirectory() as root:
            self.write_chunk(root, 0, [{"name": "surface_0x08000001"}])
            self.write_chunk(root, 1, [
                {"name": "surface_0x08000001", "alphaMode": "MASK"},
            ])
            with self.assertRaisesRegex(RuntimeError, "conflicting kinds"):
                load_shared_surface_kinds(root)

    def test_malformed_material_list_fails_closed(self):
        with tempfile.TemporaryDirectory() as root:
            path = pathlib.Path(root) / "shared_materials_000.gltf"
            path.write_text('{"materials": {}}', encoding="ascii")
            with self.assertRaisesRegex(RuntimeError, "non-list materials"):
                load_shared_surface_kinds(root)

    def test_missing_material_section_fails_closed(self):
        with tempfile.TemporaryDirectory() as root:
            path = pathlib.Path(root) / "shared_materials_000.gltf"
            path.write_text('{}', encoding="ascii")
            with self.assertRaisesRegex(RuntimeError, "no materials section"):
                load_shared_surface_kinds(root)

    def test_empty_harvest_is_an_explicit_empty_classification(self):
        with tempfile.TemporaryDirectory() as root:
            self.assertEqual(load_shared_surface_kinds(root), {})

    def test_parentless_mic_resolves_from_source_kind(self):
        masters = {"Opaque": object(), "Mask": object(), "Blend": object()}
        kind, master, recovered = resolve_shared_surface_master(
            "surface_0x08000001",
            {"surface_0x08000001": "Opaque"},
            None,
            masters,
        )
        self.assertEqual(kind, "Opaque")
        self.assertIs(master, masters["Opaque"])
        self.assertFalse(recovered)

    def test_surviving_parent_classifies_mic_absent_from_current_harvest(self):
        masters = {"Opaque": object(), "Mask": object(), "Blend": object()}
        kind, master, recovered = resolve_shared_surface_master(
            "surface_0x08000099", {}, "Mask", masters)
        self.assertEqual(kind, "Mask")
        self.assertIs(master, masters["Mask"])
        self.assertFalse(recovered)

    def test_orphan_absent_from_partial_harvest_recovers_as_opaque(self):
        masters = {"Opaque": object(), "Mask": object(), "Blend": object()}
        kind, master, recovered = resolve_shared_surface_master(
            "surface_0x08000099", {}, None, masters)
        self.assertEqual(kind, "Opaque")
        self.assertIs(master, masters["Opaque"])
        self.assertTrue(recovered)

    def test_missing_rebuilt_master_fails_before_mic_lookup(self):
        masters = {"Opaque": object(), "Mask": None, "Blend": object()}
        with self.assertRaisesRegex(RuntimeError, "Mask"):
            require_complete_shared_surface_masters(masters)

    def test_surviving_parent_classifier_handles_engine_and_mattekar_names(self):
        self.assertEqual(
            classify_surviving_surface_parent("/Engine/MI_Default_Mask_DS"), "Mask")
        self.assertEqual(
            classify_surviving_surface_parent(
                "/Game/Mattekar/RuntimeContent/M_AcSurfaceBlend"), "Blend")
        self.assertEqual(
            classify_surviving_surface_parent(
                "/Game/Mattekar/RuntimeContent/M_AcSurfaceOpaque"), "Opaque")
        self.assertIsNone(classify_surviving_surface_parent(""))

    def test_only_well_formed_surface_mic_names_are_owned(self):
        self.assertTrue(is_shared_surface_name("surface_0x08000001"))
        self.assertFalse(is_shared_surface_name("not_a_surface"))
        self.assertFalse(is_shared_surface_name("surface_0x0800000z"))
        self.assertFalse(is_shared_surface_name("surface_0x080000001"))


if __name__ == "__main__":
    unittest.main()
