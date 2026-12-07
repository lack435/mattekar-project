"""Mirror check for the authored Remastered moon discs (issue #1478).

The art-lab `remastered-moons` set is promoted into ue/SourceArt with its disc-set bundle;
ue/Tools/import_remastered_moons.py imports the maps and writes the celestial_discs.json sidecar. The runtime controller
(AcLightingControllerMoons.cpp) hand-maintains the same asset paths and storm placement, so
this compares those values on both sides.
"""
import json
import re
import unittest
from pathlib import Path

from tools.biome import production_v1 as p

SOURCE = p.ROOT / "ue/SourceArt/Mattekar/Rendition/Environment/Sky/RemasteredMoons"
SIDECAR = p.ROOT / "ue/Content/Mattekar/Rendition/Authored/celestial_discs.json"
CONTROLLER = p.ROOT / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcLightingControllerMoons.cpp"
DISCS = {"rezarel-remastered-disc": "0x01001F67", "albarel-remastered-disc": "0x01001F6A"}
ROLES = {"rezarel-remastered-disc": ("albedo", "surface"),
         "albarel-remastered-disc": ("albedo", "surface", "storm")}


class RemasteredMoonsTests(unittest.TestCase):
    def setUp(self):
        self.bundle_path = SOURCE / "remastered-moons.disc-set.json"
        self.bundle = json.loads(self.bundle_path.read_text(encoding="ascii"))

    def test_controller_mirrors_the_promoted_asset_paths_and_storm_placement(self):
        """Mirror check: the controller hand-maintains the promoted asset paths and the storm
        placement that the sidecar and bundle also carry. Parse both sides' values and compare
        them; nothing here pins the text around those values."""
        sidecar = json.loads(SIDECAR.read_text(encoding="ascii"))
        controller = parse_controller_moon_table(CONTROLLER.read_text(encoding="ascii"))
        expected = {DISCS[asset_id]: {role: entry["maps"][role] for role in ROLES[asset_id]}
                    for asset_id, entry in sidecar["discs"].items()}
        self.assertEqual(controller["paths"], expected)
        storm = next(d for d in self.bundle["discs"] if d["asset_id"] == "albarel-remastered-disc")["storm"]
        self.assertEqual(controller["storm"], {"eye": [float(v) for v in storm["eye"]],
                                               "sheet_radius": float(storm["sheet_radius"])})


def parse_controller_moon_table(source):
    """Extract the controller's DID -> {role: object path} table and its storm placement as
    values. Object paths are grouped by role from their own suffix, and the storm path is
    the one returned for the moon it names."""
    dids = {name: f"0x{value.upper()}" for name, value in
            re.findall(r"constexpr uint32 AcMoon(\w+) = 0x([0-9A-Fa-f]{8})u;", source)}
    paths = {}
    for name, path in re.findall(r"case AcMoon(\w+): return TEXT\(\"([^\"]+)\"\);", source):
        role = path.rsplit("-", 1)[-1].split(".")[0]
        paths.setdefault(dids[name], {})[role] = path
    for name, path in re.findall(r"GfxId == AcMoon(\w+)\s*\?\s*TEXT\(\"([^\"]+)\"\)", source):
        role = path.rsplit("-", 1)[-1].split(".")[0]
        paths.setdefault(dids[name], {})[role] = path
    storm = {name: float(value) for name, value in
             re.findall(r"constexpr float AcAlbarelStorm(\w+) = ([0-9.]+)f;", source)}
    return {"paths": paths,
            "storm": {"eye": [storm["EyeX"], storm["EyeY"]], "sheet_radius": storm["SheetRadius"]}}


if __name__ == "__main__":
    unittest.main()
