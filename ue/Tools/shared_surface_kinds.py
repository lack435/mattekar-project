"""Read source-authored blend kinds for harvested AC surface materials."""

import glob
import os

from manifest_io import GENERATED_REMEDY, read_json_manifest


ALPHA_MODE_TO_KIND = {
    "OPAQUE": "Opaque",
    "MASK": "Mask",
    "BLEND": "Blend",
}
SHARED_SURFACE_PARENT_KINDS = tuple(ALPHA_MODE_TO_KIND.values())


def _invalid_harvest(message):
    return RuntimeError(f"{message}. {GENERATED_REMEDY}")


def load_shared_surface_kinds(source_dir):
    """Return lower-case material name -> Mattekar parent kind from harvest glTFs.

    glTF defaults an absent alphaMode to OPAQUE. Duplicate material names are
    accepted only when their source-authored blend kind agrees; disagreement is
    an invalid harvest and must fail before any material parents are rebuilt.
    """
    chunks = sorted(glob.glob(os.path.join(source_dir, "shared_materials_*.gltf")))
    kinds = {}
    for chunk in chunks:
        document = read_json_manifest(
            chunk,
            default={},
            description="shared material harvest",
            expect=dict,
            remedy=GENERATED_REMEDY,
        )
        if "materials" not in document:
            raise _invalid_harvest(f"shared material harvest has no materials section: {chunk}")
        materials = document["materials"]
        if not isinstance(materials, list):
            raise _invalid_harvest(f"shared material harvest has non-list materials: {chunk}")
        for material in materials:
            if not isinstance(material, dict):
                raise _invalid_harvest(f"shared material harvest has malformed material: {chunk}")
            name = material.get("name")
            if not isinstance(name, str) or not name:
                raise _invalid_harvest(f"shared material harvest has unnamed material: {chunk}")
            alpha_mode = material.get("alphaMode", "OPAQUE")
            if not isinstance(alpha_mode, str):
                raise _invalid_harvest(
                    f"shared material {name} has invalid alphaMode in {chunk}")
            kind = ALPHA_MODE_TO_KIND.get(alpha_mode.upper())
            if kind is None:
                raise _invalid_harvest(
                    f"shared material {name} has unsupported alphaMode {alpha_mode!r} in {chunk}")
            key = name.lower()
            previous = kinds.get(key)
            if previous is not None and previous != kind:
                raise _invalid_harvest(
                    f"shared material {name} has conflicting kinds {previous} and {kind}")
            kinds[key] = kind
    return kinds


def require_complete_shared_surface_masters(masters):
    """Fail before touching MICs unless every required rebuilt parent loaded."""
    missing = [kind for kind in SHARED_SURFACE_PARENT_KINDS if masters.get(kind) is None]
    if missing:
        raise RuntimeError(
            "failed to build or load shared surface master(s): " + ", ".join(missing))


def resolve_shared_surface_master(name, source_kinds, surviving_kind, masters):
    """Resolve one MIC, using opaque only to recover already-orphaned legacy assets."""
    kind = source_kinds.get(name.lower()) or surviving_kind
    used_opaque_recovery = kind is None
    if used_opaque_recovery:
        kind = "Opaque"
    return kind, masters.get(kind), used_opaque_recovery


def classify_surviving_surface_parent(parent_path):
    """Return the blend family encoded by an old engine or Mattekar parent path."""
    path = parent_path.lower() if isinstance(parent_path, str) else ""
    return next(
        (kind for kind in SHARED_SURFACE_PARENT_KINDS if kind.lower() in path), None)


def is_shared_surface_name(name):
    """Return whether a registry asset is one of the surface_0x%08X MICs we own."""
    if not isinstance(name, str) or not name.startswith("surface_0x"):
        return False
    if len(name) != len("surface_0x00000000"):
        return False
    try:
        int(name[len("surface_0x"):], 16)
    except ValueError:
        return False
    return True
