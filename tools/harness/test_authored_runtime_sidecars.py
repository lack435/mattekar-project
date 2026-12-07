"""Regression tests for authored runtime sidecar reads and publication (#6609)."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch


TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"
SIDECAR_NAMES = (
    "terrain_splat.json",
    "override_assets.json",
    "surface_assets.json",
    "surface_shader_variants.json",
    "portalspace_assets.json",
)
SIBLING_MODULES = (
    "import_assets_manifests",
    "import_assets_ground",
    "import_assets_runtime_content",
    "import_assets_materials",
    "import_assets_authored",
    "import_assets_portal",
    "import_assets_portal_passes",
    "import_assets_surface_variants",
    "import_assets_terrain",
    "import_assets_water",
    "import_assets_weather",
    "biome_motion_material",
    "manifest_io",
)


def _unreal_stub(content_dir):
    stub = MagicMock()
    stub.Paths.project_content_dir.return_value = str(content_dir)
    stub.load_asset.return_value = None
    return stub


def _load_tools_module(module_name, filename, content_dir):
    stub = _unreal_stub(content_dir)
    # Pop cached ue/Tools siblings so every test binds cleanly to this stub.
    saved = {}
    for name in SIBLING_MODULES:
        if name in sys.modules:
            saved[name] = sys.modules.pop(name)
    try:
        with patch.dict(sys.modules, unreal=stub):
            with patch.object(sys, "path", [str(TOOLS)] + sys.path):
                spec = importlib.util.spec_from_file_location(module_name, TOOLS / filename)
                module = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(module)
                return module
    finally:
        for name in SIBLING_MODULES:
            sys.modules.pop(name, None)
        sys.modules.update(saved)


class AuthoredRuntimeSidecarTests(unittest.TestCase):
    def _authored_dir(self, content_dir):
        return Path(content_dir) / "Mattekar" / "Rendition" / "Authored"

    def test_first_run_without_terrain_splat_writes_all_sidecars(self):
        with tempfile.TemporaryDirectory() as tmp:
            module = _load_tools_module(
                "tested_import_assets_runtime_content",
                "import_assets_runtime_content.py",
                tmp,
            )
            module.write_authored_runtime_sidecars()

            authored = self._authored_dir(tmp)
            for name in SIDECAR_NAMES:
                path = authored / name
                self.assertTrue(path.is_file(), f"missing sidecar {name}")
                self.assertIsInstance(json.loads(path.read_text(encoding="utf-8")), dict)

    def test_valid_object_preserves_regional_bindings(self):
        with tempfile.TemporaryDirectory() as tmp:
            authored = self._authored_dir(tmp)
            authored.mkdir(parents=True, exist_ok=True)
            existing = {
                "material": "/Game/Old.Old",
                "tundra_ground": {"asset_id": "tundra-exposed-bedrock", "maps": {"a": "/t"}},
                "volcanic_ground": {"materials": {"obsidian": {"maps": {"a": "/v"}}}},
                "holtburg_turf": {"asset_id": "holtburg-town-turf", "maps": {"a": "/h"}},
            }
            (authored / "terrain_splat.json").write_text(json.dumps(existing), encoding="utf-8")

            module = _load_tools_module(
                "tested_import_assets_runtime_content",
                "import_assets_runtime_content.py",
                tmp,
            )
            module.write_authored_runtime_sidecars()

            written = json.loads((authored / "terrain_splat.json").read_text(encoding="utf-8"))
            self.assertEqual(written["tundra_ground"], existing["tundra_ground"])
            self.assertEqual(written["volcanic_ground"], existing["volcanic_ground"])
            self.assertEqual(written["holtburg_turf"], existing["holtburg_turf"])
            self.assertTrue(written["material"].endswith("/M_AcTerrainSplat.M_AcTerrainSplat"))

    def test_non_object_or_invalid_terrain_splat_fails_and_leaves_all_sidecars_intact(self):
        cases = (
            ("null", b"null\n"),
            ("array", b"[]\n"),
            ("number", b"42\n"),
            ("string", b'"not-an-object"\n'),
            ("boolean", b"true\n"),
            ("syntax-error", b"{broken json"),
        )
        for label, payload in cases:
            with self.subTest(case=label):
                with tempfile.TemporaryDirectory() as tmp:
                    authored = self._authored_dir(tmp)
                    authored.mkdir(parents=True, exist_ok=True)
                    sentinel_bytes = {
                        "terrain_splat.json": payload,
                        "override_assets.json": b'{"sentinel": "override"}\n',
                        "surface_assets.json": b'{"sentinel": "surface"}\n',
                        "surface_shader_variants.json": b'{"sentinel": "variants"}\n',
                        "portalspace_assets.json": b'{"sentinel": "portal"}\n',
                    }
                    for name, raw in sentinel_bytes.items():
                        (authored / name).write_bytes(raw)

                    module = _load_tools_module(
                        "tested_import_assets_runtime_content",
                        "import_assets_runtime_content.py",
                        tmp,
                    )
                    with self.assertRaisesRegex(RuntimeError, "terrain_splat.json"):
                        module.write_authored_runtime_sidecars()

                    for name, expected_raw in sentinel_bytes.items():
                        self.assertEqual(
                            (authored / name).read_bytes(),
                            expected_raw,
                            f"{name} was modified on {label}",
                        )

    def test_ground_readers_reject_non_object_terrain_splat(self):
        with tempfile.TemporaryDirectory() as tmp:
            ground = _load_tools_module(
                "tested_import_assets_ground",
                "import_assets_ground.py",
                tmp,
            )
            self.assertIsNone(ground._existing_tundra_ground())
            self.assertIsNone(ground._existing_holtburg_turf())
            self.assertIsNone(ground._existing_volcanic_ground())

            authored = self._authored_dir(tmp)
            authored.mkdir(parents=True, exist_ok=True)
            (authored / "terrain_splat.json").write_text("[]", encoding="utf-8")

            for fn in (
                ground._existing_tundra_ground,
                ground._existing_holtburg_turf,
                ground._existing_volcanic_ground,
            ):
                with self.subTest(reader=fn.__name__):
                    with self.assertRaisesRegex(RuntimeError, "not a JSON dict"):
                        fn()

    def test_required_authored_manifest_rejects_missing_and_non_object(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifests = _load_tools_module(
                "tested_import_assets_manifests",
                "import_assets_manifests.py",
                tmp,
            )
            with self.assertRaisesRegex(RuntimeError, "terrain_splat.json.*missing"):
                manifests.read_authored_manifest("terrain_splat.json", required=True)

            authored = self._authored_dir(tmp)
            authored.mkdir(parents=True, exist_ok=True)
            (authored / "terrain_splat.json").write_text("42", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "not a JSON dict"):
                manifests.read_authored_manifest("terrain_splat.json", required=True)


if __name__ == "__main__":
    unittest.main()
