"""Envcell export-contract checks against a real datpipe export (asset-gated; self-skips with no export).

Complements test_slot_mapping.py (which runs everywhere on the committed fixture). When a whole-world
export is staged at datpipe/out (AC_ENVCELL_OUT overrides), this verifies the datpipe OUTPUT contract
the runtime relies on:

  * envcell_shapes.json is the name-keyed format ({ shape: { slot-name -> index } }), NOT the legacy
    primitive-order index array the runtime now rejects;
  * every slot name is "surface_0x{8 hex}" and unique within its shape (name-keying is unambiguous);
  * for every shape that has a mesh, the manifest's slot-name set equals the glTF's material set, so
    every mesh slot is retexturable and no phantom name is mapped.

Run: python -B -m unittest discover -s tests/envcells -p 'test_*.py'  (this file skips without an export).
"""

import glob
import json
import os
import re
import unittest

OUT = os.environ.get("AC_ENVCELL_OUT",
                     os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "datpipe", "out"))
MANIFEST = os.path.join(OUT, "envcell_shapes.json")
_NAME_RE = re.compile(r"^surface_0x[0-9A-Fa-f]{8}$")


@unittest.skipUnless(os.path.exists(MANIFEST), f"no envcell export at {MANIFEST}")
class ManifestExportContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(MANIFEST) as f:
            cls.doc = json.load(f)
        cls.shapes = cls.doc.get("shapes") or {}

    def test_is_name_keyed_not_legacy_array(self):
        self.assertTrue(self.shapes, "manifest has no shapes")
        for shape, val in self.shapes.items():
            self.assertIsInstance(
                val, dict,
                f"{shape}: expected name-keyed object; a list is the legacy primitive-order format "
                "the runtime rejects (re-export with the current datpipe)")

    def test_slot_names_wellformed_and_unique(self):
        for shape, nmap in self.shapes.items():
            self.assertGreater(len(nmap), 0, f"{shape}: no slots")
            for name, idx in nmap.items():
                self.assertRegex(name, _NAME_RE, f"{shape}: bad slot name {name!r}")
                self.assertIsInstance(idx, int)
                self.assertGreaterEqual(idx, 0, f"{shape}/{name}: negative index")
            # JSON object keys are unique by construction; assert the count is sane vs the mesh below.

    def test_manifest_matches_gltf_material_set(self):
        checked = 0
        for shape, nmap in self.shapes.items():
            gltf = os.path.join(OUT, f"envcell_{shape}.gltf")
            if not os.path.exists(gltf):
                continue
            with open(gltf) as f:
                mats = [m.get("name") for m in json.load(f).get("materials", [])]
            self.assertEqual(len(mats), len(set(mats)), f"{shape}: duplicate glTF material names")
            self.assertEqual(set(nmap.keys()), set(mats),
                             f"{shape}: manifest slot names must equal the glTF material set")
            checked += 1
        self.assertGreater(checked, 0, "no shape meshes found alongside the manifest")


if __name__ == "__main__":
    unittest.main()
