"""Focused tests for the editor-free cookless manifest producers (Phase 4 Workstream B)."""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
from rendition import cookless_manifests_v1 as ck  # noqa: E402


class ParticleAssetsProducerTests(unittest.TestCase):
    def _write(self, root: Path, name: str, data: dict) -> Path:
        path = root / name
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def test_masters_are_the_base_chunk0_paths(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            setup = self._write(Path(tmp), "setup_particles.json", {"meshes": {}})
            manifest = ck.build_particle_assets(setup)
        self.assertEqual(manifest["master"], ck.PARTICLE_MASTER)
        self.assertEqual(manifest["master_translucent"], ck.PARTICLE_MASTER_TRANSLUCENT)
        self.assertEqual(manifest["master"],
                         "/Game/Mattekar/RuntimeContent/M_AcParticle.M_AcParticle")

    def test_per_gfx_blend_flags_carry_through(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            setup = self._write(Path(tmp), "setup_particles.json", {"meshes": {
                "0x01000001": {"additive": True, "translucency": 0},
                "0x01000002": {"additive": False, "translucency": 0.5},
                "not-a-gfx-id": {"additive": True},
            }})
            manifest = ck.build_particle_assets(setup)
        self.assertTrue(manifest["meshes"]["0x01000001"]["additive"])
        self.assertEqual(manifest["meshes"]["0x01000002"]["translucency"], 0.5)
        # The absent cooked mesh is never loaded cookless; this deterministic path is the typed
        # EffectsAssetV1 authorization identity before the runtime cache resolves by Gfx DID.
        self.assertEqual(
            manifest["meshes"]["0x01000001"]["mesh"],
            "/Game/AcAssets/gfxobj_0x01000001/gfxobj_0x01000001/StaticMeshes/"
            "gfxobj_0x01000001.gfxobj_0x01000001",
        )
        self.assertNotIn("tex", manifest["meshes"]["0x01000001"])
        self.assertNotIn("not-a-gfx-id", manifest["meshes"])

    def test_luminous_is_the_additive_fallback_and_absent_defaults_true(self) -> None:
        # Older datpipe manifests carry only "luminous"; absent both -> additive-only (True).
        with tempfile.TemporaryDirectory() as tmp:
            setup = self._write(Path(tmp), "setup_particles.json", {"meshes": {
                "0x01000003": {"luminous": False},
                "0x01000004": {},
            }})
            manifest = ck.build_particle_assets(setup)
        self.assertFalse(manifest["meshes"]["0x01000003"]["additive"])
        self.assertTrue(manifest["meshes"]["0x01000004"]["additive"])

    def test_script_meshes_union_without_overriding_setup(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            setup = self._write(Path(tmp), "setup_particles.json", {"meshes": {
                "0x01000001": {"additive": True},
            }})
            script = self._write(Path(tmp), "script_particles.json", {"meshes": {
                "0x01000001": {"additive": False},   # setup wins on overlap
                "0x01000009": {"additive": False, "translucency": 0.25},
            }})
            manifest = ck.build_particle_assets(setup, script)
        self.assertTrue(manifest["meshes"]["0x01000001"]["additive"])   # setup kept
        self.assertFalse(manifest["meshes"]["0x01000009"]["additive"])
        self.assertEqual(manifest["meshes"]["0x01000009"]["translucency"], 0.25)

    def test_missing_script_file_is_fine(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            setup = self._write(Path(tmp), "setup_particles.json", {"meshes": {
                "0x01000001": {"additive": True},
            }})
            manifest = ck.build_particle_assets(setup, Path(tmp) / "nope.json")
        self.assertEqual(len(manifest["meshes"]), 1)

    def test_particle_playback_manifests_stage_and_fail_closed(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            loose = root / "AcAssets"
            source.mkdir()
            setup = self._write(source, "setup_particles.json", {
                "meshes": {"0x01000001": {}}, "setups": {"0x02000001": [{}]},
            })
            with self.assertRaises(FileNotFoundError) as missing:
                ck.stage_particle_playback_manifests(source, loose)
            self.assertIn("export-scripts-all", str(missing.exception))
            self.assertFalse((loose / "setup_particles.json").exists())
            script = self._write(source, "script_particles.json", {
                "meshes": {"0x01000002": {}}, "scripts": {"0x33000001": [{}]},
            })
            staged = ck.stage_particle_playback_manifests(source, loose)
            self.assertEqual(staged, (
                loose / "setup_particles.json",
                loose / "script_particles.json",
            ))
            self.assertEqual(staged[0].read_bytes(), setup.read_bytes())
            self.assertEqual(staged[1].read_bytes(), script.read_bytes())
            script.write_text('{"meshes": {}, "scripts": {}}', encoding="ascii")
            with self.assertRaises(ValueError):
                ck.stage_particle_playback_manifests(source, loose)
            self.assertEqual(staged[0].read_bytes(), setup.read_bytes())
            self.assertNotEqual(staged[1].read_bytes(), script.read_bytes())

            setup.unlink()
            script.unlink()
            with self.assertRaises(FileNotFoundError):
                ck.stage_particle_playback_manifests(source, loose)
            self.assertEqual(
                ck.stage_particle_playback_manifests(
                    source, loose, allow_staged_fallback=True),
                staged,
            )

    def test_restaging_replaces_a_map_an_activated_set_links(self) -> None:
        from tools.rendition import activation_v1 as activation
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            loose = root / "AcAssets"
            source.mkdir()
            for name, records in (("setup_particles.json", "setups"),
                                  ("script_particles.json", "scripts")):
                self._write(source, name, {"meshes": {"0x01000001": {}}, records: {"0x1": [{}]}})
            staged = ck.stage_particle_playback_manifests(source, loose)
            # A player install's Local set hard-links the staged map and seals the shared file.
            held = root / "set-setup_particles.json"
            os.link(staged[0], held)
            activation._seal(held)
            before = held.read_bytes()
            # An unchanged map is left as the very file the set shares ...
            ck.stage_particle_playback_manifests(source, loose)
            self.assertTrue(staged[0].samefile(held))
            # ... and a changed one replaces the name, leaving the set's file alone.
            self._write(source, "setup_particles.json",
                        {"meshes": {"0x01000002": {}}, "setups": {"0x2": [{}]}})
            ck.stage_particle_playback_manifests(source, loose)
            self.assertEqual(staged[0].read_bytes(), (source / "setup_particles.json").read_bytes())
            self.assertEqual(held.read_bytes(), before)

    def test_rewriting_the_preworld_manifest_keeps_the_file_an_activated_set_links(self) -> None:
        from tools.rendition import activation_v1 as activation
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            model = {"setups": {"0x1": "/Game/One"}}
            with mock.patch.object(ck, "build_preworld_art", side_effect=lambda _: model):
                written = ck.write_preworld_manifest(root / "source", loose)
                held = root / "set-preworld_art.json"
                os.link(written, held)
                activation._seal(held)
                before = held.read_bytes()
                # Every run rebuilds it; an unchanged manifest stays the very file the set shares ...
                ck.write_preworld_manifest(root / "source", loose)
                self.assertTrue(written.samefile(held))
                # ... and a changed one replaces the name, leaving the set's file alone.
                model = {"setups": {"0x2": "/Game/Two"}}
                ck.write_preworld_manifest(root / "source", loose)
            self.assertEqual(json.loads(written.read_text(encoding="utf-8")), model)
            self.assertEqual(held.read_bytes(), before)
            self.assertEqual(sorted(path.name for path in loose.iterdir()), ["preworld_art.json"])


if __name__ == "__main__":
    unittest.main()
