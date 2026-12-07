"""Source pin checks for the player bundle: the clean Mattekar commit it was built from, and
that commit's presence in the public repository."""

import os
import pathlib
import subprocess
import tempfile
import unittest

from tools import make_product_bundle


GIT_ENV = {
    **os.environ,
    "GIT_CONFIG_NOSYSTEM": "1",
    "GIT_CONFIG_GLOBAL": os.devnull,
}


def _git(repo: pathlib.Path, *args: str) -> str:
    result = subprocess.run(
        ["git", "-C", str(repo), *args],
        capture_output=True,
        text=True,
        check=True,
        env=GIT_ENV,
    )
    return result.stdout.strip()


class SourcePinTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.repo = pathlib.Path(self.temporary.name)
        _git(self.repo, "init", "--quiet")
        (self.repo / "source.cs").write_text("clean\n", encoding="ascii")
        _git(self.repo, "add", "source.cs")
        _git(
            self.repo,
            "-c", "commit.gpgsign=false",
            "-c", "user.name=Mattekar Test",
            "-c", "user.email=mattekar-test@example.invalid",
            "commit", "--quiet", "-m", "fixture",
        )
    def tearDown(self):
        self.temporary.cleanup()

    def test_clean_worktree_returns_exact_head(self):
        self.assertEqual(
            make_product_bundle._clean_repository_revision(str(self.repo), "Mattekar"),
            _git(self.repo, "rev-parse", "HEAD"),
        )

    def test_tracked_change_is_rejected(self):
        (self.repo / "source.cs").write_text("modified\n", encoding="ascii")
        with self.assertRaises(SystemExit):
            make_product_bundle._clean_repository_revision(str(self.repo), "Mattekar")

    def test_untracked_source_is_rejected(self):
        (self.repo / "local.cs").write_text("untracked\n", encoding="ascii")
        with self.assertRaises(SystemExit):
            make_product_bundle._clean_repository_revision(str(self.repo), "Mattekar")

    def test_non_repository_is_rejected(self):
        with tempfile.TemporaryDirectory() as not_a_repo:
            with self.assertRaises(SystemExit):
                make_product_bundle._clean_repository_revision(not_a_repo, "Mattekar")

    def test_nested_plain_directory_does_not_fall_back_to_parent_repo(self):
        nested = self.repo / "nested"
        nested.mkdir()
        with self.assertRaises(SystemExit):
            make_product_bundle._clean_repository_revision(str(nested), "Mattekar")

    def test_public_pin_fetches_exact_revision(self):
        revision = _git(self.repo, "rev-parse", "HEAD")
        make_product_bundle._require_public_revision(
            "fixture", str(self.repo), revision)

    def test_public_pin_does_not_need_the_tree(self):
        # The probe proves the commit exists without downloading its snapshot (#1967): a
        # source that has lost the commit's file contents still passes, where a full fetch
        # fails.
        _git(self.repo, "config", "uploadpack.allowFilter", "true")
        revision = _git(self.repo, "rev-parse", "HEAD")
        blob = _git(self.repo, "rev-parse", "HEAD:source.cs")
        loose = self.repo / ".git" / "objects" / blob[:2] / blob[2:]
        os.chmod(loose, 0o644)
        loose.unlink()
        with tempfile.TemporaryDirectory() as probe:
            _git(pathlib.Path(probe), "init", "--bare", "--quiet")
            full = subprocess.run(
                ["git", "-C", probe, "fetch", "--no-tags", "--depth=1", str(self.repo), revision],
                capture_output=True, text=True, env=GIT_ENV)
            self.assertNotEqual(full.returncode, 0)
        # A URL, as the real pins are: git names the promisor remote after it, and a bare
        # POSIX path ("/tmp/...") is not a valid promisor name.
        make_product_bundle._require_public_revision("fixture", self.repo.as_uri(), revision)

    def test_unpublished_revision_is_rejected(self):
        with self.assertRaises(SystemExit):
            make_product_bundle._require_public_revision(
                "fixture", str(self.repo), "b" * 40)

    def test_revision_drift_is_rejected(self):
        make_product_bundle._require_same_revision("Mattekar", "a" * 40, "a" * 40)
        with self.assertRaises(SystemExit):
            make_product_bundle._require_same_revision("Mattekar", "a" * 40, "b" * 40)


if __name__ == "__main__":
    unittest.main()
