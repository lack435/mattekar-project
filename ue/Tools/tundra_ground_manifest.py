"""Pure manifest contract for preserving the accepted tundra ground material across rebuilds."""

MAP_ROLES = ("base_color", "normal", "surface", "macro_surface")
SCALE_FIELDS = ("tile_scale_m", "macro_scale_m")


def resolve_tundra_ground(manifest, asset_exists):
    """Return validated material-builder inputs, or None when no tundra binding is declared.

    A declared but incomplete binding fails loudly. Silently rebuilding the shared terrain master
    without these inputs would leave terrain_splat.json claiming a feature the material no longer has.
    """
    record = manifest.get("tundra_ground")
    if record is None:
        return None
    if not isinstance(record, dict) or not isinstance(record.get("maps"), dict):
        raise RuntimeError("terrain_splat tundra_ground binding must contain a maps object")

    maps = record["maps"]
    resolved = {}
    for role in MAP_ROLES:
        asset_path = maps.get(role)
        if not isinstance(asset_path, str) or not asset_path or not asset_exists(asset_path):
            raise RuntimeError(f"terrain_splat tundra_ground {role} asset is missing: {asset_path!r}")
        resolved[role] = asset_path
    for field in SCALE_FIELDS:
        try:
            value = float(maps[field])
        except (KeyError, TypeError, ValueError) as exc:
            raise RuntimeError(f"terrain_splat tundra_ground {field} is invalid") from exc
        if value <= 0.0:
            raise RuntimeError(f"terrain_splat tundra_ground {field} must be positive")
        resolved[field] = value
    return resolved


def preserve_tundra_ground(existing_manifest, rebuilt_manifest):
    """Carry the accepted binding across a shared-material sidecar rebuild."""
    merged = dict(rebuilt_manifest)
    if isinstance(existing_manifest, dict) and "tundra_ground" in existing_manifest:
        merged["tundra_ground"] = existing_manifest["tundra_ground"]
    return merged
