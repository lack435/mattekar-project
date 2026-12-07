"""Validate import_gfx.py's incremental-skip predicate: a gfxobj may be skipped only when its
MANIFEST-MAPPED MESH still resolves as a typed StaticMesh, not merely because its dest DIR exists
(the pre-#533-parity behaviour). Pure-logic, editor-free, CI-able.

import_gfx.py has no AC_IMPORT_IDS subset -- it globs the whole ~15.3k gfxobj_0x* family
unconditionally (see plan section 4, "a 20-id import is not small") -- so the editor-driven,
full-scale analogue of verify_run_pass_skip.py is deferred to Run C, which cold-imports the whole
family anyway. What is cheap AND load-bearing to prove here is the predicate itself: _mapped_mesh_present
closes the stale-dir / rename-redirector false-skip, and does so WITHOUT the log-spamming
find_asset_data-on-a-miss the does_asset_exist gate exists to avoid -- and that run() actually
skips on it, driven over a one-glTF source against the same fake registry.

`unreal` is stubbed (a programmable fake asset registry); manifest_io / import_detail import
stdlib-only, so only `unreal` needs faking. No editor, no source glTFs, no DATs.
"""
import importlib
import json
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
TOOLS = os.path.join(REPO, "ue", "Tools")


class _AssetData:
    """Stand-in for unreal.AssetData: only the .asset_class_path.asset_name chain is read."""
    def __init__(self, class_name):
        self.asset_class_path = types.SimpleNamespace(asset_name=class_name)


class _FakeEditorAssetLibrary:
    """A programmable asset registry. `assets` maps object path -> class name (a StaticMesh, an
    ObjectRedirector left by a rename, etc.); `dirs` is the set of existing dest directories. BOTH
    lookups record their calls: does_asset_exist so an empty/None mapped path proves the
    `not object_path` short-circuit fires before ANY registry query (does_asset_exist("") logs an
    invalid-path Error in the real editor), and find_asset_data so a miss proves it stays gated
    behind does_asset_exist (find_asset_data on a miss logs a LogEditorAssetSubsystem Error)."""
    def __init__(self, assets=None, dirs=None):
        self.assets = dict(assets or {})
        self.dirs = set(dirs or ())
        self.exist_calls = []
        self.find_calls = []

    def does_asset_exist(self, path):
        self.exist_calls.append(path)
        return path in self.assets

    def find_asset_data(self, path):
        self.find_calls.append(path)
        cls = self.assets.get(path)
        return _AssetData(cls) if cls is not None else None

    def does_directory_exist(self, path):
        return path in self.dirs


def _load_import_gfx(eal):
    """Import ue/Tools/import_gfx.py with `unreal` stubbed to expose `eal` as EditorAssetLibrary.
    AC_IMPORT_GFX_LIBRARY=1 is import_gfx.py's own library-import guard: it suppresses the
    module-tail run() so the module loads as a plain library (no editor, no glTF glob)."""
    os.environ["AC_IMPORT_GFX_LIBRARY"] = "1"
    fake_unreal = types.ModuleType("unreal")
    fake_unreal.EditorAssetLibrary = eal
    sys.modules["unreal"] = fake_unreal
    if TOOLS not in sys.path:
        sys.path.insert(0, TOOLS)
    sys.modules.pop("import_gfx", None)   # fresh bind against THIS run's fake registry
    return importlib.import_module("import_gfx")


MESH_PATH = "/Game/AcAssets/gfx/gfxobj_0x01000001/gfxobj_0x01000001/StaticMeshes/gfxobj_0x01000001.gfxobj_0x01000001"
DEST_DIR = "/Game/AcAssets/gfx/gfxobj_0x01000001"


class _ImportGfxTestCase(unittest.TestCase):
    def setUp(self):
        # Snapshot the process state the loader mutates, so a stubbed `unreal` / library-guard env
        # can't leak into sibling harness tests sharing this pytest process.
        self._saved = {k: sys.modules.get(k) for k in ("unreal", "import_gfx")}
        self._saved_env = os.environ.get("AC_IMPORT_GFX_LIBRARY")
        self.addCleanup(self._restore)

    def _restore(self):
        for k, v in self._saved.items():
            if v is None:
                sys.modules.pop(k, None)
            else:
                sys.modules[k] = v
        if self._saved_env is None:
            os.environ.pop("AC_IMPORT_GFX_LIBRARY", None)
        else:
            os.environ["AC_IMPORT_GFX_LIBRARY"] = self._saved_env


