"""Every tools/ module the shipped pipeline imports must be in the bundle.

`make_product_bundle.py` copies only the cookless processor's explicit tools
allowlist. A helper imported by that processor can otherwise be silently absent
from the player bundle.

That is not hypothetical: the 2026-08-03 distribution audit found exactly this
shape twice over (`tools/terrain_conformance` and a required item-icon manifest
were both missing from the product allowlist), and the isolated wizard run that
exposed it cost hours.

This walks the real import graph from the pipeline entry points rather than
checking a list against another list, so a new import is covered the moment it is
written. The equivalent guard for JSON writers is in test_manifest_io.py, which
learned the same lesson: an inventory you maintain by hand is only as good as the
last time someone remembered it.
"""

import ast
import contextlib
import io
import pathlib
import subprocess
import sys
import tempfile
import unittest

from tools import make_product_bundle


REPO = pathlib.Path(__file__).resolve().parents[2]
TOOLS = REPO / "tools"

# What the wizard actually drives. Anything these reach transitively must ship.
PIPELINE_ENTRY_POINTS = (
    "rendition/cookless_content_pack_v1.py",
    "biome/stage_production_group_v1.py",
)
PIPELINE_EXTERNAL_ENTRY_POINTS = ()

# Modules that live in tools/ but are NOT needed at pipeline runtime -- they build
# or publish the bundle rather than run inside it. Listed explicitly so that
# excluding one is a decision rather than an oversight.
BUILD_TIME_ONLY = {
    "make_product_bundle.py": "builds the bundle; never runs inside it",
    "rendition/classic_catalog.py": "developer-only authored catalog join",
    "rendition/inventory.py": "developer-only authored manifest inventory",
}


def local_module_imports(path):
    """Repo-relative Python modules this file imports from tools/."""
    tree = ast.parse(path.read_text(encoding="ascii", errors="replace"))
    names = set()

    def add_module(parts):
        if not parts:
            return
        candidate = pathlib.Path(*parts).with_suffix(".py")
        if (TOOLS / candidate).is_file():
            names.add(candidate.as_posix())

    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                parts = alias.name.split(".")
                if parts[0] == "tools":
                    add_module(parts[1:])
                else:
                    add_module(parts[:1])
        elif isinstance(node, ast.ImportFrom) and node.level == 0 and node.module:
            parts = node.module.split(".")
            if parts[0] == "tools":
                base = parts[1:]
                add_module(base)
                for alias in node.names:
                    add_module(base + [alias.name])
            else:
                add_module(parts[:1])
    return names


def reachable_tools_modules(entry_points):
    """Transitive closure of tools/ modules reachable from the entry points."""
    seen, pending = set(), list(entry_points)
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        seen.add(name)
        path = TOOLS / name
        if not path.is_file():
            continue
        for module in local_module_imports(path):
            pending.append(module)
    return seen


def shipped_pipeline_tools_modules():
    """Tools modules reached from tools/ entry points and UE Python subprocesses."""
    external_imports = set()
    for path in PIPELINE_EXTERNAL_ENTRY_POINTS:
        external_imports.update(local_module_imports(path))
    return reachable_tools_modules((*PIPELINE_ENTRY_POINTS, *sorted(external_imports)))


