"""terrain-proof -- deterministic Terrain Known-Good Conformance verifier (ADR 0003).

Pins representative landblock neighbourhoods as structural contracts across the terrain pipeline:
DAT records -> staged export blobs -> runtime mesh/control generation -> cross-landblock seams ->
world-origin rebasing. Expected values are independently re-derived (raw CellLandblock records +
the documented runtime math in terrain_model.py); the export + runtime must MATCH them.

Modes:
  terrain-proof --check      verify every known area against the frozen baseline (default; CI path).
  terrain-proof --record     RE-derive + write the baseline into known_areas.json (explicit; never CI).

Provenance of each expected value is tagged: "dat" = derived from raw CellLandblock (independent of the
export AND the runtime -- this is what guards the export); "export" = decoded from the staged blob
(an accepted source-of-truth for testing the RUNTIME, per the spec's baseline rule); "math" = pure
constants (UVs, topology) from the documented algorithm.

Paths (override via flags or env):
  --dat DIR         directory with client_cell_1.dat        (env AC_DAT_DIR, default <repo>/dat)
  --out DIR         datpipe export dir with terrain_world.bin / terrain_control.bin / terrain_world.json
                    (env AC_TERRAIN_OUT, default <repo>/datpipe/out)
  --manifest PATH   known_areas.json (default <repo>/tests/terrain/known_areas.json)

Output: human-readable pass/fail to stderr; machine-readable JSON to --json PATH (or stdout with
--json -). Exit 0 = all contracts hold; 1 = any mismatch/missing baseline; 2 = setup error.
"""
import argparse
import hashlib
import json
import os
import struct
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, os.path.dirname(_HERE))

from terrain_conformance import terrain_model as tm
from terrain_conformance.datfile import DatFile, load_landblock, all_landblock_words, CellLandblock

REPO = os.path.abspath(os.path.join(_HERE, "..", ".."))
WATER_TYPE = 0x10


# ---------------------------------------------------------------------------- hashing helpers
def _sha_bytes(b):
    return hashlib.sha256(b).hexdigest()


