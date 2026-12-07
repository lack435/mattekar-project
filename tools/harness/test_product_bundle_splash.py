"""The player bundle's splash (#1809): NVIDIA's RTX attribution only when NVIDIA's runtime ships."""

import os
import tempfile
import unittest

from tools import make_product_bundle as bundle


class ProductBundleSplashTests(unittest.TestCase):
    def _bundle(self, root: str) -> tuple[str, str, str]:
        """A repository with both splashes, and a bundle whose game kept an older stage's."""
        repo, out = os.path.join(root, "repo"), os.path.join(root, "bundle")
        for path, data in ((os.path.join(repo, bundle.PLAIN_SPLASH), b"plain"),
                           (os.path.join(repo, bundle.RTX_SPLASH), b"attributed"),
                           (os.path.join(out, bundle.GAME_SPLASH), b"stale stage")):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as stream:
                stream.write(data)
        return repo, out, os.path.join(out, bundle.GAME_SPLASH)

    @staticmethod
    def _read(path: str) -> bytes:
        with open(path, "rb") as stream:
            return stream.read()

    def test_a_bundle_without_nvidia_gets_the_plain_splash(self):
        with tempfile.TemporaryDirectory() as root:
            repo, out, splash = self._bundle(root)
            bundle._attribute_splash(repo, out, ["unreal-engine", "amd-fidelityfx"])
            self.assertEqual(self._read(splash), b"plain")

    def test_a_bundle_shipping_nvidia_says_so_on_its_splash(self):
        with tempfile.TemporaryDirectory() as root:
            repo, out, splash = self._bundle(root)
            bundle._attribute_splash(repo, out, ["unreal-engine", bundle.NVIDIA_COMPONENT])
            self.assertEqual(self._read(splash), b"attributed")

    def test_a_stage_without_a_splash_is_refused(self):
        with tempfile.TemporaryDirectory() as root:
            repo, out, splash = self._bundle(root)
            os.remove(splash)
            with self.assertRaises(SystemExit):
                bundle._attribute_splash(repo, out, [])

    def test_the_component_id_is_the_manifests(self):
        from tools import third_party_notices
        ids = [component["id"] for component in third_party_notices.load_manifest()["components"]]
        self.assertIn(bundle.NVIDIA_COMPONENT, ids)


if __name__ == "__main__":
    unittest.main()
