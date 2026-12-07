"""Terrain artifact identity + fail-closed staging gate (conformance STAGE T1).

The old import gate (import_assets.blob_fingerprint) hashed only each blob's name + byte SIZE +
first/last 1 MiB, on the (now-obsolete) assumption that terrain_control.bin was tens of GB. It is
~52 MiB today, so a FULL content hash is cheap -- and the sampled hash has a real hole: an equal-size
interior-only mutation slips through. This module is the single, pure (stdlib-only, no `unreal`) source
of truth for terrain staging identity, imported by ue/Tools/import_assets.py and unit-tested directly.

Contract enforced by the terrain staging pass:
  * a durable digest (full SHA-256 of terrain_world.bin AND terrain_control.bin) participates in the gate;
  * an equal-size interior change re-copies (content hash, not size sample);
  * the copied destination is re-hashed and checked against the source digest (fail closed on mismatch);
  * a missing / partial / mismatched file fails closed (raises), never silently ships stale terrain;
  * generic large-blob behaviour for UNRELATED placement blobs is left untouched (only terrain changes).
"""
import hashlib
import json
import os
import struct

TERRAIN_BLOBS = ("terrain_world.bin", "terrain_control.bin")
MANIFEST_NAME = "terrain_world.json"


class TerrainStagingError(Exception):
    """A terrain staging invariant was violated (missing/partial/mismatched blob). Fail closed."""


def full_sha256(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(chunk), b""):
            h.update(block)
    return h.hexdigest()


def read_actw_header(path):
    """terrain_world.bin header (ADR 0003 / TerrainWorld.cs). Byte-packed, little-endian."""
    with open(path, "rb") as f:
        head = f.read(22)
    if len(head) < 22 or head[:4] != b"ACTW":
        raise TerrainStagingError(f"{path}: not an ACTW blob")
    version, = struct.unpack_from("<I", head, 4)
    vertex_dim, = struct.unpack_from("<H", head, 8)
    cell_size_m, = struct.unpack_from("<f", head, 10)
    count, = struct.unpack_from("<I", head, 14)
    table_len, = struct.unpack_from("<I", head, 18)
    return {"version": version, "vertex_dim": vertex_dim, "cell_size_m": cell_size_m,
            "landblock_count": count, "height_table_len": table_len}


def read_actc_header(path):
    """terrain_control.bin header (14 bytes: magic, version, controlRes u16, count u32)."""
    with open(path, "rb") as f:
        head = f.read(14)
    if len(head) < 14 or head[:4] != b"ACTC":
        raise TerrainStagingError(f"{path}: not an ACTC blob")
    version, = struct.unpack_from("<I", head, 4)
    control_res, = struct.unpack_from("<H", head, 8)
    count, = struct.unpack_from("<I", head, 10)
    return {"version": version, "control_res": control_res, "landblock_count": count}


def compute_identity(out_dir, source_dat=None):
    """Durable identity block for terrain_world.json: full digests, format versions, dims, counts, and
    (optionally) the source DAT identity. Raises TerrainStagingError if a blob is missing/malformed."""
    world = os.path.join(out_dir, "terrain_world.bin")
    control = os.path.join(out_dir, "terrain_control.bin")
    for p in (world, control):
        if not os.path.exists(p):
            raise TerrainStagingError(f"missing terrain blob: {p}")
    w = read_actw_header(world)
    c = read_actc_header(control)
    ident = {
        "terrain_world_sha256": full_sha256(world),
        "terrain_control_sha256": full_sha256(control),
        "terrain_world_bytes": os.path.getsize(world),
        "terrain_control_bytes": os.path.getsize(control),
        "actw_version": w["version"],
        "actc_version": c["version"],
        "vertex_dim": w["vertex_dim"],
        "control_res": c["control_res"],
        "landblock_count": w["landblock_count"],
        "block_meters": (w["vertex_dim"] - 1) * w["cell_size_m"],
    }
    if w["landblock_count"] != c["landblock_count"]:
        raise TerrainStagingError(
            f"landblock count mismatch: ACTW {w['landblock_count']} vs ACTC {c['landblock_count']}")
    if source_dat:
        ident["source_dat"] = source_dat
    return ident


def source_digests(out_dir):
    """{blob_name: sha256} for the two terrain blobs in `out_dir`. Missing file -> TerrainStagingError."""
    digests = {}
    for name in TERRAIN_BLOBS:
        p = os.path.join(out_dir, name)
        if not os.path.exists(p):
            raise TerrainStagingError(f"missing terrain blob: {p}")
        digests[name] = full_sha256(p)
    return digests


def verify_source_against_manifest(out_dir):
    """If terrain_world.json carries an `identity` block, verify the on-disk blobs match its declared
    digests (a mismatch means the manifest and blobs were produced by different exports -> fail closed).
    Returns the manifest identity dict (or None if absent). Raises on mismatch."""
    mpath = os.path.join(out_dir, MANIFEST_NAME)
    if not os.path.exists(mpath):
        return None
    try:
        manifest = json.load(open(mpath))
    except (OSError, ValueError) as e:
        raise TerrainStagingError(f"{mpath}: unreadable ({e})")
    ident = manifest.get("identity")
    if not ident:
        return None
    actual = source_digests(out_dir)
    for name, key in (("terrain_world.bin", "terrain_world_sha256"),
                      ("terrain_control.bin", "terrain_control_sha256")):
        declared = ident.get(key)
        if declared and declared != actual[name]:
            raise TerrainStagingError(
                f"{name}: manifest identity {declared[:12]}... != actual {actual[name][:12]}... "
                f"(manifest and blobs are from different exports)")
    return ident


def terrain_stage_fingerprint(out_dir):
    """Content fingerprint for the skip gate: full SHA-256 of BOTH blobs + the manifest bytes, folded
    with the format versions. Unlike the size-sampled blob_fingerprint this closes the equal-size
    interior hole -- any content change re-copies. Cheap now that the control blob is ~52 MiB."""
    h = hashlib.sha256()
    digests = source_digests(out_dir)
    for name in TERRAIN_BLOBS:
        h.update(f"{name}:{digests[name]}".encode())
    mpath = os.path.join(out_dir, MANIFEST_NAME)
    if os.path.exists(mpath):
        with open(mpath, "rb") as f:
            h.update(b"manifest:")
            h.update(f.read())
    return h.hexdigest()


def verify_destination(dst_dir, expected_digests):
    """Re-hash the staged destination blobs and confirm they match the source digests. Raises
    TerrainStagingError on any missing or mismatched file (fail closed)."""
    for name, expected in expected_digests.items():
        p = os.path.join(dst_dir, name)
        if not os.path.exists(p):
            raise TerrainStagingError(f"staged blob missing after copy: {p}")
        actual = full_sha256(p)
        if actual != expected:
            raise TerrainStagingError(
                f"staged {name} digest {actual[:12]}... != source {expected[:12]}... "
                "(partial/corrupt copy)")