class BundledToolImportTests(unittest.TestCase):
    def bundle_allowlist(self):
        source = (TOOLS / "make_product_bundle.py").read_text(encoding="ascii")
        tree = ast.parse(source)
        for node in ast.walk(tree):
            if (isinstance(node, ast.Assign)
                    and any(getattr(t, "id", None) == "BUNDLED_TOOL_FILES"
                            for t in node.targets)):
                return {element.value for element in node.value.elts}
        self.fail("BUNDLED_TOOL_FILES not found in make_product_bundle.py")

    def bundle_dir_allowlist(self):
        source = (TOOLS / "make_product_bundle.py").read_text(encoding="ascii")
        tree = ast.parse(source)
        for node in ast.walk(tree):
            if (isinstance(node, ast.Assign)
                    and any(getattr(t, "id", None) == "BUNDLED_TOOL_DIRS"
                            for t in node.targets)):
                return {element.value for element in node.value.elts}
        self.fail("BUNDLED_TOOL_DIRS not found in make_product_bundle.py")

    def test_every_runtime_tools_import_is_bundled(self):
        """The check that would have caught the 2026-08-03 drift before shipping."""
        required = shipped_pipeline_tools_modules()
        allowlisted = self.bundle_allowlist()
        package_files = {
            pathlib.Path(name).as_posix()
            for name in make_product_bundle.BUNDLED_TOOL_PACKAGE_FILES
        }
        directories = self.bundle_dir_allowlist()
        missing = sorted(name for name in required
                         if name not in allowlisted
                         and name not in package_files
                         and name not in BUILD_TIME_ONLY
                         and pathlib.PurePosixPath(name).parts[0] not in directories)
        self.assertEqual(missing, [], "\n".join(
            ["these tools/ modules are imported by the shipped pipeline but are NOT "
             "copied into the bundle, so a player's install fails on import:"]
            + [f"  {name}" for name in missing]
            + ["add them to BUNDLED_TOOL_FILES in tools/make_product_bundle.py"]))

    def test_map_publication_tools_stay_out_of_the_bundle(self):
        """They are maintainer-only and not in the published source."""
        with tempfile.TemporaryDirectory() as out:
            make_product_bundle._copy_tool_dir(str(TOOLS), out, "map")
            shipped = {path.name for path in pathlib.Path(out, "map").iterdir()}
        self.assertIn("map_pack.py", shipped)
        self.assertFalse({"publish_map_r2.py", "certify_map_publication_local.py",
                          "certify_map_publication_public.py"} & shipped)

    def test_the_allowlist_names_only_files_that_exist(self):
        """A stale entry makes the copy step fail at bundle-build time."""
        missing = sorted(name for name in self.bundle_allowlist()
                         if not (TOOLS / name).is_file())
        missing.extend(sorted(
            name for name in make_product_bundle.BUNDLED_TOOL_PACKAGE_FILES
            if not (TOOLS / name).is_file()))
        self.assertEqual(missing, [])

    def test_the_guard_actually_follows_imports(self):
        """Self-check: if this cannot see the cookless processor's imports, it would
        pass vacuously and protect nothing."""
        reached = shipped_pipeline_tools_modules()
        self.assertIn("rendition/production_pack_v1.py", reached)
        self.assertIn("rendition/cookless_install_v1.py", reached)

    def test_biome_entrypoint_and_data_ship_in_isolated_bundle(self):
        """The subprocess entry point and its authored inputs must ship together."""
        with tempfile.TemporaryDirectory() as temporary:
            bundle = pathlib.Path(temporary)
            make_product_bundle._copy_runtime_tools(str(REPO), str(bundle))
            commands = (
                [sys.executable, "-B", "tools/biome/stage_production_group_v1.py", "--help"],
                [sys.executable, "-B", "tools/rendition/cookless_content_pack_v1.py", "--help"],
            )
            for command in commands:
                result = subprocess.run(
                    command, cwd=bundle, capture_output=True, text=True, check=False,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue((bundle / "tools" / "biome" / "data" /
                             "profiles_v1.json").is_file())
            self.assertTrue((bundle / "tools" / "biome" / "data" /
                             "semantic_clearance_v1.json").is_file())
            self.assertTrue((bundle / "tools" / "product_data" /
                             "audio-interface-catalog-v1.json").is_file())

    def test_volcanic_relief_meshes_load_from_an_isolated_bundle(self):
        """The biome producer reads the relief kit during a player install; the 2026-09-25 release
        rehearsal found every clean install failing because the bundle did not carry it."""
        with tempfile.TemporaryDirectory() as temporary:
            bundle = pathlib.Path(temporary)
            make_product_bundle._copy_runtime_tools(str(REPO), str(bundle))
            result = subprocess.run(
                [sys.executable, "-B", "-c",
                 "from tools.biome import volcanic_wall_v1 as w, volcanic_corner_v1 as c, "
                 "hillside_outcrop_mesh_v1 as h\n"
                 "[w.mesh_vertices(a) for a in w.ASSETS]; c.mesh_bounds(); h.build_member_mesh(0)"],
                cwd=bundle, capture_output=True, text=True, check=False,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            with contextlib.redirect_stdout(io.StringIO()):
                make_product_bundle._bundle_inventory(str(bundle))
                (bundle / "ue" / "Mattekar.uproject").write_text("{}", encoding="ascii")
                with self.assertRaises(SystemExit):
                    make_product_bundle._bundle_inventory(str(bundle))


    def test_player_bundle_rejects_generated_local_state(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            local = (root / "game" / "Mattekar" / "Content" / "Mattekar" /
                     "Rendition" / "Local")
            local.mkdir(parents=True)
            (local / "active.json").write_text("{}", encoding="ascii")
            with self.assertRaises(SystemExit):
                make_product_bundle._bundle_inventory(str(root))

    def test_player_bundle_copy_excludes_local_and_classic_container(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            staged = root / "staged"
            paks = staged / "Mattekar" / "Content" / "Paks"
            local = (staged / "Mattekar" / "Content" / "Mattekar" /
                     "Rendition" / "Local")
            paks.mkdir(parents=True)
            local.mkdir(parents=True)
            (staged / "Mattekar.exe").write_text("base", encoding="ascii")
            (staged / make_product_bundle.UFS_MANIFEST).write_text("", encoding="ascii")
            (paks / "Mattekar-Windows.ucas").write_text("base", encoding="ascii")
            (paks / "pakchunk1-Windows.ucas").write_text("classic", encoding="ascii")
            (local / "active.json").write_text("{}", encoding="ascii")
            saved = staged / "Mattekar" / "Saved"
            saved.mkdir(parents=True)
            (saved / "stale-runtime-state.txt").write_text("generated", encoding="ascii")
            output = root / "output"
            make_product_bundle._copy_base_game(str(staged), str(output))
            self.assertTrue((output / "game" / "Mattekar" / "Content" / "Paks" /
                               "Mattekar-Windows.ucas").is_file())
            self.assertFalse((output / "game" / "Mattekar" / "Content" / "Paks" /
                              "pakchunk1-Windows.ucas").exists())
            self.assertFalse((output / "game" / "Mattekar" / "Content" / "Mattekar" /
                              "Rendition" / "Local").exists())
            self.assertFalse((output / "game" / "Mattekar" / "Saved").exists())


if __name__ == "__main__":
    unittest.main()
