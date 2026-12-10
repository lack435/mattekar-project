"""Exercise the release gate with real legacy and keyed Local activations."""

import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.biome import provider_catalog_v1 as restored_environment
from tools.harness.restored_texture_fixtures import write_restored_manifests
from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_install_v1
from tools.rendition import cookless_release_gate_v1 as release_gate
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition import production_pack_v1 as production


class CooklessReleaseGateTests(unittest.TestCase):
    def test_release_gate_uses_registered_default_with_legacy_compatibility(self):
        # Keyed fixture artifacts can exceed MAX_PATH even under the system temp root.
        with tempfile.TemporaryDirectory(dir=activation._extended(Path(tempfile.gettempdir()))) as temporary:
            game = Path(temporary).resolve()
            content = game / "Mattekar" / "Content"
            local = content / "Mattekar" / "Rendition" / "Local"
            cache = game / "cache"
            loose_root = cache / "AcAssets"
            for name in production.RUNTIME_LOOSE_FILES:
                path = loose_root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(name.encode("ascii"))
            bindings = Path(__file__).resolve().parents[1] / "biome/data/species_bindings_v1.json"
            (loose_root / restored_environment.BINDINGS_RELATIVE_PATH).write_bytes(bindings.read_bytes())
            write_restored_manifests(loose_root)

            base = hashlib.sha256(b"base").hexdigest()
            with mock.patch.object(production, "validated_base_content_id", return_value=base), \
                    mock.patch.object(production, "validate_installed_base_release", return_value=base):
                cookless_install_v1._prepare_local_set(game, content, base, cache_root=cache)
                with self.subTest(layout="legacy"):
                    installed = release_gate.inspect_cookless_install(game)
                    self.assertTrue(installed.set_root.is_relative_to(local))

                key = "2072-982-994-" + "0" * 64
                cookless_install_v1._prepare_local_set(game, content, base, cache_root=cache,
                                                      source_key=key)
                source = {"key": key, "dat": str(game / "dat"), "overlay": None,
                          "dat_files": {}, "overlay_files": {}}
                dat_source.register_slot(local, source, make_default=True)
                with self.subTest(layout="keyed"):
                    installed = release_gate.inspect_cookless_install(game)
                    self.assertTrue(installed.set_root.is_relative_to(local / key))

                dat_source.register_slot(local, {**source, "key": "2072-982-994-" + "1" * 64},
                                         make_default=True)
                with self.subTest(layout="missing default slot"):
                    with self.assertRaises(release_gate.CooklessReleaseGateError):
                        release_gate.inspect_cookless_install(game)
