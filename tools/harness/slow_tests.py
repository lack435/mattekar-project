"""Opt-in biome integration tests, separate from the portable harness.

Run only these tests with `python -B -m tools.harness.slow_tests`. CI selects
them for changes to the producer or its dependencies (tools/ci_changes.py).
Ordinary unittest discovery skips them unless MATTEKAR_SLOW_TESTS is set.
Keep fixtures bounded to the behavior under test, not the growing art corpus.
"""
import os
import time
import unittest

def slow(test):
    test.biome_integration = True
    return unittest.skipUnless(
        bool(os.environ.get("MATTEKAR_SLOW_TESTS")),
        "biome integration -- run python -B -m tools.harness.slow_tests"
    )(test)


def integration_tests(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from integration_tests(test)
        elif getattr(getattr(test, test._testMethodName), "biome_integration", False):
            yield test


class TimedResult(unittest.TextTestResult):
    def startTest(self, test):
        self.started = time.perf_counter()
        super().startTest(test)

    def stopTest(self, test):
        self.stream.writeln(f"{time.perf_counter() - self.started:.2f}s {test.id()}")
        super().stopTest(test)


def main():
    os.environ["MATTEKAR_SLOW_TESTS"] = "1"
    suite = unittest.defaultTestLoader.loadTestsFromNames([
        "tools.harness.test_biome_production_v1",
        "tools.harness.test_biome_tier_chunks_v1",
    ])
    if unittest.defaultTestLoader.errors:
        raise RuntimeError("\n".join(unittest.defaultTestLoader.errors))
    selected = unittest.TestSuite(integration_tests(suite))
    if not selected.countTestCases():
        raise RuntimeError("No biome integration tests discovered")
    result = unittest.TextTestRunner(resultclass=TimedResult).run(selected)
    return 0 if result.wasSuccessful() and not result.skipped else 1


if __name__ == "__main__":
    raise SystemExit(main())
