"""Pure manifest contract for preserving the accepted Holtburg town turf across rebuilds."""

# The four maps plus the one Texture2DArray the ground expression actually samples (slices in
# this order); the per-map assets stay recorded for provenance and rebuilds.
MAP_ROLES = ("base_color", "normal", "surface", "macro_surface", "array")
SCALE_FIELDS = ("tile_scale_m", "macro_scale_m")


def resolve_holtburg_turf(manifest, asset_exists):
    """Return validated material-builder inputs, or None when no turf binding is declared.

    A declared but incomplete binding fails loudly: silently rebuilding the shared terrain
    master without these inputs would leave terrain_splat.json claiming a feature the
    material no longer has.
    """
    record = manifest.get("holtburg_turf")
    if record is None:
        return None
    if not isinstance(record, dict) or not isinstance(record.get("maps"), dict):
        raise RuntimeError("terrain_splat holtburg_turf binding must contain a maps object")

    maps = record["maps"]
    resolved = {}
    for role in MAP_ROLES:
        asset_path = maps.get(role)
        if not isinstance(asset_path, str) or not asset_path or not asset_exists(asset_path):
            raise RuntimeError(f"terrain_splat holtburg_turf {role} asset is missing: {asset_path!r}")
        resolved[role] = asset_path
    for field in SCALE_FIELDS:
        try:
            value = float(maps[field])
        except (KeyError, TypeError, ValueError) as exc:
            raise RuntimeError(f"terrain_splat holtburg_turf {field} is invalid") from exc
        if value <= 0.0:
            raise RuntimeError(f"terrain_splat holtburg_turf {field} must be positive")
        resolved[field] = value
    return resolved


def preserve_holtburg_turf(existing_manifest, rebuilt_manifest):
    """Carry the accepted binding across a shared-material sidecar rebuild."""
    merged = dict(rebuilt_manifest)
    if isinstance(existing_manifest, dict) and "holtburg_turf" in existing_manifest:
        merged["holtburg_turf"] = existing_manifest["holtburg_turf"]
    return merged
