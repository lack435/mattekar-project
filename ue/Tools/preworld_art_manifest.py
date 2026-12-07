"""Validate datpipe's pre-world art export manifest without depending on Unreal.

The export carries the retail character-creation presentation set: the Dereth
start-town map with its authoritative marker geometry, per-heritage and
per-profession illustrations, the client's page taxonomy, and the client-authored
lore prose for each option. ADR 0020 keeps the hidden client authoritative for the
option catalog itself, so this manifest is presentation only -- it never decides
which options exist.

Schema v2 (#2156) adds the ``appearance`` block: each appearance choice's colours (a 0x0F
palette set's colour per shade stop, an eye colour's 0x04 palette colour), keyed as the bridge
publishes the choices, so the creator can paint swatches and shade stops. A v1 export is still
accepted; it simply carries no appearance data and the creator keeps its text rows.

Fails closed: a malformed export must not reach the import pass.
"""
from __future__ import annotations

import json
import os
import re


SCHEMA = "mattekar.datpipe.preworld-art.v2"
# The exports this validator accepts: v1 (no appearance block) and v2.
SCHEMAS = ("mattekar.datpipe.preworld-art.v1", SCHEMA)
# The runtime (object-path) manifest the pre-world screen reads. import_preworld_art writes it
# from the imported UTexture2D object paths; the cookless pipeline writes it from the deterministic
# paths below (no editor). Both go through build_runtime_manifest so the two cannot drift.
RUNTIME_SCHEMA = "mattekar.ue.preworld-art.v2"
# Mirrors import_assets.py import_preworld_art: out_dir = f"{CONTENT_ROOT}/UI/PreWorld" with
# CONTENT_ROOT = /Game/AcAssets. The pre-world runtime prefix recovers the 0x06 DID from the object
# path STEM, so the stem must be exactly the DID hex (no 0x) -- hence f"{stem}.{stem}".
PREWORLD_OBJECT_DIR = "/Game/AcAssets/UI/PreWorld"
_DID = re.compile(r"^0x06[0-9A-F]{6}$")
_STRING_ID = re.compile(r"^0x[0-9A-F]{8}$")
_KEY = re.compile(r"^[a-z0-9_]+$")
_PAGE_KEYS = ("heritage", "profession", "skills", "appearance", "town", "summary")
_PALETTE_SET = re.compile(r"^0x0F[0-9A-F]{6}$")
_PALETTE = re.compile(r"^0x04[0-9A-F]{6}$")
_RGB = re.compile(r"^[0-9A-F]{6}$")
# The bridge's creation option kinds for appearance choices (AcPreWorldCreationOptionKind in
# shared/include/ac_bridge_protocol.h; a harness test mirror-checks the numbers).
APPEARANCE_KINDS = {
    "hair_color": 6,
    "hair_style": 7,
    "eye_color": 8,
    "eyes": 9,
    "nose": 10,
    "mouth": 11,
    "headgear_style": 12,
    "shirt_style": 13,
    "trousers_style": 14,
    "footwear_style": 15,
    "clothing_color": 16,
}
# Each body's clothing slots and the option kind its styles are published under.
_CLOTHING_SLOTS = {
    "headgear": "headgear_style",
    "shirt": "shirt_style",
    "trousers": "trousers_style",
    "footwear": "footwear_style",
}
# Bounds far above the real corpus (13 heritages x 2 genders, 30-stop skin sets, 9 colours a style).
_MAX_STOPS = 256
_MAX_BODIES = 128
_MAX_CHOICES = 256


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _text(value, what):
    _require(isinstance(value, str) and value.strip(), f"{what} is not a non-empty string")
    return value


def _did(value, what):
    _text(value, what)
    _require(_DID.fullmatch(value), f"{what} is not a 0x06 texture DID: {value!r}")
    return value


def _int(value, what, minimum=None, maximum=None):
    """Strict integer check: in Python isinstance(True, int) is true, and Unreal's
    integer reader does not accept a JSON boolean -- it would silently fall back to
    its default, so the validated source and the runtime manifest would disagree."""
    _require(type(value) is int, f"{what} is not an integer: {value!r}")
    if minimum is not None:
        _require(value >= minimum, f"{what} is below {minimum}: {value!r}")
    if maximum is not None:
        _require(value <= maximum, f"{what} is above {maximum}: {value!r}")
    return value