def _sha_json(obj):
    return hashlib.sha256(json.dumps(obj, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _round_vecs(vecs, places):
    return [[round(c, places) for c in v] for v in vecs]


# ---------------------------------------------------------------------------- export blob (ACTW)
class WorldBlob:
    """Reads terrain_world.bin: header (versions/dims) + per-landblock height[81]/terrain[81]."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            data = f.read()
        self.raw = data
        magic, ver, vdim = struct.unpack_from("<4sIH", data, 0)
        cellm = struct.unpack_from("<f", data, 10)[0]
        count, tablelen = struct.unpack_from("<II", data, 14)
        if magic != b"ACTW":
            raise ValueError(f"{path}: bad magic {magic!r}")
        self.version = ver
        self.vertex_dim = vdim
        self.cell_size_m = cellm
        self.count = count
        self.table_len = tablelen
        self.table = list(struct.unpack_from(f"<{tablelen}f", data, 22))
        self._recs = {}
        rec = 2 + 81 + 81 * 2
        base = 22 + tablelen * 4
        for i in range(count):
            o = base + i * rec
            x, y = data[o], data[o + 1]
            self._recs[(x << 8) | y] = o

    def record(self, word):
        o = self._recs.get(word)
        if o is None:
            return None
        h = list(self.raw[o + 2:o + 2 + 81])
        t = list(struct.unpack_from("<81H", self.raw, o + 2 + 81))
        return h, t


# ---------------------------------------------------------------------------- per-area derivation
def derive_area(entry, dat, world, control):
    """Compute every structural contract value for one known area from the independent sources.
    Returns (values, seam_ok, notes) where `values` is the baseline dict."""
    word = int(entry["center_word"], 16)
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    radius = int(entry.get("radius", 1))
    notes = []

    # -- raw DAT record (independent oracle: guards the export) --
    lb = load_landblock(dat, word)
    if lb is None:
        raise ValueError(f"0x{word:04X}: absent from cell DAT")
    dat_record_bytes = struct.pack("<81B", *lb.height) + struct.pack("<81H", *lb.terrain)

    # -- export record must byte-match the raw DAT (staged-blob identity vs source of truth) --
    wr = world.record(word)
    export_matches_dat = wr is not None and wr[0] == lb.height and wr[1] == lb.terrain

    # -- neighbourhood heights for seam-aware geometry --
    heights = {}
    for dy in range(-radius, radius + 1):
        for dx in range(-radius, radius + 1):
            nx, ny = lb_x + dx, lb_y + dy
            if 0 <= nx <= 0xFF and 0 <= ny <= 0xFF:
                nlb = load_landblock(dat, (nx << 8) | ny)
                if nlb is not None:
                    heights[(nx, ny)] = nlb.height

    # -- geometry (derived from DAT heights + export height-table) --
    positions = tm.vertex_positions(word, lb.height, world.table)
    uvs = tm.vertex_uvs()
    normals = tm.vertex_normals(lb_x, lb_y, heights, world.table)
    tris = tm.block_topology(lb_x, lb_y)
    splits = tm.split_bitmap(lb_x, lb_y)
    edges = tm.edge_rows(lb.height)

    # -- seams: this block's shared edge equals the neighbour's opposite edge (real vertex sharing) --
    seams = []
    seam_ok = True
    for nb_word, this_edge, nb_edge in tm.seam_pairs(word):
        nb_x, nb_y = (nb_word >> 8) & 0xFF, nb_word & 0xFF
        nlb = heights.get((nb_x, nb_y))
        if nlb is None:
            continue
        this_row = tm.edge_rows(lb.height)[this_edge]
        nb_row = tm.edge_rows(nlb)[nb_edge]
        ok = this_row == nb_row
        seam_ok = seam_ok and ok
        seams.append({"neighbor": f"0x{nb_word:04X}", "this_edge": this_edge,
                      "neighbor_edge": nb_edge, "equal": ok})

    # -- control (decoded from the export blob) --
    # Mirror SpawnTerrainGenerated's two texture paths: a uniform ISLAND (kind-0 with all neighbours
    # identical-uniform) uploads a 1x1 clamped texture (padded=False); everything else builds the
    # (res+2) padded plane with 8 neighbour gutters (padded=True).
    kind = control.record_kind(word)
    is_island = tm.uniform_island(control, word)
    center_planes = control.read_planes(word)
    control_info = {"kind": kind, "res": control.res, "bytes_per_texel": control.bpt,
                    "uniform_island": is_island}
    if center_planes is not None:
        idx_plane, wt_plane = center_planes
        control_info["idx_sha256"] = _sha_bytes(bytes(idx_plane))
        control_info["wt_sha256"] = _sha_bytes(bytes(wt_plane))
        # idx.R must be a valid terrain-type byte across the plane (structural sanity).
        control_info["idx_base_types"] = sorted(set(idx_plane[0::control.bpt]))
        if is_island:
            # 1x1 fast path: no padded plane / gutters; the constant bytes ARE the map.
            control_info["fast_path"] = "uniform_1x1"
            control_info["uniform_bytes"] = list(control.index[word][1])   # idxR idxG wtR wtG
            control_info["uv_params"] = tm.control_uv_params(word, control.res, padded=False)
        else:
            padded = tm.build_padded_control(control, word)
            if padded is not None:
                p_idx, p_wt, m = padded
                control_info["padded_res"] = m
                control_info["padded_idx_sha256"] = _sha_bytes(bytes(p_idx))
                control_info["padded_wt_sha256"] = _sha_bytes(bytes(p_wt))
                control_info["gutter_orientation_ok"] = _check_gutters(control, word, p_idx, m)
            control_info["uv_params"] = tm.control_uv_params(word, control.res, padded is not None)

    # -- placement + world-origin rebase invariance --
    at0 = tm.landblock_placement(word, (0, 0, 0))
    shift = (round(at0[0]), round(at0[1]), 0)   # rebase so this block lands near origin
    shifted = tm.landblock_placement(word, shift)
    rebase_ok = (abs(shifted[0] - (at0[0] - shift[0])) < 1e-6 and
                 abs(shifted[1] - (at0[1] - shift[1])) < 1e-6 and
                 abs(shifted[2] - (at0[2] - shift[2])) < 1e-6)

    values = {
        "center_word": f"0x{word:04X}",
        "landblock": [lb_x, lb_y],
        "radius": radius,
        "actw": {
            "provenance": "dat",
            "record_sha256": _sha_bytes(dat_record_bytes),
            "height_min": min(lb.height), "height_max": max(lb.height),
            "distinct_types": sorted(set((t & 0x7F) >> 2 for t in lb.terrain)),
            "road_vertices": sum(1 for t in lb.terrain if (t & 0x3) != 0),
            "has_objects": lb.has_objects,
            "export_matches_dat": export_matches_dat,
        },
        "geometry": {
            "provenance": "dat+math",
            "vertex_count": len(positions),
            "triangle_count": len(tris) // 3,
            "positions_sha256": _sha_json(_round_vecs(positions, 3)),
            "uvs_sha256": _sha_json(_round_vecs(uvs, 6)),
            "normals_sha256": _sha_json(tm.quantize_normals(normals, 4)),
            "topology_sha256": _sha_json(tris),
            "split_bitmap_sha256": _sha_json(splits),
            "edges": edges,
        },
        "seams": seams,
        "control": {"provenance": "export", **control_info},
        "placement": {
            "provenance": "math",
            "at_origin": [round(c, 3) for c in at0],
            "rebase_shift": list(shift),
            "after_rebase": [round(c, 3) for c in shifted],
            "rebase_invariant": rebase_ok,
        },
    }
    return values, (seam_ok and export_matches_dat and rebase_ok), notes


def _check_gutters(control, word, padded_idx, m):
    """Verify each of the padded plane's 4 edge strips equals the corresponding neighbour's opposite
    edge (independently re-read) -- proves gutter ORIENTATION. Corners excluded (single texels)."""
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    n = control.res
    bpt = control.bpt
    ok = True

    def padded_texel(px, py):
        o = (py * m + px) * bpt
        return bytes(padded_idx[o:o + bpt])

    # For each cardinal neighbour, compare the padded gutter line to the neighbour's touching edge.
    for (dx, dy, dst_line, nb_edge_fn) in (
        (-1, 0, 0, lambda s, r: (n - 1, r)),   # west gutter col 0 <- west neighbour east col
        (1, 0, m - 1, lambda s, r: (0, r)),    # east gutter col M-1 <- east neighbour west col
        (0, -1, 0, lambda s, r: (r, n - 1)),   # south gutter row 0 <- south neighbour north row
        (0, 1, m - 1, lambda s, r: (r, 0)),    # north gutter row M-1 <- north neighbour south row
    ):
        nb_x, nb_y = lb_x + dx, lb_y + dy
        if not (0 <= nb_x <= 255 and 0 <= nb_y <= 255):
            continue
        nb = control.read_planes((nb_x << 8) | nb_y)
        if nb is None:
            continue
        nb_idx = nb[0]
        for r in range(n):
            sx, sy = nb_edge_fn(None, r)
            nb_val = bytes(nb_idx[(sy * n + sx) * bpt:(sy * n + sx) * bpt + bpt])
            if dy == 0:
                pv = padded_texel(dst_line, r + 1)
            else:
                pv = padded_texel(r + 1, dst_line)
            if pv != nb_val:
                ok = False
                break
    return ok


# ---------------------------------------------------------------------------- record / check
def _dat_fingerprint(dat_path):
    """Cheap, stable identity of the source cell DAT (size + head/tail sample sha256)."""
    size = os.path.getsize(dat_path)
    h = hashlib.sha256()
    h.update(f"{os.path.basename(dat_path)}:{size}:".encode())
    with open(dat_path, "rb") as f:
        h.update(f.read(1 << 20))
        if size > (1 << 20):
            f.seek(size - (1 << 20))
            h.update(f.read(1 << 20))
    return {"file": os.path.basename(dat_path), "size": size, "sample_sha256": h.hexdigest()}


def _git_commit():
    """Short HEAD sha via git (robust to worktrees, where .git is a gitdir-pointer file)."""
    import subprocess
    try:
        out = subprocess.run(["git", "rev-parse", "--short=12", "HEAD"], cwd=REPO,
                             capture_output=True, text=True, timeout=10)
        return out.stdout.strip() or "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unknown"


def run(mode, dat_dir, out_dir, manifest_path, json_out):
    dat_path = os.path.join(dat_dir, "client_cell_1.dat")
    world_path = os.path.join(out_dir, "terrain_world.bin")
    control_path = os.path.join(out_dir, "terrain_control.bin")
    for p in (dat_path, world_path, control_path, manifest_path):
        if not os.path.exists(p):
            print(f"terrain-proof: missing required input: {p}", file=sys.stderr)
            return 2

    with open(manifest_path) as f:
        manifest = json.load(f)

    dat = DatFile(dat_path)
    world = WorldBlob(world_path)
    control = tm.ControlBlob(control_path)

    dat_fp = _dat_fingerprint(dat_path)
    results = []
    failures = 0
    for entry in manifest["areas"]:
        try:
            values, all_ok, _notes = derive_area(entry, dat, world, control)
        except Exception as e:  # noqa: BLE001 -- surface any derivation error as a hard failure
            print(f"[FAIL] {entry['name']}: {e}", file=sys.stderr)
            failures += 1
            results.append({"name": entry["name"], "status": "ERROR", "error": str(e)})
            continue

        if mode == "record":
            entry["source_dat_fingerprint"] = dat_fp
            entry["source_commit"] = _git_commit()
            entry["actw_version"] = world.version
            entry["actc_version"] = control.version
            entry["control_res"] = control.res
            entry["vertex_dim"] = world.vertex_dim
            entry["landblock_count"] = world.count
            entry["block_meters"] = tm.AC_LANDBLOCK_METERS
            entry["baseline"] = values
            results.append({"name": entry["name"], "status": "RECORDED"})
            print(f"[REC ] {entry['name']} 0x{values['landblock'][0]:02X}"
                  f"{values['landblock'][1]:02X}: {values['control']['kind']} kind, "
                  f"{values['geometry']['triangle_count']} tris", file=sys.stderr)
        else:
            base = entry.get("baseline")
            if base is None:
                print(f"[FAIL] {entry['name']}: no baseline (run --record)", file=sys.stderr)
                failures += 1
                results.append({"name": entry["name"], "status": "NO_BASELINE"})
                continue
            diffs = _diff(base, values)
            invariant_fail = []
            if not values["actw"]["export_matches_dat"]:
                invariant_fail.append("export_matches_dat=False")
            if not all(s["equal"] for s in values["seams"]):
                invariant_fail.append("seam_equal=False")
            if not values["placement"]["rebase_invariant"]:
                invariant_fail.append("rebase_invariant=False")
            g = values["control"].get("gutter_orientation_ok")
            if g is False:
                invariant_fail.append("gutter_orientation_ok=False")
            if diffs or invariant_fail:
                failures += 1
                for d in diffs:
                    print(f"[FAIL] {entry['name']}: {d}", file=sys.stderr)
                for d in invariant_fail:
                    print(f"[FAIL] {entry['name']}: invariant {d}", file=sys.stderr)
                results.append({"name": entry["name"], "status": "MISMATCH",
                                "diffs": diffs, "invariants": invariant_fail})
            else:
                print(f"[ OK ] {entry['name']} 0x{values['landblock'][0]:02X}"
                      f"{values['landblock'][1]:02X}: {values['geometry']['triangle_count']} tris, "
                      f"{values['control']['kind']} control, seams+rebase ok", file=sys.stderr)
                results.append({"name": entry["name"], "status": "OK"})

    if mode == "record":
        with open(manifest_path, "w", newline="\n") as f:   # LF on all platforms (avoid CRLF churn)
            json.dump(manifest, f, indent=2)
            f.write("\n")
        print(f"\nterrain-proof: recorded {len(manifest['areas'])} areas -> {manifest_path}",
              file=sys.stderr)

    report = {"mode": mode, "dat_fingerprint": dat_fp, "commit": _git_commit(),
              "actw_version": world.version, "actc_version": control.version,
              "areas": results, "failures": failures}
    if json_out:
        if json_out == "-":
            print(json.dumps(report, indent=2))
        else:
            with open(json_out, "w") as f:
                json.dump(report, f, indent=2)

    if mode == "check":
        print(f"\nterrain-proof: {len(results) - failures}/{len(results)} areas passed",
              file=sys.stderr)
    return 1 if failures else 0


def _diff(base, cur, prefix=""):
    """Compare only the frozen structural fields (hashes, counts, invariants), ignoring provenance
    tags and the raw `edges` echo. Returns a list of human diff strings."""
    diffs = []
    # Compare the stable structural keys explicitly (order-independent, deterministic).
    checks = [
        ("actw.record_sha256", base["actw"]["record_sha256"], cur["actw"]["record_sha256"]),
        ("actw.height_min", base["actw"]["height_min"], cur["actw"]["height_min"]),
        ("actw.height_max", base["actw"]["height_max"], cur["actw"]["height_max"]),
        ("actw.distinct_types", base["actw"]["distinct_types"], cur["actw"]["distinct_types"]),
        ("actw.road_vertices", base["actw"]["road_vertices"], cur["actw"]["road_vertices"]),
        ("actw.has_objects", base["actw"]["has_objects"], cur["actw"]["has_objects"]),
        ("control.bytes_per_texel", base["control"]["bytes_per_texel"], cur["control"]["bytes_per_texel"]),
        ("geometry.vertex_count", base["geometry"]["vertex_count"], cur["geometry"]["vertex_count"]),
        ("geometry.triangle_count", base["geometry"]["triangle_count"], cur["geometry"]["triangle_count"]),
        ("geometry.positions_sha256", base["geometry"]["positions_sha256"], cur["geometry"]["positions_sha256"]),
        ("geometry.uvs_sha256", base["geometry"]["uvs_sha256"], cur["geometry"]["uvs_sha256"]),
        ("geometry.normals_sha256", base["geometry"]["normals_sha256"], cur["geometry"]["normals_sha256"]),
        ("geometry.topology_sha256", base["geometry"]["topology_sha256"], cur["geometry"]["topology_sha256"]),
        ("geometry.split_bitmap_sha256", base["geometry"]["split_bitmap_sha256"], cur["geometry"]["split_bitmap_sha256"]),
        ("control.kind", base["control"]["kind"], cur["control"]["kind"]),
        ("control.res", base["control"]["res"], cur["control"]["res"]),
        ("control.uniform_island", base["control"].get("uniform_island"), cur["control"].get("uniform_island")),
    ]
    for key in ("idx_sha256", "wt_sha256", "padded_idx_sha256", "padded_wt_sha256",
                "padded_res", "idx_base_types", "fast_path", "uniform_bytes"):
        if key in base["control"] or key in cur["control"]:
            checks.append((f"control.{key}", base["control"].get(key), cur["control"].get(key)))
    if "uv_params" in base["control"] or "uv_params" in cur["control"]:
        checks.append(("control.uv_params", base["control"].get("uv_params"), cur["control"].get("uv_params")))
    checks.append(("placement.at_origin", base["placement"]["at_origin"], cur["placement"]["at_origin"]))

    def _norm(x):
        # Coerce tuples->lists etc. so a value re-derived as a tuple compares equal to its JSON-loaded
        # list baseline (json.dumps serialises both identically).
        return json.loads(json.dumps(x, sort_keys=True))

    for name, b, c in checks:
        if _norm(b) != _norm(c):
            diffs.append(f"{name}: baseline={b} current={c}")
    return diffs


def main(argv=None):
    ap = argparse.ArgumentParser(prog="terrain-proof", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--check", action="store_true", help="verify against the frozen baseline (default)")
    g.add_argument("--record", action="store_true",
                   help="RE-DERIVE and overwrite the baseline (explicit; never run in CI)")
    ap.add_argument("--dat", default=os.environ.get("AC_DAT_DIR", os.path.join(REPO, "dat")))
    ap.add_argument("--out", default=os.environ.get("AC_TERRAIN_OUT", os.path.join(REPO, "datpipe", "out")))
    ap.add_argument("--manifest", default=os.path.join(REPO, "tests", "terrain", "known_areas.json"))
    ap.add_argument("--json", default=None, help="write machine-readable report here ('-' for stdout)")
    args = ap.parse_args(argv)
    mode = "record" if args.record else "check"
    if mode == "record":
        print("terrain-proof: --record RE-DERIVES the baseline from source. Review the diff before commit.",
              file=sys.stderr)
    return run(mode, args.dat, args.out, args.manifest, args.json)


if __name__ == "__main__":
    sys.exit(main())
