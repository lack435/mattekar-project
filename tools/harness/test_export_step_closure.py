"""The player bundle carries everything the cookless export steps run (ADR 0055)."""
import contextlib
import io
import pathlib
import tempfile
import unittest

from tools import export_step_closure as closure
from tools import make_product_bundle
from tools.rendition.cookless_content_pack_v1 import ExportStep

REPO = pathlib.Path(__file__).resolve().parents[2]


def write(path, text=""):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="ascii")


def step(command, producer_inputs=()):
    return ExportStep(label="step", command=tuple(command), outputs=(),
                      producer_inputs=tuple(producer_inputs))


class FixtureTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = pathlib.Path(temporary.name)
        self.repo, self.bundle = root / "repo", root / "bundle"
        for base in (self.repo, self.bundle):
            write(base / "tools" / "__init__.py")
            write(base / "tools" / "pack" / "__init__.py")
            write(base / "tools" / "pack" / "entry.py",
                  "import json\nfrom tools.pack import helper\nfrom . import sibling\n")
            write(base / "tools" / "pack" / "helper.py", "import os\n")
            write(base / "tools" / "pack" / "sibling.py")
            write(base / "tools" / "data" / "table.json", "{}")
        self.entry = step(["python", "-B", "-m", "tools.pack.entry"],
                          [self.repo / "tools" / "data" / "table.json", self.repo / "tools" / "data"])

    def gaps(self, *steps):
        return closure.step_gaps(steps, self.repo, self.bundle)

    def test_a_complete_step_has_no_gaps(self):
        self.assertEqual(self.gaps(self.entry), {})

    def test_a_missing_entry_module(self):
        (self.bundle / "tools" / "pack" / "entry.py").unlink()
        self.assertEqual(self.gaps(self.entry), {"step": ["module tools.pack.entry"]})

    def test_a_missing_transitive_import(self):
        (self.bundle / "tools" / "pack" / "sibling.py").unlink()
        self.assertEqual(self.gaps(self.entry),
                         {"step": ["module tools.pack.sibling (in the checkout, not in the bundle)"]})

    def test_a_third_party_import_the_embedded_python_lacks(self):
        for base in (self.repo, self.bundle):
            write(base / "tools" / "pack" / "helper.py", "def f():\n    from PIL import Image\n")
        self.assertEqual(self.gaps(self.entry), {"step": [
            "module PIL (not in the bundled Python's standard library)",
            "module PIL.Image (not in the bundled Python's standard library)"]})

    def test_an_optional_import_is_not_required(self):
        for base in (self.repo, self.bundle):
            write(base / "tools" / "pack" / "helper.py",
                  "try:\n    import numpy\nexcept ImportError:\n    numpy = None\n")
        self.assertEqual(self.gaps(self.entry), {})

    def test_a_missing_producer_file(self):
        (self.bundle / "tools" / "data" / "table.json").unlink()
        self.assertEqual(self.gaps(self.entry), {"step": ["producer input tools/data/table.json"]})

    def test_a_directory_input_missing_one_member_among_shipped_siblings(self):
        for base in (self.repo, self.bundle):
            write(base / "tools" / "data" / "nested" / "index.bin", "x")
        write(self.repo / "tools" / "data" / "nested" / "masks.bin", "y")
        self.assertEqual(self.gaps(self.entry),
                         {"step": ["producer input tools/data/nested/masks.bin"]})

    def test_a_script_entry_resolves_imports_from_its_own_folder(self):
        for base in (self.repo, self.bundle):
            write(base / "tools" / "water" / "run.py", "import local_helper\n")
        write(self.repo / "tools" / "water" / "local_helper.py")
        script = step(["python", str(self.repo / "tools" / "water" / "run.py")])
        self.assertEqual(self.gaps(script), {"step": [
            "module local_helper (in the checkout, not in the bundle)"]})
        write(self.bundle / "tools" / "water" / "local_helper.py")
        self.assertEqual(self.gaps(script), {})


class RealExportTests(unittest.TestCase):
    def test_the_bundle_serves_every_export_step(self):
        with tempfile.TemporaryDirectory() as temporary:
            bundle = pathlib.Path(temporary)
            make_product_bundle._copy_runtime_tools(str(REPO), str(bundle))
            gaps = closure.export_step_gaps(REPO, bundle)
            self.assertEqual(gaps, {}, "the player's content export would fail:\n" + closure.describe(gaps))
            # The bundle builder agrees: it refuses nothing.
            with contextlib.redirect_stdout(io.StringIO()):
                make_product_bundle._require_export_step_closure(str(REPO), str(bundle))


if __name__ == "__main__":
    unittest.main()
