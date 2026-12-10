from __future__ import annotations

import copy
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path


REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "ue" / "Tools"))
import preworld_art_manifest as pam  # noqa: E402


MAP_DID = "0x06004D5F"
MARKER_DID = "0x06004D60"
MARKER_SELECTED_DID = "0x06004D61"
HERITAGE_DID = "0x06004D27"
PROFESSION_DID = "0x06004D5D"
ICON_DID = "0x060004C6"
GENDER_DID = "0x060004DA"
SKIN_SET = "0x0F000013"
HAIR_SET = "0x0F000B50"
SHIRT_SET = "0x0F000400"
EYE_PALETTE = "0x04000A10"


def appearance_block() -> dict:
    """One body's appearance colours, shaped as datpipe's v2 export writes them."""
    return {
        "palette_sets": {
            SKIN_SET: ["6B4F3A", "765740", "805F46"],
            HAIR_SET: ["3C3814", "423E0F"],
            SHIRT_SET: ["153A51", "331751", "4F3319", "152951"],
        },
        "palettes": {EYE_PALETTE: "7D99A8"},
        "bodies": [
            {
                "heritage_key": 1,
                "gender_key": 1,
                "skin": SKIN_SET,
                "hair_colors": [HAIR_SET],
                "eye_colors": [EYE_PALETTE],
                "headgear": [],
                "shirt": [
                    {"kind": 13, "style_index": 0, "name": "Shirt", "colors": [SHIRT_SET]},
                ],
                "trousers": [],
                "footwear": [],
            },
        ],
    }