def _lore(entry, what):
    """Validate an option's optional lore passages and return the joined prose."""
    ids = entry.get("lore_strings")
    prose = entry.get("lore")
    if ids is None and prose is None:
        return None
    _require(isinstance(ids, list) and ids, f"{what} has lore text with no string ids")
    for string_id in ids:
        _require(
            isinstance(string_id, str) and _STRING_ID.fullmatch(string_id),
            f"{what} has an invalid lore string id: {string_id!r}",
        )
    _text(prose, f"{what} lore")
    return prose


def load_preworld_art_manifest(path):
    """Return (model, textures) where textures is a sorted (DID, image path) list.

    ``model`` is the validated presentation payload with every texture reference
    still expressed as a DID; the import pass rewrites those to asset paths.
    """
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    _require(
        data.get("schema") in SCHEMAS,
        f"unsupported pre-world art schema: {data.get('schema')!r}",
    )
    _require(
        data.get("problem_count") == 0 and not data.get("problems"),
        "pre-world art export reported unresolved presentation data",
    )

    root = os.path.dirname(os.path.realpath(path))
    textures = {}
    raw_textures = data.get("textures")
    _require(isinstance(raw_textures, dict) and raw_textures, "pre-world art has no textures")
    for did, relative in sorted(raw_textures.items()):
        _did(did, "texture key")
        _text(relative, f"texture {did} path")
        normalized = relative.replace("\\", "/")
        extension = os.path.splitext(normalized)[1].lower()
        _require(
            extension in (".png", ".jpg", ".jpeg"),
            f"texture {did} has unsupported image type: {relative!r}",
        )
        _require(
            normalized == f"textures/{did[2:]}{extension}",
            f"texture {did} path is not canonical: {relative!r}",
        )
        absolute = os.path.realpath(os.path.join(root, normalized))
        _require(
            os.path.normcase(os.path.commonpath((root, absolute))) == os.path.normcase(root),
            f"texture {did} path escapes the export root",
        )
        _require(os.path.isfile(absolute), f"texture {did} image is missing: {absolute}")
        textures[did] = absolute

    referenced = set()

    def _reference(value, what):
        _did(value, what)
        _require(value in textures, f"{what} references unexported texture {value}")
        referenced.add(value)
        return value

    pages = data.get("pages")
    _require(isinstance(pages, list) and pages, "pre-world art has no creation pages")
    page_keys = []
    for index, page in enumerate(pages):
        _require(isinstance(page, dict), f"page {index} is not an object")
        key = _text(page.get("key"), f"page {index} key")
        _require(_KEY.fullmatch(key), f"page {index} key is not a slug: {key!r}")
        _text(page.get("name"), f"page {index} name")
        _text(page.get("tooltip"), f"page {index} tooltip")
        page_keys.append(key)
    _require(
        tuple(page_keys) == _PAGE_KEYS,
        f"creation pages are not the retail taxonomy {_PAGE_KEYS}: {tuple(page_keys)}",
    )

    def _options(field, key_field, minimum):
        entries = data.get(field)
        _require(
            isinstance(entries, list) and len(entries) >= minimum,
            f"pre-world art has fewer than {minimum} {field}",
        )
        seen = set()
        # The runtime joins on the numeric key and takes the first match, so a
        # repeated join key would silently hand an option another one's art.
        seen_join_keys = set()
        for index, entry in enumerate(entries):
            _require(isinstance(entry, dict), f"{field}[{index}] is not an object")
            key = _text(entry.get("key"), f"{field}[{index}] key")
            _require(_KEY.fullmatch(key), f"{field}[{index}] key is not a slug: {key!r}")
            _require(key not in seen, f"{field} repeats key {key!r}")
            seen.add(key)
            join_key = entry.get(key_field)
            _require(
                join_key not in seen_join_keys,
                f"{field} repeats {key_field} {join_key!r}",
            )
            seen_join_keys.add(join_key)
            _text(entry.get("catalog_name"), f"{field}[{index}] catalog_name")
            _text(entry.get("display_name"), f"{field}[{index}] display_name")
            _require(
                key_field in entry,
                f"{field}[{index}] has no {key_field} to join the client catalog on",
            )
            if "illustration" in entry:
                _reference(entry["illustration"], f"{field}[{index}] illustration")
            if "icon" in entry:
                _reference(entry["icon"], f"{field}[{index}] icon")
            _lore(entry, f"{field}[{index}]")
        return entries

    heritages = _options("heritages", "heritage_key", 4)
    for entry in heritages:
        _int(entry["heritage_key"], f"heritage {entry['key']} heritage_key", minimum=1)
    professions = _options("professions", "template_index", 2)
    for entry in professions:
        _int(entry["template_index"], f"profession {entry['key']} template_index", minimum=0)

    genders = data.get("genders")
    _require(isinstance(genders, list) and genders, "pre-world art has no genders")
    for index, gender in enumerate(genders):
        _require(isinstance(gender, dict), f"gender {index} is not an object")
        _int(gender.get("gender_key"), f"gender {index} gender_key")
        _text(gender.get("name"), f"gender {index} name")
        _reference(gender.get("icon"), f"gender {index} icon")

    art_map = data.get("map")
    _require(isinstance(art_map, dict), "pre-world art has no map")
    width = _int(art_map.get("width"), "map width", minimum=1)
    height = _int(art_map.get("height"), "map height", minimum=1)
    _int(
        art_map.get("marker_size"), "map marker_size",
        minimum=1, maximum=min(width, height))
    _reference(art_map.get("image"), "map image")
    _reference(art_map.get("marker_normal"), "map marker_normal")
    _reference(art_map.get("marker_selected"), "map marker_selected")

    towns = art_map.get("towns")
    _require(isinstance(towns, list) and towns, "map has no towns")
    town_keys = set()
    town_start_areas = set()
    for index, town in enumerate(towns):
        _require(isinstance(town, dict), f"town {index} is not an object")
        key = _text(town.get("key"), f"town {index} key")
        _require(_KEY.fullmatch(key), f"town {index} key is not a slug: {key!r}")
        _require(key not in town_keys, f"map repeats town key {key!r}")
        town_keys.add(key)
        _require(
            town.get("start_area") not in town_start_areas,
            f"map repeats start_area {town.get('start_area')!r}",
        )
        town_start_areas.add(town.get("start_area"))
        _text(town.get("name"), f"town {index} name")
        for axis, extent in (("marker_x", width), ("marker_y", height)):
            _int(town.get(axis), f"town {key} {axis}", minimum=0, maximum=extent)
        _int(town.get("start_area"), f"town {key} start_area", minimum=0)
        _require(_lore(town, f"town {key}") is not None, f"town {key} has no lore")

    unused = sorted(set(textures) - referenced)
    _require(not unused, f"pre-world art exported unreferenced textures: {unused}")

    if data["schema"] == SCHEMA:
        _appearance(data.get("appearance"))
    else:
        _require("appearance" not in data, "a v1 pre-world art export carries no appearance block")

    return data, sorted(textures.items())


