"""Visual-oracle comparison (conformance STAGE T5) -- portable, editor-free.

Diagnostic passes (height/wire, flat control) are DETERMINISTIC renders, so they compare EXACTLY via
SHA-256 of the PNG bytes. The lit beauty pass compares against a private, env-supplied baseline within
a perceptual threshold (mean absolute per-channel difference), which needs Pillow -- only installed on
the visual runner. This module keeps the pass/fail logic out of the editor so it can be unit-tested.

Retail-derived beauty baselines are NOT committed: the beauty baseline directory comes from the
AC_TERRAIN_VIS_BASELINE env var on a private/self-hosted runner (see tests/terrain/README.md).
"""
import hashlib
import json
import os


def file_sha256(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(chunk), b""):
            h.update(b)
    return h.hexdigest()


def compare_exact(candidate_png, baseline_png):
    """True iff the two files are byte-identical (deterministic diagnostic renders)."""
    return file_sha256(candidate_png) == file_sha256(baseline_png)


def mean_abs_diff(candidate_png, baseline_png):
    """Mean absolute per-channel pixel difference in [0,1] (0 = identical). Needs Pillow."""
    try:
        from PIL import Image
    except ImportError as e:
        raise RuntimeError("perceptual beauty compare needs Pillow (pip install pillow) on the "
                           "visual runner") from e
    a = Image.open(candidate_png).convert("RGB")
    b = Image.open(baseline_png).convert("RGB")
    if a.size != b.size:
        return 1.0
    da, db = a.tobytes(), b.tobytes()
    if len(da) != len(db):
        return 1.0
    total = sum(abs(x - y) for x, y in zip(da, db))
    return total / (len(da) * 255.0)


def compare_view_set(capture_dir, config, baseline_dir, diagnostic_ref_dir):
    """Compare a captured view set against references. Returns (ok, results).

      * diagnostic passes vs `diagnostic_ref_dir` (committed, non-retail) -- exact byte match;
      * the beauty pass vs `baseline_dir` (private/env) -- perceptual, threshold from config.

    A missing REQUIRED reference/baseline is a FAILURE (fail closed), never a silent pass.
    """
    comp = config["compare"]
    diag_passes = set(comp["diagnostic_passes"])
    beauty_pass = comp["beauty_pass"]
    threshold = comp["beauty_threshold"]
    manifest = json.load(open(os.path.join(capture_dir, "capture_manifest.json")))
    results = []
    ok = True
    for cap in manifest["captures"]:
        name = f"{cap['view']}__{cap['pass']}.png"
        cand = os.path.join(capture_dir, name)
        if not os.path.exists(cand):
            results.append({"pass": name, "status": "MISSING_CAPTURE"}); ok = False; continue
        if cap["pass"] in diag_passes:
            ref = os.path.join(diagnostic_ref_dir, name)
            if not os.path.exists(ref):
                results.append({"pass": name, "status": "MISSING_REFERENCE"}); ok = False; continue
            same = compare_exact(cand, ref)
            results.append({"pass": name, "status": "OK" if same else "DIFF", "mode": "exact"})
            ok = ok and same
        elif cap["pass"] == beauty_pass:
            if not baseline_dir:
                results.append({"pass": name, "status": "NO_BASELINE_DIR"}); ok = False; continue
            ref = os.path.join(baseline_dir, name)
            if not os.path.exists(ref):
                results.append({"pass": name, "status": "MISSING_BASELINE"}); ok = False; continue
            d = mean_abs_diff(cand, ref)
            passed = d <= threshold
            results.append({"pass": name, "status": "OK" if passed else "DIFF",
                            "mode": "perceptual", "mean_abs_diff": d, "threshold": threshold})
            ok = ok and passed
    return ok, results