class PreWorldArtManifestTests(unittest.TestCase):
    """The pre-world art export must fail closed before it reaches the import pass."""

    def valid_manifest(self) -> dict:
        return {
            "schema": pam.SCHEMA,
            "problem_count": 0,
            "problems": [],
            "string_table": "0x23000002",
            "pages": [
                {"key": key, "name": key.title(), "tooltip": f"Switch to {key}."}
                for key in pam._PAGE_KEYS
            ],
            "heritages": [
                {
                    "key": "aluvian",
                    "catalog_name": "Aluvian",
                    "display_name": "Aluvian",
                    "layout_state": "aluvian",
                    "heritage_key": 1,
                    "illustration": HERITAGE_DID,
                    "icon": ICON_DID,
                    "tooltip": "Select this option to set your heritage to Aluvian.",
                    "lore_strings": ["0x04BF27A4"],
                    "lore": "ALUVIANS are a fiercely individualistic people.",
                },
                {
                    "key": "sho",
                    "catalog_name": "Sho",
                    "display_name": "Sho",
                    "layout_state": "sho",
                    "heritage_key": 3,
                    "illustration": HERITAGE_DID,
                    "icon": ICON_DID,
                    "tooltip": "Select this option to set your heritage to Sho.",
                    "lore_strings": ["0x05633754"],
                    "lore": "The SHO are a people for whom duty is the highest virtue.",
                },
                {
                    "key": "viamont",
                    "catalog_name": "Viamontian",
                    "display_name": "Viamontian",
                    "layout_state": "viamont",
                    "heritage_key": 4,
                    "illustration": HERITAGE_DID,
                    "icon": ICON_DID,
                    "lore_strings": ["0x00413754"],
                    "lore": "The war-like VIAMONTIANS conquer other lands.",
                },
                {
                    "key": "lugian",
                    "catalog_name": "Lugian",
                    "display_name": "Lugian",
                    "layout_state": "lugian",
                    "heritage_key": 8,
                    "illustration": HERITAGE_DID,
                    "icon": ICON_DID,
                    "lore_strings": ["0x0F0B3714"],
                    "lore": "The LUGIANS are a race of giants from the world they call Tuu.",
                },
            ],
            "professions": [
                {
                    "key": "custom",
                    "catalog_name": "Adventurer",
                    "display_name": "Custom",
                    "layout_state": "custom",
                    "template_index": 0,
                    "icon": ICON_DID,
                },
                {
                    "key": "soldier",
                    "catalog_name": "Soldier",
                    "display_name": "Soldier",
                    "layout_state": "soldier",
                    "template_index": 6,
                    "illustration": PROFESSION_DID,
                    "icon": ICON_DID,
                    "lore_strings": ["0x046159C4"],
                    "lore": "SOLDIERS are the essential shield fighter.",
                },
            ],
            "genders": [
                {"gender_key": 1, "name": "Male", "icon": GENDER_DID},
            ],
            "map": {
                "image": MAP_DID,
                "width": 471,
                "height": 471,
                "marker_size": 38,
                "marker_normal": MARKER_DID,
                "marker_selected": MARKER_SELECTED_DID,
                "towns": [
                    {
                        "key": "holtburg",
                        "name": "Holtburg",
                        "marker_x": 312,
                        "marker_y": 139,
                        "start_area": 0,
                        "lore_strings": ["0x0F4011C4"],
                        "lore": "Holtburg is a picturesque Aluvian hill town.",
                    },
                ],
            },
            "appearance": appearance_block(),
            "textures": {
                did: f"textures/{did[2:]}.png"
                for did in (
                    MAP_DID, MARKER_DID, MARKER_SELECTED_DID, HERITAGE_DID,
                    PROFESSION_DID, ICON_DID, GENDER_DID,
                )
            },
        }

    def write(self, root: Path, data: dict) -> Path:
        textures = root / "textures"
        textures.mkdir(exist_ok=True)
        for relative in data.get("textures", {}).values():
            (root / relative).write_bytes(b"png")
        path = root / "preworld_art.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def load(self, data: dict):
        with tempfile.TemporaryDirectory() as temporary:
            return pam.load_preworld_art_manifest(self.write(Path(temporary), data))

    def test_valid_manifest_resolves_model_and_textures(self) -> None:
        model, textures = self.load(self.valid_manifest())

        self.assertEqual([page["key"] for page in model["pages"]],
                         list(pam._PAGE_KEYS))
        self.assertEqual(len(textures), 7)
        self.assertTrue(all(Path(image).is_absolute() for _, image in textures))
        self.assertEqual([did for did, _ in textures],
                         sorted(did for did, _ in textures))
        # Marker geometry stays in map-image pixels for the runtime to scale.
        self.assertEqual(model["map"]["towns"][0]["marker_x"], 312)

    def test_town_without_lore_keeps_its_runtime_marker(self) -> None:
        data = self.valid_manifest()
        town = data["map"]["towns"][0]
        del town["lore"]
        del town["lore_strings"]

        model, textures = self.load(data)
        runtime = pam.build_runtime_manifest(model, textures)

        self.assertEqual(runtime["map"]["towns"][0], town)

    def test_rejects_export_that_reported_problems(self) -> None:
        data = self.valid_manifest()
        data["problem_count"] = 1
        data["problems"] = ['lore for "Umbraen" resolved no passage']
        with self.assertRaises(ValueError):
            self.load(data)

    def test_rejects_non_retail_page_taxonomy(self) -> None:
        for mutate in (
            lambda data: data["pages"].pop(),
            lambda data: data["pages"].reverse(),
            lambda data: data["pages"][0].update(key="identity"),
        ):
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_rejects_unresolvable_or_unjoinable_options(self) -> None:
        mutations = [
            # No key to join the client's published catalog on.
            lambda data: data["heritages"][0].pop("heritage_key"),
            lambda data: data["professions"][1].pop("template_index"),
            lambda data: data["heritages"][0].update(heritage_key=0),
            # Duplicate option keys would make the art ambiguous.
            lambda data: data["heritages"][1].update(key="aluvian"),
            # A repeated numeric join key silently hands an option another's art,
            # because the runtime lookup takes the first match.
            lambda data: data["heritages"][1].update(heritage_key=1),
            lambda data: data["professions"][1].update(template_index=0),
            # Lore prose without the string ids that prove where it came from.
            lambda data: data["heritages"][0].pop("lore_strings"),
            lambda data: data["heritages"][0].update(lore_strings=[]),
            lambda data: data["heritages"][0].update(lore_strings=["nope"]),
            lambda data: data["heritages"][0].update(lore=""),
        ]
        for mutate in mutations:
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_rejects_broken_map_geometry(self) -> None:
        mutations = [
            lambda data: data["map"].update(width=0),
            lambda data: data["map"].update(marker_size=0),
            lambda data: data["map"].update(marker_size=999),
            lambda data: data["map"].update(towns=[]),
            lambda data: data["map"]["towns"][0].update(marker_x=999),
            lambda data: data["map"]["towns"][0].update(marker_y=-1),
            lambda data: data["map"]["towns"][0].pop("start_area"),
            lambda data: data["map"]["towns"][0].pop("lore"),
            lambda data: data["map"].pop("marker_selected"),
            # Two markers claiming one start area would present a duplicate town.
            lambda data: data["map"]["towns"].append(
                dict(data["map"]["towns"][0], key="holtburg_again")),
        ]
        for mutate in mutations:
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_rejects_texture_reference_and_path_faults(self) -> None:
        mutations = [
            # An art reference the export never decoded.
            lambda data: data["heritages"][0].update(illustration="0x06009999"),
            # A texture nothing references is dead weight in the package.
            lambda data: data["textures"].update(
                {"0x06001234": "textures/06001234.png"}),
            # Non-canonical and escaping paths.
            lambda data: data["textures"].update(
                {MAP_DID: "textures/wrongname.png"}),
            lambda data: data["textures"].update(
                {MAP_DID: "../06004D5F.png"}),
            lambda data: data["textures"].update(
                {MAP_DID: "textures/06004D5F.dds"}),
        ]
        for mutate in mutations:
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_rejects_missing_image_file(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            data = self.valid_manifest()
            path = self.write(root, data)
            (root / "textures" / f"{MAP_DID[2:]}.png").unlink()
            with self.assertRaises(ValueError):
                pam.load_preworld_art_manifest(path)

    def test_rejects_json_booleans_where_integers_are_required(self) -> None:
        """isinstance(True, int) is true in Python, but Unreal's integer reader
        rejects a JSON boolean and falls back to its default -- so a boolean would
        make the validated source and the runtime manifest disagree."""
        mutations = [
            lambda data: data["heritages"][0].update(heritage_key=True),
            lambda data: data["professions"][1].update(template_index=True),
            lambda data: data["genders"][0].update(gender_key=True),
            lambda data: data["map"].update(width=True),
            lambda data: data["map"].update(marker_size=True),
            lambda data: data["map"]["towns"][0].update(marker_x=True),
            lambda data: data["map"]["towns"][0].update(start_area=True),
        ]
        for mutate in mutations:
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_rejects_unsupported_schema(self) -> None:
        data = self.valid_manifest()
        data["schema"] = "mattekar.datpipe.preworld-art.v3"
        with self.assertRaises(ValueError):
            self.load(data)

    def test_accepts_a_v1_export_without_appearance(self) -> None:
        data = self.valid_manifest()
        data["schema"] = pam.SCHEMAS[0]
        data.pop("appearance")
        model, textures = self.load(data)
        runtime = pam.build_runtime_manifest(model, textures)
        self.assertEqual(runtime["schema"], pam.RUNTIME_SCHEMA)
        self.assertNotIn("appearance", runtime)

    def test_appearance_block_passes_through_to_the_runtime_manifest(self) -> None:
        model, textures = self.load(self.valid_manifest())
        runtime = pam.build_runtime_manifest(model, textures)
        self.assertEqual(runtime["appearance"], appearance_block())

    def test_rejects_malformed_appearance(self) -> None:
        def body(data):
            return data["appearance"]["bodies"][0]

        mutations = [
            lambda data: data.pop("appearance"),
            # A set with no stops, or a stop that is not a colour.
            lambda data: data["appearance"]["palette_sets"].update({SKIN_SET: []}),
            lambda data: data["appearance"]["palette_sets"].update({SKIN_SET: ["#6B4F3A"]}),
            lambda data: data["appearance"]["palette_sets"].update({"0x04000013": ["6B4F3A"]}),
            # A choice naming a set or palette the export did not carry.
            lambda data: body(data).update(skin="0x0F009999"),
            lambda data: body(data).update(hair_colors=["0x0F009999"]),
            lambda data: body(data).update(eye_colors=["0x04009999"]),
            lambda data: body(data)["shirt"][0].update(colors=["0x0F009999"]),
            lambda data: body(data)["shirt"][0].update(colors=[]),
            # A style under the wrong kind, or one the protocol does not know.
            lambda data: body(data)["shirt"][0].update(kind=14),
            lambda data: body(data)["shirt"][0].update(kind=99),
            lambda data: body(data)["shirt"][0].update(style_index=3),
            lambda data: body(data)["shirt"][0].update(name=""),
            lambda data: body(data).update(heritage_key=True),
            lambda data: data["appearance"]["bodies"].append(copy.deepcopy(body(data))),
        ]
        for mutate in mutations:
            data = self.valid_manifest()
            mutate(data)
            with self.assertRaises(ValueError):
                self.load(data)

    def test_appearance_kinds_mirror_the_protocol_header(self) -> None:
        header = (REPO / "shared" / "include" / "ac_bridge_protocol.h").read_text(encoding="utf-8")
        published = {
            name.lower(): int(value)
            for name, value in re.findall(r"AC_PREWORLD_CREATION_OPTION_([A-Z_]+) = (\d+),", header)
        }
        self.assertEqual(pam.APPEARANCE_KINDS, {name: published[name] for name in pam.APPEARANCE_KINDS})

    def test_does_not_mutate_the_caller_visible_export(self) -> None:
        data = self.valid_manifest()
        expected = copy.deepcopy(data)
        model, _ = self.load(data)
        self.assertEqual(model["heritages"][0]["illustration"],
                         expected["heritages"][0]["illustration"])

    def test_build_runtime_manifest_rewrites_dids_to_recoverable_object_paths(self) -> None:
        # The cookless producer and the editor import share this rewrite. Every texture DID must
        # become the deterministic /Game/AcAssets/UI/PreWorld/<stem>.<stem> object path, and the
        # runtime recovers the DID from that stem -- so the stem must be exactly the DID hex.
        model, textures = self.load(self.valid_manifest())
        runtime = pam.build_runtime_manifest(model, textures)
        self.assertEqual(runtime["schema"], pam.RUNTIME_SCHEMA)
        for dropped in ("textures", "problems", "problem_count"):
            self.assertNotIn(dropped, runtime)
        self.assertEqual(runtime["heritages"][0]["illustration"],
                         f"{pam.PREWORLD_OBJECT_DIR}/{HERITAGE_DID[2:]}.{HERITAGE_DID[2:]}")
        self.assertEqual(runtime["genders"][0]["icon"],
                         f"{pam.PREWORLD_OBJECT_DIR}/{GENDER_DID[2:]}.{GENDER_DID[2:]}")
        self.assertEqual(runtime["map"]["marker_selected"],
                         f"{pam.PREWORLD_OBJECT_DIR}/{MARKER_SELECTED_DID[2:]}.{MARKER_SELECTED_DID[2:]}")
        # Every rewritten value is an object path whose stem recovers a 0x06 DID from the source.
        source_dids = {did for did, _ in textures}
        for field in ("illustration", "icon"):
            for entry in runtime["heritages"] + runtime["professions"]:
                if field in entry:
                    stem = entry[field].rsplit("/", 1)[1].split(".", 1)[0]
                    self.assertIn(f"0x{stem}", source_dids)

    def test_build_runtime_manifest_honours_asset_path_override(self) -> None:
        # Import passes the real (possibly sanitised) imported object paths; they must win.
        model, textures = self.load(self.valid_manifest())
        override = {did: f"/Game/Elsewhere/{did[2:]}.{did[2:]}" for did, _ in textures}
        runtime = pam.build_runtime_manifest(model, textures, asset_paths=override)
        self.assertTrue(runtime["heritages"][0]["illustration"].startswith("/Game/Elsewhere/"))


if __name__ == "__main__":
    unittest.main()
