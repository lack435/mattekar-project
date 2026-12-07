"""Portable (dep-free) tests for the visual-oracle comparison (exact diagnostic path).

The perceptual beauty path needs Pillow + a GPU-captured baseline, so it is exercised only on the
visual runner -- here we prove the deterministic-diagnostic byte comparison + the fail-closed handling
of missing references/baselines.
"""
import json
import os
import unittest

from _helpers import TmpCase, REPO

from tools.terrain_conformance import visual_compare as vc


def _png(path, data):
    with open(path, "wb") as f:
        f.write(data)


class VisualCompareTests(TmpCase):
    def test_exact_compare_detects_any_byte_change(self):
        a = os.path.join(self.tmp, "a.png")
        b = os.path.join(self.tmp, "b.png")
        _png(a, b"\x89PNG deterministic diagnostic bytes")
        _png(b, b"\x89PNG deterministic diagnostic bytes")
        self.assertTrue(vc.compare_exact(a, b))
        _png(b, b"\x89PNG deterministic diagnostic byteX")
        self.assertFalse(vc.compare_exact(a, b))

    def test_fail_closed_on_missing_reference(self):
        cap = os.path.join(self.tmp, "cap")
        ref = os.path.join(self.tmp, "ref")
        os.makedirs(cap)
        os.makedirs(ref)
        _png(os.path.join(cap, "v__height_wire.png"), b"diag")
        json.dump({"captures": [{"view": "v", "pass": "height_wire"}]},
                  open(os.path.join(cap, "capture_manifest.json"), "w"))
        config = {"compare": {"diagnostic_passes": ["height_wire"], "beauty_pass": "lit_beauty",
                              "beauty_threshold": 0.02}}
        ok, results = vc.compare_view_set(cap, config, baseline_dir=None, diagnostic_ref_dir=ref)
        self.assertFalse(ok)
        self.assertEqual(results[0]["status"], "MISSING_REFERENCE")
        _png(os.path.join(ref, "v__height_wire.png"), b"diag")
        ok, results = vc.compare_view_set(cap, config, baseline_dir=None, diagnostic_ref_dir=ref)
        self.assertTrue(ok)
        self.assertEqual(results[0]["status"], "OK")

    def test_detects_diagnostic_diff(self):
        cap = os.path.join(self.tmp, "cap")
        ref = os.path.join(self.tmp, "ref")
        os.makedirs(cap)
        os.makedirs(ref)
        _png(os.path.join(cap, "v__flat_control.png"), b"rendered-A")
        _png(os.path.join(ref, "v__flat_control.png"), b"rendered-B")
        json.dump({"captures": [{"view": "v", "pass": "flat_control"}]},
                  open(os.path.join(cap, "capture_manifest.json"), "w"))
        config = {"compare": {"diagnostic_passes": ["flat_control"], "beauty_pass": "lit_beauty",
                              "beauty_threshold": 0.02}}
        ok, results = vc.compare_view_set(cap, config, baseline_dir=None, diagnostic_ref_dir=ref)
        self.assertFalse(ok)
        self.assertEqual(results[0]["status"], "DIFF")

    def test_beauty_without_baseline_dir_fails_closed(self):
        cap = os.path.join(self.tmp, "cap")
        os.makedirs(cap)
        _png(os.path.join(cap, "v__lit_beauty.png"), b"beauty")
        json.dump({"captures": [{"view": "v", "pass": "lit_beauty"}]},
                  open(os.path.join(cap, "capture_manifest.json"), "w"))
        config = {"compare": {"diagnostic_passes": [], "beauty_pass": "lit_beauty",
                              "beauty_threshold": 0.02}}
        ok, results = vc.compare_view_set(cap, config, baseline_dir=None, diagnostic_ref_dir=cap)
        self.assertFalse(ok)
        self.assertEqual(results[0]["status"], "NO_BASELINE_DIR")

    def test_views_json_is_wellformed(self):
        # The fields ue/Tools/terrain_visual_capture.py reads for every view.
        with open(os.path.join(REPO, "tests", "terrain", "visual", "views.json")) as handle:
            cfg = json.load(handle)
        self.assertTrue(cfg["views"])
        for v in cfg["views"]:
            self.assertIn("camera", v)
            self.assertIn("passes", v)
            self.assertGreaterEqual(int(v["center_word"], 16), 0)


if __name__ == "__main__":
    unittest.main()
