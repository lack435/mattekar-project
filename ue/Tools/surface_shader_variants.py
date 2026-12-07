"""Pure contract helpers for ADR 0027 P4-B surface shader variants.

Kept free of the Unreal Python module so focused tests can validate the authored
family/tier product without booting the editor.
"""

SCHEMA_VERSION = 1
TIERS = ("off", "low", "high", "ultra")

FAMILIES = (
    ("runtime_surface", "/Game/Mattekar/RuntimeContent/M_RuntimeContentSurface.M_RuntimeContentSurface"),
    ("runtime_opaque", "/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"),
    ("terrain", "/Game/Mattekar/RuntimeContent/M_AcTerrainSplat.M_AcTerrainSplat"),
    ("opaque", "/Game/Mattekar/RuntimeContent/M_AcSurfaceOpaque.M_AcSurfaceOpaque"),
    ("mask", "/Game/Mattekar/RuntimeContent/M_AcSurfaceMask.M_AcSurfaceMask"),
    ("blend", "/Game/Mattekar/RuntimeContent/M_AcSurfaceBlend.M_AcSurfaceBlend"),
    ("override", "/Game/Mattekar/RuntimeContent/M_AcOverride.M_AcOverride"),
    ("palette", "/Game/Mattekar/RuntimeContent/M_AcPaletteLUT.M_AcPaletteLUT"),
    ("palette_dissolve", "/Game/Mattekar/RuntimeContent/M_AcPaletteLutDissolve.M_AcPaletteLutDissolve"),
    ("body_dissolve", "/Game/Mattekar/RuntimeContent/M_AcBodyDissolve.M_AcBodyDissolve"),
)


def variant_asset_name(family, tier):
    family_token = "".join(part.title() for part in family.split("_"))
    return f"MI_AcSurface{family_token}_{tier.title()}"


def build_manifest_rows(root="/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"):
    rows = []
    for family, source in FAMILIES:
        for tier_index, tier in enumerate(TIERS):
            name = variant_asset_name(family, tier)
            rows.append({
                "family": family,
                "tier": tier,
                "tier_index": tier_index,
                "source": source,
                "path": f"{root}/{name}.{name}",
                "class": "MaterialInstanceConstant",
            })
    return rows


def build_manifest(root="/Game/Mattekar/RuntimeContent/SurfaceShaderVariants"):
    return {"schema_version": SCHEMA_VERSION, "variants": build_manifest_rows(root)}


def validate_manifest(document):
    if not isinstance(document, dict) or document.get("schema_version") != SCHEMA_VERSION:
        return False
    rows = document.get("variants")
    if not isinstance(rows, list):
        return False
    expected = {
        (family, tier, tier_index, source)
        for family, source in FAMILIES
        for tier_index, tier in enumerate(TIERS)
    }
    actual = set()
    for row in rows:
        if not isinstance(row, dict):
            return False
        key = (row.get("family"), row.get("tier"), row.get("tier_index"), row.get("source"))
        if key not in expected or key in actual:
            return False
        if row.get("class") != "MaterialInstanceConstant" or not row.get("path"):
            return False
        actual.add(key)
    return actual == expected


# Authored masters that embed the compose_wet_only (or vegetation) tier gates
# (SurfaceTierEnabled/SurfaceTierHigh, default on) but are not curated families. Static switches only
# change through a MIC, so each one carries its own four tier instances in a SurfaceTiers/ folder
# beside it; the runtime appends them to the family table so ResolveSurfaceShaderVariant selects the
# player's tier (issue #2701). authored_surface_tiers.py discovers them from the content roots (issue
# #2770): there is no list to forget to update.
AUTHORED_SCHEMA_VERSION = 1


def object_path(package_path):
    """'/Game/A/M_X' -> '/Game/A/M_X.M_X'; an object path passes through."""
    if "." in package_path.rsplit("/", 1)[-1]:
        return package_path
    return f"{package_path}.{package_path.rsplit('/', 1)[-1]}"


def authored_variant_path(master, tier):
    """Object path of an authored master's tier MIC: <folder>/SurfaceTiers/MI_<stem>_Surface<Tier>."""
    package = object_path(master).split(".", 1)[0]
    folder, name = package.rsplit("/", 1)
    stem = name[2:] if name.startswith("M_") else name
    variant = f"MI_{stem}_Surface{tier.title()}"
    return f"{folder}/SurfaceTiers/{variant}.{variant}"


def build_authored_manifest(masters):
    return {"schema_version": AUTHORED_SCHEMA_VERSION, "materials": [
        {"source": object_path(master),
         "variants": [authored_variant_path(master, tier) for tier in TIERS]}
        for master in masters]}


def validate_authored_manifest(document):
    if not isinstance(document, dict) or document.get("schema_version") != AUTHORED_SCHEMA_VERSION:
        return False
    rows = document.get("materials")
    if not isinstance(rows, list):
        return False
    curated = {source for _, source in FAMILIES}
    seen = set()
    for row in rows:
        if not isinstance(row, dict):
            return False
        source, variants = row.get("source"), row.get("variants")
        if not isinstance(source, str) or source in curated or source in seen:
            return False
        if not isinstance(variants, list) or len(variants) != len(TIERS):
            return False
        if any(not isinstance(path, str) or not path for path in variants) or \
                len(set(variants)) != len(TIERS):
            return False
        seen.add(source)
    return True
