"""Validate datpipe's item-icon export manifest without depending on Unreal."""
from __future__ import annotations

import json
import os
import re


SCHEMA = "mattekar.datpipe.item-icons.v1"
_DID = re.compile(r"^0x06[0-9A-F]{6}$")


def load_item_icon_manifest(path, required_dids=()):
    """Return sorted (DID string, absolute image path) pairs or fail closed."""
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    if data.get("schema") != SCHEMA:
        raise ValueError(f"unsupported item-icon schema: {data.get('schema')!r}")
    icons = data.get("icons")
    if not isinstance(icons, dict) or not icons:
        raise ValueError("item-icon manifest has no icons")
    declared = data.get("declared_icon_count")
    exported = data.get("exported_icon_count")
    failed_count = data.get("failed_icon_count")
    failed = data.get("failed_icons")
    if not isinstance(declared, int) or declared <= 0:
        raise ValueError("item-icon declared count is invalid")
    if exported != len(icons):
        raise ValueError("item-icon exported count disagrees with icons")
    if not isinstance(failed, list) or failed_count != len(failed):
        raise ValueError("item-icon failure count disagrees with failures")
    if declared != exported + failed_count:
        raise ValueError("item-icon declared count is not export plus failures")
    for did in failed:
        if not isinstance(did, str) or not _DID.fullmatch(did):
            raise ValueError(f"invalid failed item-icon DID: {did!r}")
    if set(failed).intersection(icons):
        raise ValueError("item-icon DID is both exported and failed")
    missing_required = sorted(set(required_dids).difference(icons))
    if missing_required:
        raise ValueError(f"item-icon fixture DIDs are missing: {missing_required}")

    root = os.path.dirname(os.path.realpath(path))
    result = []
    for did, relative in sorted(icons.items()):
        if not isinstance(did, str) or not _DID.fullmatch(did):
            raise ValueError(f"invalid item-icon DID: {did!r}")
        if not isinstance(relative, str):
            raise ValueError(f"item-icon {did} path is not a string")
        normalized = relative.replace("\\", "/")
        extension = os.path.splitext(normalized)[1].lower()
        if extension not in (".png", ".jpg", ".jpeg"):
            raise ValueError(f"item-icon {did} has unsupported image type: {relative!r}")
        if normalized != f"textures/{did[2:]}{extension}":
            raise ValueError(f"item-icon {did} path is not canonical: {relative!r}")
        absolute = os.path.realpath(os.path.join(root, normalized))
        if os.path.normcase(os.path.commonpath((root, absolute))) != os.path.normcase(root):
            raise ValueError(f"item-icon {did} path escapes the export root")
        if not os.path.isfile(absolute):
            raise ValueError(f"item-icon {did} image is missing: {absolute}")
        result.append((did, absolute))
    return result, tuple(failed)