def _choices(value, what):
    _require(isinstance(value, list), f"{what} is not a list")
    _require(len(value) <= _MAX_CHOICES, f"{what} has more than {_MAX_CHOICES} entries")
    return value


def _appearance(block):
    """Validate the v2 appearance block: every set and palette a body names exists and has a colour."""
    _require(isinstance(block, dict), "pre-world art v2 has no appearance block")
    sets = block.get("palette_sets")
    _require(isinstance(sets, dict) and sets, "appearance has no palette sets")
    for key, stops in sets.items():
        _require(_PALETTE_SET.fullmatch(key), f"appearance palette set key is not a 0x0F DID: {key!r}")
        _require(
            isinstance(stops, list) and 0 < len(stops) <= _MAX_STOPS,
            f"appearance palette set {key} has no stops (or too many)",
        )
        for stop in stops:
            _require(
                isinstance(stop, str) and _RGB.fullmatch(stop),
                f"appearance palette set {key} has a stop that is not RRGGBB: {stop!r}",
            )
    palettes = block.get("palettes")
    _require(isinstance(palettes, dict), "appearance has no palettes")
    for key, color in palettes.items():
        _require(_PALETTE.fullmatch(key), f"appearance palette key is not a 0x04 DID: {key!r}")
        _require(
            isinstance(color, str) and _RGB.fullmatch(color),
            f"appearance palette {key} is not RRGGBB: {color!r}",
        )

    def _set(value, what):
        _require(isinstance(value, str) and value in sets, f"{what} names no exported palette set: {value!r}")

    bodies = block.get("bodies")
    _require(
        isinstance(bodies, list) and 0 < len(bodies) <= _MAX_BODIES,
        "appearance has no bodies (or too many)",
    )
    known_kinds = set(APPEARANCE_KINDS.values())
    seen = set()
    for index, body in enumerate(bodies):
        _require(isinstance(body, dict), f"appearance body {index} is not an object")
        heritage = _int(body.get("heritage_key"), f"appearance body {index} heritage_key", minimum=1)
        gender = _int(body.get("gender_key"), f"appearance body {index} gender_key", minimum=1)
        _require((heritage, gender) not in seen, f"appearance repeats body ({heritage}, {gender})")
        seen.add((heritage, gender))
        where = f"appearance body ({heritage}, {gender})"
        _set(body.get("skin"), f"{where} skin")
        for color_index, value in enumerate(_choices(body.get("hair_colors"), f"{where} hair_colors")):
            _set(value, f"{where} hair color {color_index}")
        for color_index, value in enumerate(_choices(body.get("eye_colors"), f"{where} eye_colors")):
            _require(
                isinstance(value, str) and value in palettes,
                f"{where} eye color {color_index} names no exported palette: {value!r}",
            )
        for slot, kind_name in _CLOTHING_SLOTS.items():
            for style_index, style in enumerate(_choices(body.get(slot), f"{where} {slot}")):
                what = f"{where} {slot} style {style_index}"
                _require(isinstance(style, dict), f"{what} is not an object")
                kind = _int(style.get("kind"), f"{what} kind")
                _require(kind in known_kinds, f"{what} has an unknown kind: {kind!r}")
                _require(kind == APPEARANCE_KINDS[kind_name], f"{what} is kind {kind}, not {kind_name}")
                _require(
                    _int(style.get("style_index"), f"{what} style_index") == style_index,
                    f"{what} style_index is not its place in the list",
                )
                _text(style.get("name"), f"{what} name")
                colors = _choices(style.get("colors"), f"{what} colors")
                _require(colors, f"{what} has no colors")
                for color_index, value in enumerate(colors):
                    _set(value, f"{what} color {color_index}")


