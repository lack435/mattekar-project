"""Guards for ue/Tools/import_detail.py -- the shared per-family import detail report.

The report is the entire output of measurement runs that cost hours, so what
matters is that it is written incrementally (a killed run keeps its completed
phases), that a failing pass is recorded as failed rather than silently timed, and
that the v1 skeletal reports already on disk stay readable.
"""

import importlib.util
import json
import os
import pathlib
import sys
import tempfile
import unittest


REPO = pathlib.Path(__file__).resolve().parents[2]
UE_TOOLS = REPO / "ue" / "Tools"


def load_module():
    sys.path.insert(0, str(UE_TOOLS))
    try:
        spec = importlib.util.spec_from_file_location(
            "import_detail_test", UE_TOOLS / "import_detail.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    finally:
        sys.path.pop(0)


idet = load_module()


def _load(path):
    with open(path, encoding="ascii") as fh:
        return json.load(fh)


class DetailReportTests(unittest.TestCase):
    def test_top_level_shape(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            idet.DetailReport(p, family="setups", source="/src",
                              extra={"concurrent_save_batch": 8}).finish("ok")
            d = _load(p)
            self.assertEqual(d["schema"], "mattekar.import-detail.v2")
            self.assertEqual(d["family"], "setups")
            self.assertEqual(d["source"], "/src")
            self.assertEqual(d["concurrent_save_batch"], 8)
            self.assertEqual(d["status"], "ok")
            self.assertIn("memory_at_start", d)      # key present even if None off-Windows
            self.assertIn("finished_unix_seconds", d)
            self.assertIn("memory_at_finish", d)

    def test_chunk_phases_record_seconds_interval_and_memory(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="setups", source="/src")
            ch = r.begin_chunk(1, extra={"setup_ids": ["0x1"], "source_bytes": 42})
            with ch.phase("import"):
                pass
            with ch.phase("save"):
                pass
            r.finish("ok")
            chunk = _load(p)["chunks"][0]
            self.assertEqual(chunk["index"], 1)
            self.assertEqual(chunk["setup_ids"], ["0x1"])
            self.assertEqual(set(chunk["phase_seconds"]), {"import", "save"})
            self.assertEqual(len(chunk["phase_intervals_unix_seconds"]["import"]), 2)
            self.assertIn("memory_after_import", chunk)
            self.assertIn("memory_before", chunk)

    def test_record_phase_matches_the_context_manager_shape(self):
        """The imperative record_phase (for callers with their own timing) writes the
        same fields the `with phase()` form does."""
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="setups", source="/src")
            ch = r.begin_chunk(1)
            ch.record_phase("import", 100.0, 142.5)
            r.finish("ok")
            chunk = _load(p)["chunks"][0]
            self.assertEqual(chunk["phase_seconds"]["import"], 42.5)
            self.assertEqual(chunk["phase_intervals_unix_seconds"]["import"],
                             [100.0, 142.5])
            self.assertIn("memory_after_import", chunk)

    def test_written_incrementally_survives_a_kill_mid_run(self):
        """Before finish(), the report already holds the completed chunk+phase, so a
        run killed at that point loses nothing before the kill."""
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="envcells", source="/src")
            ch = r.begin_chunk(1)
            with ch.phase("import"):
                pass
            # No finish() -- simulate a kill here.
            d = _load(p)
            self.assertEqual(d["status"], "running")         # not yet finished
            self.assertEqual(len(d["chunks"]), 1)
            self.assertIn("import", d["chunks"][0]["phase_seconds"])

    def test_top_phase_records_on_the_report(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="setups", source="/src")
            with r.top_phase("hash_scan"):
                pass
            r.note("shared_preload_seconds", 0.5)
            r.finish("ok")
            d = _load(p)
            self.assertIn("hash_scan", d["phase_seconds"])
            self.assertIn("memory_after_hash_scan", d)
            self.assertEqual(d["shared_preload_seconds"], 0.5)

    def test_singleton_pass_records_ok_and_extra(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="singletons", source="/src")
            with r.pass_timer("terrain", extra={"landblocks": 100}) as sp:
                sp.note("verts", 375)
            r.finish("ok")
            pass_rec = _load(p)["singleton_passes"][0]
            self.assertEqual(pass_rec["name"], "terrain")
            self.assertEqual(pass_rec["status"], "ok")
            self.assertEqual(pass_rec["landblocks"], 100)
            self.assertEqual(pass_rec["verts"], 375)
            self.assertIn("seconds", pass_rec)
            self.assertIn("memory_after", pass_rec)

    def test_a_failing_pass_is_recorded_failed_and_reraises(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="singletons", source="/src")
            with self.assertRaises(RuntimeError):
                with r.pass_timer("weather"):
                    raise RuntimeError("boom")
            pass_rec = _load(p)["singleton_passes"][0]
            self.assertEqual(pass_rec["status"], "failed")  # not silently "ok"
            self.assertIn("seconds", pass_rec)

    def test_a_failing_phase_reraises_and_does_not_swallow(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="setups", source="/src")
            ch = r.begin_chunk(1)
            with self.assertRaises(ValueError):
                with ch.phase("import"):
                    raise ValueError("bad")
            # the phase still recorded its timing before the exception propagated
            self.assertIn("import", _load(p)["chunks"][0]["phase_seconds"])

    def test_a_write_failure_disables_the_report_and_never_raises(self):
        """Measurement must never break an import: the first write error disables the
        report and no method raises (the cold launcher enables it on every run)."""
        import unittest.mock as mock
        with tempfile.TemporaryDirectory() as tmp:
            r = idet.DetailReport(os.path.join(tmp, "d.json"), family="setups",
                                  source="/src")
            self.assertTrue(r.writable)
            with mock.patch.object(idet.manifest_io, "write_json_atomic",
                                   side_effect=OSError("disk full")):
                ch = r.begin_chunk(1)          # flush fails inside -- must not raise
                with ch.phase("import"):
                    pass
                ch.record_phase("save", 1.0, 2.0)
                with r.pass_timer("terrain"):
                    pass
                r.note("x", 1)
                r.finish("ok")             # must not raise despite every write failing
            self.assertFalse(r.writable)

    def test_path_none_disables_persistence_only(self):
        # The in-memory report still builds; only writing is disabled.
        r = idet.DetailReport(None, family="setups", source="/src")
        ch = r.begin_chunk(1)
        with ch.phase("import"):
            pass
        with r.pass_timer("terrain"):
            pass
        r.note("x", 1)
        self.assertIsNone(r.finish("ok"))          # path is None
        self.assertEqual(r.data["x"], 1)            # but the record was built
        self.assertEqual(len(r.data["chunks"]), 1)
        self.assertEqual(r.data["singleton_passes"][0]["name"], "terrain")

    def test_a_phase_timer_cannot_be_re_entered(self):
        with tempfile.TemporaryDirectory() as tmp:
            r = idet.DetailReport(os.path.join(tmp, "d.json"), family="setups",
                                  source="/src")
            timer = r.begin_chunk(1).phase("import")
            with timer:
                pass
            with self.assertRaises(RuntimeError):
                with timer:  # re-entry would overwrite the interval
                    pass

    def test_a_singleton_pass_cannot_be_re_entered(self):
        with tempfile.TemporaryDirectory() as tmp:
            r = idet.DetailReport(os.path.join(tmp, "d.json"), family="singletons",
                                  source="/src")
            sp = r.pass_timer("terrain")
            with sp:
                pass
            with self.assertRaises(RuntimeError):
                with sp:  # re-entry would append the same record twice
                    pass

    def test_a_constructed_but_unentered_pass_records_nothing(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            r = idet.DetailReport(p, family="singletons", source="/src")
            r.pass_timer("never_run")  # constructed, never entered
            r.finish("ok")
            self.assertEqual(_load(p)["singleton_passes"], [])


class ReadDetailTests(unittest.TestCase):
    def test_reads_v2_and_fills_required_lists(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "d.json")
            idet.DetailReport(p, family="gfxobjs", source="/src").finish("ok")
            r = idet.read_detail(p)
            self.assertEqual(r["family"], "gfxobjs")
            self.assertIn("singleton_passes", r)
            self.assertIn("chunks", r)

    def test_normalizes_v1_skeletal_to_a_complete_v2_shape(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "v1.json")
            # A v1 report with a WRONG family must be forced to skeletal, and the
            # v2-required lists must be present for a generic consumer.
            with open(p, "w", encoding="ascii") as fh:
                json.dump({"schema": "mattekar.skeletal-import-detail.v1",
                           "family": "bogus", "chunks": []}, fh)
            r = idet.read_detail(p)
            self.assertEqual(r["schema"], "mattekar.import-detail.v2")
            self.assertEqual(r["family"], "skeletal")               # forced, not kept
            self.assertEqual(r["schema_original"], "mattekar.skeletal-import-detail.v1")
            self.assertEqual(r["singleton_passes"], [])             # required list added
            self.assertIn("chunks", r)

    def test_unsupported_schema_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = os.path.join(tmp, "weird.json")
            with open(p, "w", encoding="ascii") as fh:
                json.dump({"schema": "something.else.v9", "chunks": []}, fh)
            with self.assertRaises(idet.manifest_io.ManifestReadError):
                idet.read_detail(p)

    def test_malformed_required_fields_are_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            cases = [
                {"schema": idet.SCHEMA, "family": "setups", "chunks": None},
                {"schema": idet.SCHEMA, "family": "setups", "singleton_passes": {}},
                {"schema": idet.SCHEMA, "chunks": []},               # no family
                {"schema": idet.SCHEMA, "family": "", "chunks": []},  # empty family
            ]
            for i, payload in enumerate(cases):
                p = os.path.join(tmp, f"m{i}.json")
                with open(p, "w", encoding="ascii") as fh:
                    json.dump(payload, fh)
                with self.assertRaises(idet.manifest_io.ManifestReadError):
                    idet.read_detail(p)

    def test_absent_is_none_but_corrupt_raises(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIsNone(idet.read_detail(os.path.join(tmp, "missing.json")))
            bad = os.path.join(tmp, "bad.json")
            with open(bad, "w", encoding="ascii") as fh:
                fh.write("{not json")
            with self.assertRaises(idet.manifest_io.ManifestReadError):
                idet.read_detail(bad)


if __name__ == "__main__":
    unittest.main()
