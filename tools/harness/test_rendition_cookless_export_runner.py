"""Cookless content pack export runner: parallel steps, declared inputs and ordering, missing and
changed steps, and failure handling (split out of test_rendition_cookless_install_v1)."""

import contextlib
import io
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock


class CooklessExportRunnerTests(unittest.TestCase):
    def test_export_runner_parallelizes_independent_steps_with_a_bound(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache.json"
            steps = [
                pack.ExportStep(f"step-{index}", ("fake-export",),
                                (root / f"out-{index}.bin",))
                for index in range(3)
            ]
            output_by_label = {step.label: step.outputs[0] for step in steps}
            first_pair_started = threading.Event()
            release_first_pair = threading.Event()
            lock = threading.Lock()
            active = 0
            peak = 0
            starts = 0

            def run(label, command, timings):
                nonlocal active, peak, starts
                with lock:
                    active += 1
                    starts += 1
                    peak = max(peak, active)
                    if starts == 2:
                        first_pair_started.set()
                if starts <= 2:
                    self.assertTrue(first_pair_started.wait(2), "independent steps did not overlap")
                    self.assertTrue(release_first_pair.wait(2), "test did not release workers")
                output_by_label[label].write_bytes(label.encode("ascii"))
                with lock:
                    active -= 1
                timings.append((label, 0.01, 0))
                return True

            def release():
                self.assertTrue(first_pair_started.wait(2), "runner never filled its worker bound")
                release_first_pair.set()

            releaser = threading.Thread(target=release)
            releaser.start()
            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, cache, "dat-v1", "datpipe-v1", [], max_workers=2))
            releaser.join(2)
            self.assertFalse(releaser.is_alive())
            self.assertEqual(peak, 2)
            self.assertTrue(all(step.outputs[0].is_file() for step in steps))

    def test_export_runner_waits_for_declared_generated_inputs(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            generated = root / "generated.bin"
            consumed = root / "consumed.bin"
            independent = root / "independent.bin"
            steps = [
                pack.ExportStep("consumer", ("consume",), (consumed,), inputs=(generated,)),
                pack.ExportStep("independent", ("independent",), (independent,)),
                pack.ExportStep("producer", ("produce",), (generated,)),
            ]
            order = []
            lock = threading.Lock()

            def run(label, command, timings):
                with lock:
                    order.append(label)
                if label == "producer":
                    generated.write_bytes(b"source")
                elif label == "consumer":
                    self.assertEqual(generated.read_bytes(), b"source")
                    consumed.write_bytes(b"derived")
                else:
                    independent.write_bytes(b"independent")
                return True

            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=3))
            self.assertLess(order.index("producer"), order.index("consumer"))
            self.assertEqual(consumed.read_bytes(), b"derived")

    def test_missing_loose_files_export_only_their_steps(self):
        # Issue #5696: a pull that adds a corpus to the contract must not need a full re-export.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            (loose / "present.bin").write_bytes(b"old")
            generated = root / "generated.bin"
            steps = [
                pack.ExportStep("present", ("present",), (loose / "present.bin",)),
                pack.ExportStep("added", ("added",), (loose / "added.bin",), inputs=(generated,)),
                pack.ExportStep("producer", ("produce",), (generated,)),
                pack.ExportStep("unrelated", ("unrelated",), (root / "unrelated.bin",)),
            ]
            ran = []

            def run(label, command, timings):
                ran.append(label)
                outputs = {"added": loose / "added.bin", "producer": generated}
                if label in outputs:
                    outputs[label].write_bytes(label.encode())
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose), \
                    mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"), \
                    mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"), \
                    mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"), \
                    mock.patch.object(pack, "cookless_export_steps", return_value=steps), \
                    mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES",
                                      ("present.bin", "added.bin", "unexported.bin")), \
                    mock.patch.object(pack, "_run", side_effect=run):
                still_missing = missing_exports.export_missing_loose_files(dat, [])
                self.assertEqual(still_missing, ["unexported.bin"])
                self.assertEqual(sorted(label for label in ran if label != "build datpipe"),
                                 ["added", "producer"])
                self.assertEqual((loose / "present.bin").read_bytes(), b"old")
                ran.clear()
                (loose / "unexported.bin").write_bytes(b"x")
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(ran, [])  # a complete root exports nothing

    def test_changed_export_steps_reexport_with_their_consumers(self):
        # Issue #5568: a step that now writes different bytes (a bumped version) must reach a developer's
        # loose root at the next launch, with the steps that read its output, and nothing else.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            for name in ("changed.bin", "reader.bin", "unrelated.bin"):
                (loose / name).write_bytes(b"old")
            changed = pack.ExportStep("changed", ("changed",), (loose / "changed.bin",), version=2)
            reader = pack.ExportStep("reader", ("reader",), (loose / "reader.bin",), inputs=(loose / "changed.bin",))
            unrelated = pack.ExportStep("unrelated", ("unrelated",), (loose / "unrelated.bin",))
            steps = [changed, reader, unrelated]
            # A cache written before versions existed records none: that reads as version 1.
            self.assertEqual([step.label for step in missing_exports.stale_steps(
                steps, {label: {"fingerprint": "x"} for label in ("changed", "reader", "unrelated")})],
                ["changed", "reader"])
            self.assertEqual(missing_exports.stale_steps(steps, {"changed": {"version": 2}}), [])
            ran = []

            def run(label, command, timings):
                ran.append(label)
                if label in ("changed", "reader", "unrelated"):
                    (loose / f"{label}.bin").write_bytes(b"new")
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose),                     mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"),                     mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"),                     mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"),                     mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"),                     mock.patch.object(pack, "cookless_export_steps", return_value=steps),                     mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES",
                                      ("changed.bin", "reader.bin", "unrelated.bin")),                     mock.patch.object(pack, "_run", side_effect=run):
                self.assertEqual(missing_exports.stale_export_labels(dat), ["changed", "reader"])
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(sorted(label for label in ran if label != "build datpipe"), ["changed", "reader"])
                self.assertEqual((loose / "unrelated.bin").read_bytes(), b"old")
                self.assertEqual(missing_exports.stale_export_labels(dat), [])
                ran.clear()
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual(ran, [])  # an up-to-date root exports nothing
            # Without the complete DATs nothing is reported stale: a launch could not re-export it.
            empty = root / "empty-dat"
            empty.mkdir()
            with mock.patch.object(pack, "cookless_export_steps", return_value=steps):
                self.assertEqual(missing_exports.stale_export_labels(empty), [])

    def test_a_failed_consumer_keeps_its_stale_producer_stale(self):
        # A changed producer that succeeds must not hide the consumer that then fails from the next launch.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            for name in ("changed.bin", "reader.bin"):
                (loose / name).write_bytes(b"old")
            steps = [pack.ExportStep("changed", ("changed",), (loose / "changed.bin",), version=2),
                     pack.ExportStep("reader", ("reader",), (loose / "reader.bin",), inputs=(loose / "changed.bin",))]

            def run(label, command, timings):
                (loose / f"{label}.bin").write_bytes(b"new")
                return label != "reader"

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose),                     mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"),                     mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"),                     mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"),                     mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"),                     mock.patch.object(pack, "cookless_export_steps", return_value=steps),                     mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ("changed.bin", "reader.bin")),                     mock.patch.object(pack, "_run", side_effect=run):
                self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
                self.assertEqual(missing_exports.stale_export_labels(dat), ["changed", "reader"])
                # A cache that cannot be rewritten keeps the retry by removing the closure's outputs.
                with mock.patch.object(pack, "_evict_cache_entry", return_value=False):
                    self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
                self.assertFalse((loose / "changed.bin").exists())
                self.assertFalse((loose / "reader.bin").exists())

    def test_a_failed_missing_export_removes_its_partial_file(self):
        # A step that writes its output and then fails must not leave a file the Local-set preflight
        # would accept, and the next launch must retry it.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            steps = [pack.ExportStep("added", ("added",), (loose / "added.bin",))]

            def run(label, command, timings):
                if label == "added":
                    (loose / "added.bin").write_bytes(b"partial")
                    return False
                return True

            with mock.patch.object(pack, "CONTENT_ACASSETS", loose), \
                    mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"), \
                    mock.patch.object(pack, "EXPORT_CACHE_PATH", root / "cache.json"), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"), \
                    mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"), \
                    mock.patch.object(pack, "cookless_export_steps", return_value=steps), \
                    mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES", ("added.bin",)), \
                    mock.patch.object(pack, "_run", side_effect=run):
                self.assertIsNone(missing_exports.export_missing_loose_files(dat, []))
            self.assertFalse((loose / "added.bin").exists())

    def test_export_runner_honors_ordering_only_after_edges(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "first.bin"
            second = root / "second.bin"
            first_running = threading.Event()
            release_first = threading.Event()
            second_started = threading.Event()
            overlapped = []
            steps = [
                pack.ExportStep("first", ("first",), (first,)),
                pack.ExportStep("second", ("second",), (second,), after=("first",)),
            ]

            def run(label, command, timings):
                if label == "first":
                    first_running.set()
                    self.assertTrue(release_first.wait(2))
                    first.write_bytes(b"first")
                    first_running.clear()
                else:
                    second_started.set()
                    overlapped.append(first_running.is_set())
                    second.write_bytes(b"second")
                return True

            def release():
                self.assertTrue(first_running.wait(2))
                second_started.wait(0.1)
                release_first.set()

            releaser = threading.Thread(target=release)
            releaser.start()
            with mock.patch.object(pack, "_run", side_effect=run):
                self.assertTrue(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
            releaser.join(2)
            self.assertEqual(overlapped, [False])

    def test_export_runner_rejects_dependency_cycles_before_execution(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "first.bin"
            second = root / "second.bin"
            steps = [
                pack.ExportStep("first", ("first",), (first,), inputs=(second,)),
                pack.ExportStep("second", ("second",), (second,), inputs=(first,)),
            ]
            with mock.patch.object(pack, "_run") as run:
                self.assertFalse(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
                run.assert_not_called()

    def test_export_runner_does_not_start_dependents_after_a_failure(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            generated = root / "generated.bin"
            dependent = root / "dependent.bin"
            steps = [
                pack.ExportStep("producer", ("produce",), (generated,)),
                pack.ExportStep("dependent", ("consume",), (dependent,), inputs=(generated,)),
            ]

            def run(label, command, timings):
                self.assertEqual(label, "producer")
                raise FileNotFoundError("exporter missing")

            output = io.StringIO()
            with mock.patch.object(pack, "_run", side_effect=run) as invoked, contextlib.redirect_stdout(output):
                self.assertFalse(pack._run_cached_export_steps(
                    steps, root / "cache.json", "dat-v1", "datpipe-v1", [], max_workers=2))
                invoked.assert_called_once()
            self.assertIn("producer: preparing or running the step: FileNotFoundError: exporter missing",
                          output.getvalue().splitlines()[-1])
            self.assertFalse(dependent.exists())

    def test_export_runner_drains_and_caches_inflight_survivors_after_failure(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "cache.json"
            steps = [
                pack.ExportStep(label, (label,), (root / f"{label}.bin",))
                for label in ("survivor-a", "failure", "survivor-b")
            ]
            rendezvous = threading.Barrier(3)

            def run(label, command, timings):
                rendezvous.wait(2)
                if label == "failure":
                    timings.append((label, 0.01, 7))
                    return False
                (root / f"{label}.bin").write_bytes(label.encode("ascii"))
                print(f"{label} finished")
                return True

            output = io.StringIO()
            with mock.patch.object(pack, "_run", side_effect=run), contextlib.redirect_stdout(output):
                self.assertFalse(pack._run_cached_export_steps(
                    steps, cache, "dat-v1", "datpipe-v1", [], max_workers=3))
            self.assertEqual(output.getvalue().splitlines()[-1], "[cookless] export step failed: failure: exit code 7")
            entries = pack._load_export_cache(cache)
            self.assertEqual(set(entries), {"survivor-a", "survivor-b"})
            self.assertNotIn("failure", entries)

    def test_export_runner_rejects_an_unknown_after_step(self):
        from tools.rendition import cookless_content_pack_v1 as pack
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            step = pack.ExportStep(
                "consumer", ("consumer",), (root / "consumer.bin",), after=("missing",))
            with mock.patch.object(pack, "_run") as run:
                self.assertFalse(pack._run_cached_export_steps(
                    [step], root / "cache.json", "dat-v1", "datpipe-v1", []))
                run.assert_not_called()

    def test_stale_steps_detects_changed_pure_python_producer_and_legacy_cache(self):
        # Issue #9878: a pull that changes a pure-Python producer (biome recipe/species) must
        # mark that step stale on launch even without an ExportStep.version bump, both for caches
        # with the producer field and for pre-existing caches that only recorded fingerprint.
        from tools.rendition import cookless_content_pack_v1 as pack
        from tools.rendition import cookless_missing_exports_v1 as missing_exports
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            loose = root / "AcAssets"
            loose.mkdir()
            dat = root / "dat"
            dat.mkdir()
            for name in pack.REQUIRED_DATS:
                (dat / name).write_bytes(b"dat")
            recipe = root / "recipe.json"
            recipe.write_text('{"revision": 1}\n', encoding="utf-8")
            water_data = root / "water.json"
            water_data.write_text('{"revision": 1}\n', encoding="utf-8")
            for name in ("water.bin", "biome.bin", "unrelated.bin"):
                (loose / name).write_bytes(b"v1")

            water_step = pack.ExportStep(
                "water", ("python", "water.py"), (loose / "water.bin",),
                producer_inputs=(water_data,), uses_datpipe=False)
            biome_step = pack.ExportStep(
                "biome", ("python", "biome.py"), (loose / "biome.bin",),
                inputs=(loose / "water.bin",), producer_inputs=(recipe,), uses_datpipe=False)
            unrelated_step = pack.ExportStep(
                "unrelated", ("datpipe", "unrelated"), (loose / "unrelated.bin",))
            steps = [water_step, biome_step, unrelated_step]
            cache_path = root / "cache.json"

            ran = []

            def run(label, command, timings):
                ran.append(label)
                if label in ("water", "biome", "unrelated"):
                    (loose / f"{label}.bin").write_bytes(recipe.read_bytes())
                return True

            with mock.patch.object(pack, "REPO", root), \
                    mock.patch.object(pack, "CONTENT_ACASSETS", loose), \
                    mock.patch.object(pack, "EXPORT_SOURCE_DIR", root / "source"), \
                    mock.patch.object(pack, "EXPORT_CACHE_PATH", cache_path), \
                    mock.patch.object(pack, "DATPIPE_PUBLISHED", root / "datpipe.exe"), \
                    mock.patch.object(pack, "_datpipe_binary_fingerprint", return_value="datpipe-v1"), \
                    mock.patch.object(pack, "cookless_export_steps", return_value=steps), \
                    mock.patch.object(pack.production, "RUNTIME_LOOSE_FILES",
                                      ("water.bin", "biome.bin", "unrelated.bin")), \
                    mock.patch.object(pack, "_run", side_effect=run):
                # Seed a legacy (pre-producer) cache matching revision 1 for both water and biome.
                dat_fp = pack._dat_content_fingerprint(dat)
                pack._write_export_cache(cache_path, {
                    step.label: {
                        "fingerprint": pack._step_fingerprint(step, dat_fp, "datpipe-v1"),
                        "outputs": pack._output_stats(step.outputs),
                        "version": step.version,
                    }
                    for step in steps
                })
                self.assertEqual(missing_exports.stale_export_labels(dat), [])

                # Recipe changes to revision 2: only biome is stale (water stays cached).
                recipe.write_text('{"revision": 2}\n', encoding="utf-8")
                self.assertEqual(missing_exports.stale_export_labels(dat), ["biome"])
                self.assertEqual(missing_exports.export_missing_loose_files(dat, []), [])
                self.assertEqual([label for label in ran if label != "build datpipe"], ["biome"])
                self.assertEqual(missing_exports.stale_export_labels(dat), [])

                # The updated cache now carries producer, so stale_steps detects a further recipe
                # change even without DATs (e.g. custom-DAT slot checks).
                entries = pack._load_export_cache(cache_path)
                self.assertIn("producer", entries["biome"])
                recipe.write_text('{"revision": 3}\n', encoding="utf-8")
                self.assertEqual([step.label for step in missing_exports.stale_steps(steps, entries)],
                                 ["biome"])

                # Changing water's producer flags both water and its downstream consumer biome.
                water_data.write_text('{"revision": 2}\n', encoding="utf-8")
                self.assertEqual(missing_exports.stale_export_labels(dat), ["water", "biome"])


if __name__ == "__main__":
    unittest.main()