def object_path_for_did(did):
    """Deterministic UTexture2D object path a texture DID imports to (see PREWORLD_OBJECT_DIR)."""
    stem = did[2:]  # strip the 0x
    return f"{PREWORLD_OBJECT_DIR}/{stem}.{stem}"


def build_runtime_manifest(model, textures, asset_paths=None):
    """Rewrite the validated raw-DID ``model`` into the runtime (object-path) manifest the
    pre-world screen reads. Shared by import_preworld_art (which passes ``asset_paths`` = the real,
    possibly name-sanitised imported object paths) and the cookless pipeline (which passes none, so
    every DID maps to object_path_for_did). Pure data transform -- no editor."""
    assets = asset_paths or {did: object_path_for_did(did) for did, _ in textures}
    runtime = json.loads(json.dumps(model))
    runtime["schema"] = RUNTIME_SCHEMA
    for key in ("textures", "problems", "problem_count"):
        runtime.pop(key, None)

    def resolve(container, field):
        did = container.get(field)
        if did is not None:
            container[field] = assets[did]

    for entry in runtime["heritages"] + runtime["professions"]:
        resolve(entry, "illustration")
        resolve(entry, "icon")
    for gender in runtime["genders"]:
        resolve(gender, "icon")
    for field in ("image", "marker_normal", "marker_selected"):
        resolve(runtime["map"], field)
    return runtime
