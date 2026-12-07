"""Pure manifest contract for preserving the bounded volcanic terrain materials."""

MAP_ROLES = ("base_color", "normal", "surface", "macro_surface")
SCALE_FIELDS = ("tile_scale_m", "macro_scale_m")
MATERIAL_KEYS = ("obsidian", "cooling_lava", "ash", "caldera_snow")
PILLAR_SETUPS = ("0x02000D66", "0x02000D67", "0x02000D68")
DEAD_TREE_SETUPS = ("0x020004C7", "0x0200071F", "0x02000847")
# The exact volcanic island: the 123 landblocks of land connected to 0xB9EE inside the bounding box
# 0xB3-0xBF x 0xE8-0xF4, excluding the 26 sea blocks inside that box. One row per Y from 0xE8
# upward, bit 0 = X 0xB3. Mirrors VolcanicIslandRows in AcWorldStreamerHelpers.h exactly.
ISLAND_ROWS = (0x07BC, 0x07BC, 0x0FBF, 0x1FBF, 0x1E0F, 0x1FFF, 0x1FFF,
               0x1FFF, 0x1FFE, 0x07FC, 0x07F8, 0x03F8, 0x0040)
STUDY_LANDBLOCKS = tuple(
    f"0x{x:02X}{y:02X}"
    for x in range(0xB3, 0xC0) for y in range(0xE8, 0xF5)
    if (ISLAND_ROWS[y - 0xE8] >> (x - 0xB3)) & 1)


def resolve_volcanic_pillar_binding(manifest, asset_exists):
    """Validate the optional bounded material-only pillar treatment."""
    record = manifest.get("volcanic_ground")
    if record is None or record.get("pillar_material") is None:
        return None
    binding = record["pillar_material"]
    if not isinstance(binding, dict):
        raise RuntimeError("terrain_splat volcanic pillar binding must be an object")
    asset = binding.get("asset")
    if not isinstance(asset, str) or not asset or not asset_exists(asset):
        raise RuntimeError(f"terrain_splat volcanic pillar material is missing: {asset!r}")
    if tuple(binding.get("setups") or ()) != PILLAR_SETUPS:
        raise RuntimeError("terrain_splat volcanic pillar setups must match the inventoried family")
    if tuple(binding.get("landblocks") or ()) != STUDY_LANDBLOCKS:
        raise RuntimeError("terrain_splat volcanic pillar scope must match the island study")
    return {"asset": asset, "setups": PILLAR_SETUPS, "landblocks": STUDY_LANDBLOCKS}


def resolve_volcanic_dead_tree_binding(manifest):
    """Validate the optional retained-mesh deadwood tint treatment."""
    record = manifest.get("volcanic_ground")
    if record is None or record.get("dead_tree_material") is None:
        return None
    binding = record["dead_tree_material"]
    if not isinstance(binding, dict):
        raise RuntimeError("terrain_splat volcanic dead-tree binding must be an object")
    if binding.get("mode") != "retained-weather-wrapper-tint":
        raise RuntimeError("terrain_splat volcanic dead-tree mode is invalid")
    if tuple(binding.get("setups") or ()) != DEAD_TREE_SETUPS:
        raise RuntimeError("terrain_splat volcanic dead-tree setups must match the inventoried family")
    if tuple(binding.get("landblocks") or ()) != STUDY_LANDBLOCKS:
        raise RuntimeError("terrain_splat volcanic dead-tree scope must match the island study")
    return {
        "mode": binding["mode"],
        "setups": DEAD_TREE_SETUPS,
        "landblocks": STUDY_LANDBLOCKS,
    }


def resolve_volcanic_ground(manifest, asset_exists):
    """Return validated material-builder inputs, or None when no binding is declared."""
    record = manifest.get("volcanic_ground")
    if record is None:
        return None
    if not isinstance(record, dict) or not isinstance(record.get("materials"), dict):
        raise RuntimeError("terrain_splat volcanic_ground binding must contain materials")
    materials = record["materials"]
    if set(materials) != set(MATERIAL_KEYS):
        raise RuntimeError(
            "terrain_splat volcanic_ground materials must be obsidian, cooling_lava, ash, "
            "and caldera_snow")
    resolved = {}
    for key in MATERIAL_KEYS:
        material = materials[key]
        if not isinstance(material, dict):
            raise RuntimeError(f"terrain_splat volcanic_ground {key} must be an object")
        maps = material.get("maps")
        if not isinstance(maps, dict):
            raise RuntimeError(f"terrain_splat volcanic_ground {key} must contain maps")
        item = {}
        for role in MAP_ROLES:
            asset_path = maps.get(role)
            if not isinstance(asset_path, str) or not asset_path or not asset_exists(asset_path):
                raise RuntimeError(
                    f"terrain_splat volcanic_ground {key} {role} asset is missing: {asset_path!r}")
            item[role] = asset_path
        for field in SCALE_FIELDS:
            try:
                value = float(maps[field])
            except (KeyError, TypeError, ValueError) as exc:
                raise RuntimeError(
                    f"terrain_splat volcanic_ground {key} {field} is invalid") from exc
            if value <= 0.0:
                raise RuntimeError(
                    f"terrain_splat volcanic_ground {key} {field} must be positive")
            item[field] = value
        resolved[key] = item
    resolve_volcanic_pillar_binding(manifest, asset_exists)
    resolve_volcanic_dead_tree_binding(manifest)
    return resolved


def preserve_volcanic_ground(existing_manifest, rebuilt_manifest):
    """Carry the accepted binding across a shared-material sidecar rebuild."""
    merged = dict(rebuilt_manifest)
    if isinstance(existing_manifest, dict) and "volcanic_ground" in existing_manifest:
        merged["volcanic_ground"] = existing_manifest["volcanic_ground"]
    return merged
