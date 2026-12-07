"""Verify production catalog object paths/classes before UAT starts cooking."""

import hashlib
import os
import shlex
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.rendition import production_pack_v1 as production_pack
from tools.rendition import strict_json


SELECTION_ENV = "MATTEKAR_RENDITION_SELECTION"


def selection_path():
    value = os.environ.get(SELECTION_ENV)
    if value:
        return value
    prefix = "-MattekarRenditionSelection="
    for argument in shlex.split(unreal.SystemLibrary.get_command_line(), posix=False):
        if argument.startswith(prefix):
            return argument[len(prefix):].strip('"')
    raise RuntimeError(
        f"{SELECTION_ENV} or -MattekarRenditionSelection=<path> is required")


def main():
    selected_path = Path(selection_path())
    selection = strict_json.loads(
        selected_path.read_bytes(), max_bytes=production_pack.MAX_PIPELINE_REPORT_BYTES)
    strict_json.require_members(
        selection, {"schema", "catalog_sha256", "objects", "selection_sha256"},
        "cook selection")
    if selection["schema"] != "mattekar.rendition-cook-selection.v1":
        raise RuntimeError("rendition cook selection schema is unsupported")
    strict_json.hex32(selection["catalog_sha256"], "cook selection catalog sha256")
    strict_json.hex32(selection["selection_sha256"], "cook selection sha256")
    if not isinstance(selection["objects"], list) or not selection["objects"]:
        raise RuntimeError("rendition cook selection objects are empty or invalid")
    core = {key: selection[key] for key in ("schema", "catalog_sha256", "objects")}
    actual_selection_sha = hashlib.sha256(strict_json.canonical_bytes(
        core, max_bytes=production_pack.MAX_PIPELINE_REPORT_BYTES,
        label="cook selection core")).hexdigest()
    if actual_selection_sha != selection["selection_sha256"]:
        raise RuntimeError("rendition cook selection checksum mismatch")
    catalog_path = selected_path.with_name("rendition_catalog.bin")
    catalog_bytes = catalog_path.read_bytes()
    if hashlib.sha256(catalog_bytes).hexdigest() != selection["catalog_sha256"]:
        raise RuntimeError("rendition cook selection does not bind the joined catalog")
    if selection["objects"] != production_pack._catalog_selection_objects(catalog_bytes):
        raise RuntimeError("rendition cook selection is not the complete joined catalog selection")
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    assets = {
        f"{data.package_name}.{data.asset_name}": data
        for data in registry.get_all_assets()
        if str(data.package_name).startswith("/Game/AcAssets/")
    }
    failures = []
    verified = 0
    previous_path = ""
    for row in selection.get("objects", []):
        strict_json.require_members(
            row, {"object_path", "expected_class"}, "cook selection object")
        object_path = row.get("object_path")
        expected_class = row.get("expected_class")
        if (not isinstance(object_path, str) or
                not object_path.startswith("/Game/AcAssets/") or
                object_path <= previous_path or not isinstance(expected_class, str) or
                not expected_class.startswith("/Script/") or expected_class.count(".") != 1):
            raise RuntimeError("rendition cook selection rows are malformed or noncanonical")
        previous_path = object_path
        data = assets.get(object_path)
        if not data or not data.is_valid():
            failures.append(f"missing:{object_path}")
            continue
        actual_class = (
            f"{data.asset_class_path.package_name}."
            f"{data.asset_class_path.asset_name}")
        if actual_class != expected_class:
            failures.append(
                f"wrong-class:{object_path}:expected={expected_class}:actual={actual_class}")
            continue
        verified += 1
    if failures:
        preview = "; ".join(failures[:20])
        raise RuntimeError(
            f"rendition cook selection rejected {len(failures)} object(s): {preview}")
    unreal.log(
        f"MATTEKAR_RENDITION_COOK_SELECTION PASS objects={verified} "
        f"catalog={selection.get('catalog_sha256', '')}")


main()
