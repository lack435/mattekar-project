"""The one-time copy of the shared Zen cache (tools/seed_zen_cache.py): what it copies, refuses and discards."""
import os
import shutil
import tempfile
import unittest

from tools import seed_zen_cache


class FinishedCopy:
    returncode = 1

    def __init__(self, polls=0):
        self.polls = polls
        self.killed = False

    def poll(self):
        self.polls -= 1
        return None if self.polls >= 0 and not self.killed else self.returncode

    def kill(self):
        self.killed = True

    def wait(self):
        return self.returncode


class SeedZenCacheTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.source = os.path.join(root.name, "Data")
        self.target = self.source + "_Mattekar"
        os.makedirs(os.path.join(self.source, "cas"))
        self.write(self.source, "blob")

    def write(self, folder, text):
        with open(os.path.join(folder, "cas", "1.ucas"), "w", encoding="ascii") as handle:
            handle.write(text)

    def seed(self, servers=(), copy=shutil.copytree, polls=0):
        answers = iter(servers)

        def start_copy(source, target):
            copy(source, target)
            return FinishedCopy(polls)

        return seed_zen_cache.seed(self.source, self.target, lambda: next(answers, False), start_copy,
                                   poll_seconds=0, spare_bytes=0)

    def assert_discarded(self, error):
        self.assertTrue(error)
        self.assertEqual(os.listdir(os.path.dirname(self.source)), ["Data"])

    def test_copies_the_shared_folder(self):
        self.assertIsNone(self.seed())
        with open(os.path.join(self.target, "cas", "1.ucas"), encoding="ascii") as handle:
            self.assertEqual(handle.read(), "blob")
        self.assertTrue(os.path.isdir(self.source))

    def test_refuses_while_a_server_runs(self):
        self.assert_discarded(self.seed(servers=[True]))

    def test_discards_the_copy_when_a_server_starts_meanwhile(self):
        self.assert_discarded(self.seed(servers=[False, True], polls=3))

    def test_discards_the_copy_when_the_source_changed_meanwhile(self):
        def copy_then_change(source, target):
            shutil.copytree(source, target)
            self.write(source, "newer blob")

        self.assert_discarded(self.seed(copy=copy_then_change))

    def test_discards_an_incomplete_copy(self):
        self.assert_discarded(self.seed(copy=lambda source, target: os.makedirs(target)))

    def test_leaves_an_existing_cache_alone(self):
        os.makedirs(os.path.join(self.target, "cas"))
        self.write(self.target, "ours")
        self.assertTrue(self.seed())
        with open(os.path.join(self.target, "cas", "1.ucas"), encoding="ascii") as handle:
            self.assertEqual(handle.read(), "ours")


if __name__ == "__main__":
    unittest.main()