class MappedMeshPresent(_ImportGfxTestCase):
    def _present(self, eal, path):
        gfx = _load_import_gfx(eal)
        return gfx._mapped_mesh_present(path), eal

    def test_real_static_mesh_is_present(self):
        """The legitimate unchanged case -- mapped mesh exists and is a StaticMesh -> skip stays fast."""
        eal = _FakeEditorAssetLibrary(assets={MESH_PATH: "StaticMesh"}, dirs={DEST_DIR})
        present, _ = self._present(eal, MESH_PATH)
        self.assertTrue(present)

    def test_rename_redirector_is_not_present(self):
        """A mesh renamed out from under the manifest leaves a UObjectRedirector at the old path.
        does_asset_exist alone (and the old does_directory_exist(dest)) would ACCEPT it and skip,
        stranding a dead mapping; the typed class check must reject it so the gfxobj re-imports."""
        eal = _FakeEditorAssetLibrary(assets={MESH_PATH: "ObjectRedirector"}, dirs={DEST_DIR})
        present, _ = self._present(eal, MESH_PATH)
        self.assertFalse(present)

    def test_missing_asset_is_not_present_and_does_not_call_find(self):
        """The dest dir can survive (partial delete / stale checkout) with no mesh in it. The mapped
        mesh is absent -> not present -> re-import. And find_asset_data must NOT be called on the
        miss (the does_asset_exist gate is what keeps a miss from spamming an editor Error)."""
        eal = _FakeEditorAssetLibrary(assets={}, dirs={DEST_DIR})
        present, eal = self._present(eal, MESH_PATH)
        self.assertFalse(present)
        self.assertEqual(eal.exist_calls, [MESH_PATH], "does_asset_exist should gate the check")
        self.assertEqual(eal.find_calls, [], "find_asset_data was called on a missing asset (ungated)")

    def test_empty_or_none_mapped_path_is_not_present(self):
        """A gfx entry with no 'mesh' recorded (never resolved) is falsy -> not present via the
        `not object_path` short-circuit, BEFORE any registry query -- neither does_asset_exist nor
        find_asset_data may be called (does_asset_exist("") logs an invalid-path Error in the editor)."""
        for path in (None, ""):
            eal = _FakeEditorAssetLibrary(assets={MESH_PATH: "StaticMesh"}, dirs={DEST_DIR})
            present, eal = self._present(eal, path)
            self.assertFalse(present, f"empty path {path!r} treated as present")
            self.assertEqual(eal.exist_calls, [], f"does_asset_exist queried for empty path {path!r}")
            self.assertEqual(eal.find_calls, [], f"find_asset_data queried for empty path {path!r}")


class _RunRegistry(_FakeEditorAssetLibrary):
    """The registry calls run() makes beyond the skip predicate: the per-chunk dest delete and
    resolve_mesh's O(registry) fallback scan (nothing to find here)."""
    def delete_directory(self, path):
        self.dirs.discard(path)

    def list_assets(self, path, recursive=True):
        return []


class _RecordingAssetTools:
    def __init__(self):
        self.imported = []

    def import_asset_tasks(self, tasks):
        self.imported.extend(task.props["filename"] for task in tasks)


class _AssetImportTask:
    def __init__(self):
        self.props = {}

    def set_editor_property(self, name, value):
        self.props[name] = value


class RunSkipPath(_ImportGfxTestCase):
    """Drive run() over one unchanged glTF (its hash matches the recorded one and its dest dir
    still exists) and observe whether it is re-imported. Only the mapped mesh decides: a dest dir
    that survived a rename must not satisfy the skip (the pre-#533-parity false-skip)."""

    GID = "0x01000001"

    def _run(self, eal):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        src = os.path.join(temp.name, "src")
        manifests = os.path.join(temp.name, "Content", "AcAssets", "manifests")
        os.makedirs(src)
        os.makedirs(manifests)
        gltf = os.path.join(src, f"gfxobj_{self.GID}.gltf")
        with open(gltf, "w", encoding="ascii") as fh:
            fh.write("{}")

        tools = _RecordingAssetTools()
        gfx = _load_import_gfx(eal)
        with open(os.path.join(manifests, "gfx_meshes.json"), "w", encoding="ascii") as fh:
            json.dump({"gfx": {self.GID: {"mesh": MESH_PATH}}}, fh)
        with open(os.path.join(manifests, "gfx_meshes.hashes.json"), "w", encoding="ascii") as fh:
            json.dump({self.GID: gfx.gltf_fingerprint(gltf)}, fh)

        fake = sys.modules["unreal"]
        fake.log = fake.log_warning = lambda *_args: None
        fake.Paths = types.SimpleNamespace(project_content_dir=lambda: os.path.join(temp.name, "Content"))
        fake.AssetToolsHelpers = types.SimpleNamespace(get_asset_tools=lambda: tools)
        fake.AssetImportTask = _AssetImportTask
        fake.EditorLoadingAndSavingUtils = types.SimpleNamespace(
            save_dirty_packages=lambda **_kwargs: None)
        fake.SystemLibrary = types.SimpleNamespace(collect_garbage=lambda: None)
        env = {"AC_IMPORT_SRC": src, "AC_IMPORT_SHARED": "0", "AC_IMPORT_FORCE": "0"}
        with mock.patch.dict(os.environ, env), \
                mock.patch.object(gfx, "import_palette_assets"):
            gfx.run()
        return tools.imported

    def test_unchanged_gltf_with_its_static_mesh_is_skipped(self):
        eal = _RunRegistry(assets={MESH_PATH: "StaticMesh"}, dirs={DEST_DIR})
        self.assertEqual(self._run(eal), [])

    def test_surviving_dest_dir_does_not_satisfy_the_skip(self):
        # A rename left a redirector at the mapped path; the dest dir is still there.
        for mapped in ({MESH_PATH: "ObjectRedirector"}, {}):
            with self.subTest(mapped=mapped):
                eal = _RunRegistry(assets=mapped, dirs={DEST_DIR})
                imported = self._run(eal)
                self.assertEqual([os.path.basename(path) for path in imported],
                                 [f"gfxobj_{self.GID}.gltf"])


if __name__ == "__main__":
    unittest.main()
