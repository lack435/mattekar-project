"""Validate datpipe's spell-icon export manifest without depending on Unreal."""
from __future__ import annotations

import json
import os
import re


SCHEMA = "mattekar.datpipe.spell-icons.v1"
_DID = re.compile(r"^0x06[0-9A-F]{6}$")
_SPELL_ID = re.compile(r"^0x[0-9A-F]{8}$")


def load_spell_icon_manifest(path):
    """Return sorted (DID string, absolute image path) pairs or fail closed."""
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    if data.get("schema") != SCHEMA:
        raise ValueError(f"unsupported spell-icon schema: {data.get('schema')!r}")
    icons = data.get("icons")
    spells = data.get("spells")
    if not isinstance(icons, dict) or not icons:
        raise ValueError("spell-icon manifest has no icons")
    if not isinstance(spells, dict) or not spells:
        raise ValueError("spell-icon manifest has no spells")
    spell_count = data.get("spell_count")
    supported_count = data.get("supported_spell_count")
    unsupported_count = data.get("unsupported_spell_count")
    if unsupported_count != 0:
        raise ValueError("spell-icon export contains unsupported spell icons")
    if spell_count != len(spells) or supported_count != spell_count:
        raise ValueError("spell-icon spell counts disagree with the spell map")
    if data.get("unique_icon_count") != len(icons):
        raise ValueError("spell-icon unique_icon_count disagrees with icons")
    if data.get("failed_icon_count") != 0 or data.get("failed_icons"):
        raise ValueError("spell-icon export contains decode failures")

    for spell_id, did in spells.items():
        if not isinstance(spell_id, str) or not _SPELL_ID.fullmatch(spell_id):
            raise ValueError(f"invalid spell id in spell-icon manifest: {spell_id!r}")
        if not isinstance(did, str) or not _DID.fullmatch(did):
            raise ValueError(f"invalid icon DID for spell {spell_id}: {did!r}")
    if set(spells.values()) != set(icons):
        raise ValueError("spell-icon dictionary is not the deduplicated spell-map union")

    root = os.path.dirname(os.path.realpath(path))
    result = []
    for did, relative in sorted(icons.items()):
        if not isinstance(did, str) or not _DID.fullmatch(did):
            raise ValueError(f"invalid spell-icon DID: {did!r}")
        if not isinstance(relative, str):
            raise ValueError(f"spell-icon {did} path is not a string")
        normalized = relative.replace("\\", "/")
        extension = os.path.splitext(normalized)[1].lower()
        if extension not in (".png", ".jpg", ".jpeg"):
            raise ValueError(f"spell-icon {did} has unsupported image type: {relative!r}")
        expected = did[2:] + extension
        if normalized != f"textures/{expected}":
            raise ValueError(f"spell-icon {did} path is not canonical: {relative!r}")
        absolute = os.path.realpath(os.path.join(root, normalized))
        if os.path.normcase(os.path.commonpath((root, absolute))) != os.path.normcase(root):
            raise ValueError(f"spell-icon {did} path escapes the export root")
        if not os.path.isfile(absolute):
            raise ValueError(f"spell-icon {did} image is missing: {absolute}")
        result.append((did, absolute))
    return result
