"""Mirror checks for the authored Remastered night sky (issue #1832).

The art-lab `remastered-sky` set is promoted into ue/SourceArt with its sky-set bundle;
ue/Tools/import_remastered_sky.py imports the dust band, stages the star catalogue as an authored
sidecar and writes celestial_sky.json. The staged catalogue is a copy of the promoted one, and the
runtime (AcRemasteredSky.cpp) hand-maintains the names the sidecar records, so these compare both
sides of each.
"""
import json
import re
import unittest
from pathlib import Path

from tools.biome import production_v1 as p

SOURCE = p.ROOT / "ue/SourceArt/Mattekar/Rendition/Environment/Sky/RemasteredSky"
AUTHORED = p.ROOT / "ue/Content/Mattekar/Rendition/Authored"
SIDECAR = AUTHORED / "celestial_sky.json"
RUNTIME = p.ROOT / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcRemasteredSky.cpp"


class RemasteredSkyTests(unittest.TestCase):
    def setUp(self):
        self.bundle_path = SOURCE / "remastered-sky.sky-set.json"
        self.bundle = json.loads(self.bundle_path.read_text(encoding="ascii"))
        self.payloads = {entry["role"]: entry for entry in self.bundle["payloads"]}

    def test_the_staged_catalogue_is_the_promoted_one(self):
        sidecar = json.loads(SIDECAR.read_text(encoding="ascii"))
        promoted = SOURCE / Path(self.payloads["stars"]["relative_path"]).name
        self.assertEqual((AUTHORED / sidecar["stars"]).read_bytes(), promoted.read_bytes())

    def test_runtime_mirrors_the_promoted_names(self):
        """Mirror check: AcRemasteredSky.cpp hand-maintains the dust object path and the catalogue
        sidecar name that the importer's sidecar also records. Compare the values, not the text."""
        source = RUNTIME.read_text(encoding="ascii")
        sidecar = json.loads(SIDECAR.read_text(encoding="ascii"))
        dust = re.search(r'DustTexturePath = TEXT\("([^"]+)"\)', source).group(1)
        catalogue = re.search(r'StarCatalogueName = TEXT\("([^"]+)"\)', source).group(1)
        self.assertEqual(dust, sidecar["dust"])
        self.assertEqual(catalogue, sidecar["stars"])


if __name__ == "__main__":
    unittest.main()
