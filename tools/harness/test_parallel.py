from concurrent.futures import ProcessPoolExecutor
from concurrent.futures.process import BrokenProcessPool
import contextlib
import io
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import textwrap
import time
from types import SimpleNamespace
import unittest

from tools.harness import parallel

PROBE = "parallel_runner_probe"


class ParallelRunnerTests(unittest.TestCase):
    def run_probe(self, top, pattern, jobs=2):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = parallel.main(["-s", str(Path(top) / PROBE), "-t", top, "-p", pattern, "-j", str(jobs)])
        return code, output.getvalue()

    def write_probe(self, top, files):
        self.addCleanup(self.forget_probe, top)
        package = Path(top) / PROBE
        package.mkdir()
        (package / "__init__.py").write_text("", encoding="ascii")
        for name, source in files.items():
            (package / name).write_text(textwrap.dedent(source), encoding="ascii")

    def test_the_default_worker_count_fits_the_free_memory(self):
        # A 16-core CI VM ran out of memory once the slow Base jobs stopped spacing out the big
        # payload checks (#4160): workers are capped by free memory, never below one.
        budget = parallel._WORKER_MEMORY_BYTES
        self.assertEqual(parallel._default_jobs(16, None), 16)
        self.assertEqual(parallel._default_jobs(16, 64 * budget), 16)
        self.assertEqual(parallel._default_jobs(16, 6 * budget + budget // 2), 6)
        self.assertEqual(parallel._default_jobs(16, budget // 4), 1)
        available = parallel.available_memory()
        self.assertTrue(available is None or available > 0)

    def forget_probe(self, top):
        # Discovery imported the probe and put its root on sys.path in this process.
        for name in [name for name in sys.modules if name.startswith(PROBE)]:
            del sys.modules[name]
        if top in sys.path:
            sys.path.remove(top)

    def test_the_verdict_matches_serial_unittest_and_fixtures_stay_in_one_job(self):
        with tempfile.TemporaryDirectory() as top:
            self.addCleanup(self.forget_probe, top)
            package = Path(top) / PROBE
            package.mkdir()
            (package / "__init__.py").write_text("", encoding="ascii")
            (package / "test_pass.py").write_text(textwrap.dedent("""
                import unittest
                class Shared(unittest.TestCase):
                    @classmethod
                    def setUpClass(cls):
                        cls.ready = True
                    def test_one(self):
                        self.assertTrue(self.ready)
                    def test_two(self):
                        self.assertTrue(self.ready)
                class Plain(unittest.TestCase):
                    def test_passes(self):
                        pass
            """), encoding="ascii")
            (package / "test_module.py").write_text(textwrap.dedent("""
                import unittest
                SETUPS = []
                def setUpModule():
                    SETUPS.append(1)
                class First(unittest.TestCase):
                    def test_setup_ran_once(self):
                        self.assertEqual(1, len(SETUPS))
                class Second(unittest.TestCase):
                    def test_setup_ran_once(self):
                        self.assertEqual(1, len(SETUPS))
            """), encoding="ascii")
            (package / "test_fail.py").write_text(textwrap.dedent("""
                import unittest
                class Broken(unittest.TestCase):
                    def test_fails(self):
                        self.assertEqual(1, 2)
            """), encoding="ascii")

            # The duration cache only orders jobs: an unreadable one must not stop a run,
            # and the run leaves this run's durations behind for the next.
            cache = parallel._durations_path(top)
            cache.parent.mkdir(parents=True)
            cache.write_text("{not json", encoding="ascii")
            code, output = self.run_probe(top, "test_[pm]*.py")
            self.assertEqual(0, code, output)
            cache.write_text(f'{{"{PROBE}.test_pass.Shared": null, "x": "slow", "y": NaN}}',
                             encoding="ascii")
            code, output = self.run_probe(top, "test_[pm]*.py")
            self.assertEqual(0, code, output)
            self.assertIn("Ran 5 tests", output)
            # Shared is one job, Plain's test another, and the module with a module fixture
            # a third, so its fixture brackets both of its classes once, as in a serial run.
            self.assertIn("as 3 jobs", output)
            self.assertIn(f"{PROBE}.test_pass.Shared", parallel._load_durations(cache))

            code, output = self.run_probe(top, "test_*.py")
            self.assertEqual(1, code, output)
            self.assertIn(f"FAIL: {PROBE}.test_fail.Broken.test_fails", output)
            self.assertIn("AssertionError: 1 != 2", output)

    def test_excluded_modules_do_not_run_but_an_unimportable_one_still_fails(self):
        with tempfile.TemporaryDirectory() as top:
            self.write_probe(top, {
                "test_kept.py": ("import unittest\nclass K(unittest.TestCase):\n    def test_k(self): pass\n"
                                 "    @unittest.skip('absent')\n    def test_skipped(self): pass\n"),
                "test_gone.py": "import unittest\nclass G(unittest.TestCase):\n    def test_g(self): 1 / 0\n",
                "test_broken.py": "import no_such_module_anywhere\n",
            })
            excluded = Path(top) / "excluded.txt"
            excluded.write_text(f"{PROBE}.test_gone\n{PROBE}.test_broken\n", encoding="ascii")
            skipped = Path(top) / "skipped.txt"
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                code = parallel.main(["-s", str(Path(top) / PROBE), "-t", top, "-p", "test_*.py",
                                      "-j", "1", "--exclude-modules", str(excluded),
                                      "--skipped-out", str(skipped)])
            self.assertEqual(skipped.read_text(encoding="utf-8"), f"{PROBE}.test_kept.K.test_skipped\n")
            # test_gone's failure is excluded; an import failure has no module to match, so the
            # broken module still fails the run rather than vanishing from it.
            self.assertEqual(1, code, output.getvalue())
            self.assertNotIn("test_gone", output.getvalue())
            self.assertIn("test_broken", output.getvalue())
            self.assertIn("left 1 tests in 2 excluded modules", output.getvalue())

    def test_a_sparse_checkout_names_its_absent_inputs_before_running(self):
        # A sparse worktree once ran 3616 tests to 180 errors on payloads it lacked, with
        # nothing saying the checkout, not the branch, was the cause (#4191).
        with tempfile.TemporaryDirectory() as top:
            self.write_probe(top, {"test_pass.py": """
                import unittest
                class Passes(unittest.TestCase):
                    def test_passes(self):
                        pass
            """})
            payload = Path(top) / "payload" / "art" / "rock"
            payload.mkdir(parents=True)
            (payload / "rock.mesh.json").write_text("{}", encoding="ascii")

            def git(*args):
                subprocess.run(["git", "-C", top, *args], check=True, capture_output=True)

            git("init", "-q")
            git("add", "-A")
            git("sparse-checkout", "set", PROBE)
            self.assertFalse(payload.exists())

            def run(*extra):
                output, errors = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                    code = parallel.main(["-s", str(Path(top) / PROBE), "-t", top, "-p", "test_*.py",
                                          "-j", "1", *extra])
                return code, output.getvalue(), errors.getvalue()

            code, output, errors = run()
            self.assertEqual(2, code, output + errors)
            self.assertNotIn("Ran ", output)
            self.assertIn("lacks 1 tracked file(s)", errors)
            self.assertIn("payload/art/rock/  (1)", errors)
            self.assertIn("sparse-checkout disable", errors)

            # Allowed, it runs; the verdict is still the tests', with the cause noted.
            code, output, errors = run("--allow-absent-inputs")
            self.assertEqual(0, code, output + errors)
            self.assertIn("note: 1 tracked input(s) are absent", output)
            self.assertIn("Ran 1 test", output)

            git("sparse-checkout", "disable")
            code, output, errors = run()
            self.assertEqual(0, code, output + errors)
            self.assertEqual("", errors)
            self.assertNotIn("note:", output)

    def test_a_worker_killed_by_a_job_names_that_job_and_keeps_earlier_results(self):
        with tempfile.TemporaryDirectory() as top:
            self.write_probe(top, {
                "test_a.py": """
                    import unittest
                    class Fails(unittest.TestCase):
                        def test_fails(self):
                            self.assertEqual(1, 2)
                """,
                "test_b.py": """
                    import os, unittest
                    class Dies(unittest.TestCase):
                        def test_dies(self):
                            os._exit(3)
                """,
                "test_c.py": """
                    import unittest
                    class NeverRuns(unittest.TestCase):
                        def test_passes(self):
                            pass
                """,
            })
            # One worker runs the jobs in discovery order, so the death is deterministic.
            code, output = self.run_probe(top, "test_*.py", jobs=1)
            self.assertEqual(1, code, output)
            self.assertIn(f"FAIL: {PROBE}.test_a.Fails.test_fails", output)
            self.assertIn(f"died with exit code 3 while running {PROBE}.test_b.Dies.test_dies", output)
            self.assertIn("2 of 3 jobs did not finish", output)
            self.assertIn("failures=1", output)
            self.assertIn("dead workers=1", output)
            self.assertIn("unfinished jobs=2", output)
            # The job that finished still schedules the next run.
            self.assertEqual({f"{PROBE}.test_a.Fails.test_fails"},
                             set(parallel._load_durations(parallel._durations_path(top))))

    def test_exit_codes_and_journals_decide_which_workers_died(self):
        terminated = -signal.SIGTERM
        idle, running = "end job\n", "start job\n"
        cases = [
            ("a healthy run", False, [(0, idle), (0, idle)], []),
            ("a worker with no job", False, [(0, None)], []),
            ("the cause of a break, not its survivors", True, [(3, running), (terminated, running)], [1]),
            ("a clean exit in mid-job", True, [(0, running), (terminated, running)], [1]),
            # Nothing else explains a break, and a passing run must not hide it.
            ("only terminated workers", True, [(terminated, idle), (terminated, running)], [1, 2]),
            ("a clean exit that broke the pool after the last job", True, [(0, idle)], [1]),
            ("a clean exit that broke the pool, not its survivor", True, [(terminated, idle), (0, idle)], [2]),
        ]
        for label, broke, workers, expected in cases:
            with self.subTest(label), tempfile.TemporaryDirectory() as journal:
                for pid, (_, text) in enumerate(workers, start=1):
                    if text:
                        (Path(journal) / str(pid)).write_text(text, encoding="ascii")
                processes = [SimpleNamespace(name=f"W{pid}", pid=pid, exitcode=code)
                             for pid, (code, _) in enumerate(workers, start=1)]
                reports = parallel._dead_workers(processes, journal, broke)
                self.assertEqual([f"Worker W{pid} " for pid in expected],
                                 [report[:len(f"Worker W{pid} ")] for pid, report in zip(expected, reports)])
                self.assertEqual(len(expected), len(reports))

    def test_a_shut_down_pool_says_whether_it_broke(self):
        with ProcessPoolExecutor(max_workers=1) as healthy:
            self.assertEqual(4, healthy.submit(int, "4").result())
        self.assertFalse(parallel._pool_broke(healthy))
        with ProcessPoolExecutor(max_workers=1) as broken:
            with self.assertRaises(BrokenProcessPool):
                broken.submit(os._exit, 0).result()
        self.assertTrue(parallel._pool_broke(broken))

    def test_a_worker_broken_by_a_finished_job_names_that_job(self):
        # The shape of a damaged queue handle: the job finishes and reports its result,
        # then the worker dies as it asks for its next job, so no job is running.
        with tempfile.TemporaryDirectory() as top:
            self.write_probe(top, {
                "test_a.py": """
                    import os, sys, unittest
                    class BreaksItsWorker(unittest.TestCase):
                        def test_breaks(self):
                            frame = sys._getframe()
                            while "call_queue" not in frame.f_locals:
                                frame = frame.f_back
                            frame.f_locals["call_queue"]._reader.close()
                            os.dup2(os.open(os.devnull, os.O_WRONLY), 2)  # the worker's traceback
                """,
                "test_b.py": """
                    import unittest
                    class NeverRuns(unittest.TestCase):
                        def test_passes(self):
                            pass
                """,
            })
            code, output = self.run_probe(top, "test_*.py", jobs=1)
            self.assertEqual(1, code, output)
            self.assertIn("died with exit code 1 between jobs", output)
            self.assertIn(f"{PROBE}.test_a.BreaksItsWorker.test_breaks", output)
            self.assertIn("1 of 2 jobs did not finish", output)
            self.assertIn("Ran 1 tests", output)

    @unittest.skipUnless(os.name == "nt", "the runner ties its workers to it with a Windows job object")
    def test_a_killed_runner_takes_its_workers_with_it(self):
        # #3900: a caller's timeout kills the runner; a worker left running holds the
        # caller's output pipe open and the caller hangs past its timeout.
        import _winapi
        with tempfile.TemporaryDirectory() as top:
            marker = Path(top) / "worker.pid"
            self.write_probe(top, {"test_hang.py": f"""
                import os, time, unittest
                class Hangs(unittest.TestCase):
                    def test_hangs(self):
                        with open({str(marker)!r}, "w", encoding="ascii") as out:
                            out.write(str(os.getpid()))
                        time.sleep(60)
            """})
            runner = subprocess.Popen(
                [sys.executable, "-B", "-m", "tools.harness.parallel", "-s", str(Path(top) / PROBE),
                 "-t", top, "-p", "test_*.py", "-j", "1"],
                cwd=Path(__file__).resolve().parents[2], stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.addCleanup(runner.wait)
            self.addCleanup(runner.kill)
            deadline = time.monotonic() + 60
            while not (marker.exists() and marker.read_text(encoding="ascii")):
                self.assertIsNone(runner.poll(), "the runner exited before its job started")
                self.assertLess(time.monotonic(), deadline, "the job never started")
                time.sleep(0.05)
            worker = _winapi.OpenProcess(0x00100000, False, int(marker.read_text(encoding="ascii")))  # SYNCHRONIZE
            self.addCleanup(_winapi.CloseHandle, worker)
            runner.kill()
            self.assertEqual(_winapi.WAIT_OBJECT_0, _winapi.WaitForSingleObject(worker, 10000),
                             "the worker outlived its killed runner")

    def test_workers_get_empty_stdin_even_when_caller_holds_open_pipe(self):
        # An inherited stdin pipe left open by a caller must not hang workers or their
        # child processes when a test spawns a subprocess without stdin=DEVNULL.
        with tempfile.TemporaryDirectory() as top:
            self.write_probe(top, {"test_stdin.py": """
                import subprocess, sys, unittest

                class StdinReads(unittest.TestCase):
                    def test_child_reads_stdin_gets_eof(self):
                        result = subprocess.run(
                            [sys.executable, "-c", "import sys; print(len(sys.stdin.read()))"],
                            capture_output=True, text=True, timeout=10,
                        )
                        self.assertEqual(0, result.returncode, result.stderr)
                        self.assertEqual("0", result.stdout.strip())

                    def test_sibling_child_runs_cleanly(self):
                        result = subprocess.run(
                            [sys.executable, "-c", "print('ok')"],
                            capture_output=True, text=True, timeout=10,
                        )
                        self.assertEqual(0, result.returncode, result.stderr)
                        self.assertEqual("ok", result.stdout.strip())
            """})
            repo = Path(__file__).resolve().parents[2]
            runner_args = ["-s", str(Path(top) / PROBE), "-t", top, "-p", "test_*.py", "-j", "2"]
            modes = (
                ("cli", [sys.executable, "-B", "-m", "tools.harness.parallel", *runner_args]),
                ("in_process_main", [
                    sys.executable, "-B", "-c",
                    "import sys; from tools.harness import parallel; raise SystemExit(parallel.main(sys.argv[1:]))",
                    *runner_args,
                ]),
            )
            for label, command in modes:
                with self.subTest(label):
                    log_path = Path(top) / f"{label}.log"
                    with log_path.open("w", encoding="utf-8") as log:
                        proc = subprocess.Popen(
                            command, cwd=repo, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
                        try:
                            # Keep stdin open without writing until the runner exits.
                            code = proc.wait(timeout=30)
                        except subprocess.TimeoutExpired:
                            proc.kill()
                            proc.wait()
                            self.fail(f"{label} hung on open caller stdin pipe:\n{log_path.read_text(encoding='utf-8')}")
                        finally:
                            if proc.stdin:
                                proc.stdin.close()
                    output = log_path.read_text(encoding="utf-8")
                    self.assertEqual(0, code, output)
                    self.assertIn("Ran 2 tests", output)


if __name__ == "__main__":
    unittest.main()
