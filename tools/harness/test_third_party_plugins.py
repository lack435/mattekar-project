"""Contract tests for the third-party rendering plugin provisioning (ADR 0042, issue #1147).

Two halves. The offline unit tests drive tools/third_party_plugins.py against synthetic
zips in a temp dir, so the trim rules, the unsafe-path refusal and the per-file FSR fetch
are exercised as code, not as a checklist. The contract tests check
the repository state the provisioning depends on through git itself (what is ignored,
tracked and vendored) and as mirrors between the hand-maintained copies: the installer, the
manifest, the .uproject references and the plugin descriptors.
"""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import third_party_plugins as tpp  # noqa: E402

UPROJECT = ROOT / "ue" / "Mattekar.uproject"
MANIFEST = ROOT / "tools" / "vendored-binaries.json"

def _git(*args: str, check: bool = True) -> str:
    return subprocess.run(["git", "-C", str(ROOT), *args],
                          capture_output=True, text=True, check=check).stdout


def _rel(path) -> str:
    return Path(path).relative_to(ROOT).as_posix()


def _discoverable_plugins(root: Path, exclude: Path | None = None) -> set[str]:
    """Plugin names the editor would register under root, following
    FPluginManager::FindPluginsInDirectory: Content folders are skipped, a folder holding a
    .uplugin is a plugin and nothing below it is searched, and a plugin extension
    (bIsPluginExtension) only extends a parent, so it registers nothing on its own."""
    names: set[str] = set()
    for directory, subdirs, files in os.walk(root):
        if exclude is not None and Path(directory) == exclude:
            subdirs[:] = []
            continue
        descriptors = sorted(f for f in files if f.endswith(".uplugin"))
        if descriptors:
            subdirs[:] = []
            try:
                data = json.loads(Path(directory, descriptors[0]).read_text(encoding="utf-8-sig"))
            except (OSError, ValueError):
                continue
            if not data.get("bIsPluginExtension"):
                names.add(descriptors[0][: -len(".uplugin")])
            continue
        subdirs[:] = [d for d in subdirs if d.lower() != "content"]
    return names


def _write_zip(path: Path, members: dict[str, bytes]) -> Path:
    """Deterministic test archive: a fixed timestamp, so two writes of the same members are
    byte-identical. ZipFile.writestr(name, ...) stamps the CURRENT minute, and a test that
    pins a zip's sha256 and later rewrites it (the duplicate-candidate case) flaked whenever
    the two writes straddled a minute boundary in a long suite run."""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for name, data in members.items():
            info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            zf.writestr(info, data)
    return path


def _fsr_package(tmp: Path, name: str = "UE-FSR-9_9_9.zip") -> Path:
    pkg = "UE-FSR-9_9_9/FSR-580/"
    sdk = "FSR/Source/fidelityfx-sdk/Kits/FidelityFX/"
    return _write_zip(tmp / name, {
        pkg + "FSR/FSR.uplugin": json.dumps({"VersionName": "9.9.9"}).encode(),
        pkg + "FSR/Source/FFXShared/FFXShared.Build.cs": b"// build\n",
        pkg + "FSR/Source/FFXShared/Private/A.cpp": b"int a;\n",
        pkg + "FSR/Shaders/Private/x.usf": b"// shader\n",
        pkg + "FSR/Resources/Icon128.png": b"\x89PNG",
        pkg + "FSR/Binaries/Win64/UnrealEditor-FFXShared.dll": b"MZ prebuilt",
        pkg + "FSR/Intermediate/Build/x.obj": b"obj",
        pkg + sdk + "api/include/ffx_api.h": b"// header\n",
        pkg + sdk + "docs/license.md": b"binary redistribution notice\n",
        pkg + sdk + "docs/techniques/media/big.png": b"\x89PNG" * 100,
        pkg + sdk + "signedbin/amd_fidelityfx_upscaler_dx12.dll": b"MZ upscaler",
        pkg + sdk + "signedbin/amd_fidelityfx_loader_dx12.lib": b"!<arch> loader",
        pkg + "LICENSE.txt": b"MIT\n",
        pkg + "readme.md": b"# FSR\n",
        pkg + "5.8-LitReactiveShadingModel.patch": b"--- a\n+++ b\n",
        # A sibling engine version that must be ignored.
        "UE-FSR-9_9_9/FSR-570/FSR/FSR.uplugin": json.dumps({"VersionName": "old"}).encode(),
        "UE-FSR-9_9_9/FSR-580/FSRMovieRenderPipeline/X.uplugin": b"{}",
    })


class DisplayPathTests(unittest.TestCase):
    """The install log lines name where files went. That must never abort an install
    (it did: os.path.relpath raises when the target and the repo sit on different
    drives, which is any Windows box with %TEMP% on C: and the checkout elsewhere)."""

    def test_paths_under_the_repo_are_shown_relative(self) -> None:
        self.assertEqual(tpp._display_path(os.path.join(tpp.p.REPO, "ue", "x")),
                         os.path.join("ue", "x"))

    def test_paths_outside_the_repo_are_shown_absolute(self) -> None:
        outside = os.path.abspath(os.path.join(tpp.p.REPO, os.pardir, "elsewhere"))
        self.assertEqual(tpp._display_path(outside), outside)

    @unittest.skipUnless(sys.platform == "win32", "drive letters are a Windows notion")
    def test_a_target_on_another_drive_does_not_raise(self) -> None:
        drive = "Q:" if not tpp.p.REPO.upper().startswith("Q:") else "R:"
        target = drive + os.sep + "elsewhere"
        self.assertEqual(tpp._display_path(target), target)


class ZipTrimRulesTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="tpp-"))
        self.addCleanup(lambda: __import__("shutil").rmtree(self.tmp, ignore_errors=True))
        # Keep the installer's transactional staging inside the temp dir, not the repo.
        self._saved_staging = tpp._staging_root
        staging = self.tmp / "staging"
        staging.mkdir()
        tpp._staging_root = lambda: str(staging)
        self.addCleanup(lambda: setattr(tpp, "_staging_root", self._saved_staging))

    def test_output_prefixes_are_dropped_and_thirdparty_binaries_kept(self) -> None:
        zf_path = _write_zip(self.tmp / "nv.zip", {
            "Plugins/DLSS/DLSS.uplugin": b"{}",
            "Plugins/DLSS/Source/DLSS/DLSS.Build.cs": b"//",
            "Plugins/DLSS/Binaries/Win64/UnrealEditor-DLSS.dll": b"MZ",
            "Plugins/DLSS/Binaries/Win64/UnrealEditor-DLSS.pdb": b"pdb",
            "Plugins/DLSS/Intermediate/Build/x.obj": b"obj",
            "Plugins/DLSS/Binaries/ThirdParty/Win64/nvngx_dlss.dll": b"MZ ngx",
            "Plugins/DLSS/Binaries/ThirdParty/Win64/Development/nvngx_dlss.dll": b"MZ dev",
            "Plugins/DLSS/Source/ThirdParty/NGX/Lib/x64/nvsdk_ngx_d.lib": b"lib",
        })
        with zipfile.ZipFile(zf_path) as zf:
            rels = sorted(rel for _, rel in tpp.zip_subtree_members(
                zf, "Plugins/DLSS/", tpp._OUTPUT_PREFIXES))
        self.assertEqual(rels, [
            "Binaries/ThirdParty/Win64/Development/nvngx_dlss.dll",
            "Binaries/ThirdParty/Win64/nvngx_dlss.dll",
            "DLSS.uplugin",
            "Source/DLSS/DLSS.Build.cs",
            "Source/ThirdParty/NGX/Lib/x64/nvsdk_ngx_d.lib",
        ])

    def test_unsafe_member_paths_are_refused(self) -> None:
        # Every shape that could escape the destination, including the Windows-only ones
        # (drive-qualified and drive-relative names, backslashes) that os.path.join would
        # honour on the dev box even though the Linux CI runner would not.
        for bad in ("../../evil.txt", "a/../../evil.txt", "/abs/evil.txt", "//unc/share/evil.txt",
                    "C:/evil.txt", "c:evil.txt", "a\\b.txt", "a//b.txt", "./a.txt", "a/./b.txt"):
            with self.subTest(path=bad):
                self.assertTrue(tpp.is_unsafe_member_path(bad), bad)
        for ok in ("a.txt", "a/b.txt", "Binaries/ThirdParty/Win64/x.dll", "a.b/c-d_e.f"):
            with self.subTest(path=ok):
                self.assertFalse(tpp.is_unsafe_member_path(ok), ok)
        zf_path = _write_zip(self.tmp / "bad.zip", {"Plugins/X/../../evil.txt": b"x",
                                                    "Plugins/Y/C:/evil.txt": b"x"})
        with zipfile.ZipFile(zf_path) as zf:
            with self.assertRaises(RuntimeError):
                list(tpp.zip_subtree_members(zf, "Plugins/X/"))
            with self.assertRaises(RuntimeError):
                list(tpp.zip_subtree_members(zf, "Plugins/Y/"))

    def test_extraction_refuses_a_target_outside_the_destination(self) -> None:
        """Second line of defence: even a member the path filter let through must resolve
        beneath the destination. Fed a crafted (member, rel) pair directly."""
        zf_path = _write_zip(self.tmp / "x.zip", {"a.txt": b"x"})
        dest = self.tmp / "dest"
        with zipfile.ZipFile(zf_path) as zf:
            info = zf.infolist()[0]
            with self.assertRaises(RuntimeError):
                tpp.extract_members(zf, [(info, "../escaped.txt")], str(dest))
        self.assertFalse((self.tmp / "escaped.txt").exists())

    def test_fetch_fsr_verifies_each_file_and_replaces_a_bad_cache(self) -> None:
        """Per-file fetch: a cached file that no longer matches its pin is re-downloaded, a
        download that does not match its pin aborts before anything is installed, and a good
        set installs with AMD's notice beside it."""
        blobs = {"a.dll": b"MZ a", "b.lib": b"!<arch> b"}
        pins = [{"name": n, "sha256": hashlib.sha256(b).hexdigest(), "size": len(b)}
                for n, b in blobs.items()]
        entry = {"id": tpp.FSR_BINARIES_ID, "kind": "fetched-files", "version": "9",
                 "asset": "sdk-v9", "base_url": "https://amd.invalid/v9/", "files": pins,
                 "sha256": tpp.file_pins_digest(pins), "size": sum(len(b) for b in blobs.values())}
        cache, dest, notice = self.tmp / "cache", self.tmp / "signedbin", self.tmp / "NOTICE.md"
        notice.write_bytes(b"AMD notice\n")
        (cache / "sdk-v9").mkdir(parents=True)
        (cache / "sdk-v9" / "a.dll").write_bytes(b"MZ stale")
        served = dict(blobs)
        downloads = []

        def fake_download(url, target):
            downloads.append(url)
            Path(target).parent.mkdir(parents=True, exist_ok=True)
            Path(target).write_bytes(served[url.rsplit("/", 1)[1]])

        saved = (tpp.load_manifest, tpp.shared_cache_dir, tpp.FSR_SIGNEDBIN_DIR, tpp.FSR_NOTICE,
                 tpp.p.download)
        tpp.load_manifest = lambda: {"provisioned": [entry]}
        tpp.shared_cache_dir = lambda: str(cache)
        tpp.FSR_SIGNEDBIN_DIR, tpp.FSR_NOTICE = str(dest), str(notice)
        tpp.p.download = fake_download
        try:
            served["b.lib"] = b"tampered"
            with self.assertRaises(tpp.PinMismatch):
                tpp.fetch_fsr()
            self.assertFalse(dest.exists(), "nothing is installed from an unverified set")
            served["b.lib"] = blobs["b.lib"]
            self.assertTrue(tpp.fetch_fsr())
            self.assertEqual(sorted(os.listdir(dest)),
                             sorted(["NOTICE.md", "a.dll", "b.lib", tpp.STAMP_NAME]))
            self.assertEqual((dest / "a.dll").read_bytes(), blobs["a.dll"])
            self.assertTrue(tpp.is_installed(str(dest), entry))
            self.assertIn("https://amd.invalid/v9/a.dll", downloads, "stale cache re-fetched")
            downloads.clear()
            self.assertTrue(tpp.fetch_fsr())
            self.assertEqual(downloads, [], "an intact install is left alone")
        finally:
            (tpp.load_manifest, tpp.shared_cache_dir, tpp.FSR_SIGNEDBIN_DIR, tpp.FSR_NOTICE,
             tpp.p.download) = saved

    def test_stamp_detects_missing_or_altered_files(self) -> None:
        entry = {"id": "t", "version": "1", "sha256": "f" * 64}
        install = self.tmp / "install"
        install.mkdir()
        (install / "a.dll").write_bytes(b"MZ a")
        (install / "sub").mkdir()
        (install / "sub" / "b.lib").write_bytes(b"lib b")
        tpp.write_stamp(str(install), entry)
        self.assertTrue(tpp.is_installed(str(install), entry))
        # A different manifest pin reads as not installed.
        self.assertFalse(tpp.is_installed(str(install), dict(entry, sha256="e" * 64)))
        # An altered file reads as not installed.
        (install / "a.dll").write_bytes(b"MZ tampered")
        self.assertFalse(tpp.is_installed(str(install), entry))
        (install / "a.dll").write_bytes(b"MZ a")
        self.assertTrue(tpp.is_installed(str(install), entry))
        # A deleted file reads as not installed.
        (install / "sub" / "b.lib").unlink()
        self.assertFalse(tpp.is_installed(str(install), entry))
        # A legacy stamp with no file list never counts as installed.
        (install / tpp.STAMP_NAME).write_text(json.dumps({"id": "t", "sha256": "f" * 64}))
        self.assertFalse(tpp.is_installed(str(install), entry))

    def test_stale_cache_is_replaced_by_a_verified_package(self) -> None:
        good = self.tmp / "good.zip"
        good.write_bytes(b"PK good package")
        digest = hashlib.sha256(good.read_bytes()).hexdigest()
        entry = {"id": "t", "asset": "pkg.zip", "sha256": digest, "size": good.stat().st_size}
        cache_dir = self.tmp / "cache"
        cache_dir.mkdir()
        stale = cache_dir / "pkg.zip"
        stale.write_bytes(b"PK stale or truncated")
        original = tpp.shared_cache_dir
        tpp.shared_cache_dir = lambda: str(cache_dir)
        try:
            tpp._refresh_cache(str(good), entry)
            self.assertEqual(stale.read_bytes(), b"PK good package")
            self.assertFalse((cache_dir / "pkg.zip.partial").exists())
            # A cache that already matches is left alone (same bytes either way).
            tpp._refresh_cache(str(good), entry)
            self.assertEqual(stale.read_bytes(), b"PK good package")
        finally:
            tpp.shared_cache_dir = original

    def test_vendor_fsr_preserves_build_output_and_fetched_dlls(self) -> None:
        """A re-vendor must not wipe the machine-local Binaries/Intermediate (the editor
        cannot load the plugin without them until the next build) or the fetched signedbin."""
        pkg = _fsr_package(self.tmp)
        amd = self.tmp / "AMD"
        fsr = amd / "FSR"
        for rel, data in {
            "Binaries/Win64/UnrealEditor-FFXShared-Win64-DebugGame.dll": b"MZ built",
            "Intermediate/Build/x.obj": b"obj",
            tpp.FSR_SIGNEDBIN_REL + "/amd_fidelityfx_upscaler_dx12.dll": b"MZ fetched",
            tpp.FSR_SIGNEDBIN_REL + "/" + tpp.STAMP_NAME: b"{}",
            "Source/Stale/Old.cpp": b"gone next vendor\n",
        }.items():
            target = fsr.joinpath(*rel.split("/"))
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        saved = (tpp.FSR_DIR, tpp.AMD_DIR)
        tpp.FSR_DIR, tpp.AMD_DIR = str(fsr), str(amd)
        try:
            tpp.vendor_fsr(str(pkg))
        finally:
            tpp.FSR_DIR, tpp.AMD_DIR = saved
        self.assertTrue((fsr / "Binaries/Win64/UnrealEditor-FFXShared-Win64-DebugGame.dll").is_file())
        self.assertTrue((fsr / "Intermediate/Build/x.obj").is_file())
        self.assertTrue(fsr.joinpath(*tpp.FSR_SIGNEDBIN_REL.split("/"), "amd_fidelityfx_upscaler_dx12.dll").is_file())
        self.assertFalse((fsr / "Source/Stale").exists(), "stale vendored files are removed")
        self.assertTrue((fsr / "FSR.uplugin").is_file())
        self.assertTrue((fsr / "Source/FFXShared/Private/A.cpp").is_file())
        self.assertTrue((fsr / "Source/fidelityfx-sdk/LICENSE-FidelityFX-SDK.md").is_file())
        self.assertTrue((amd / "5.8-LitReactiveShadingModel.patch").is_file())
        self.assertFalse((fsr / "Source/fidelityfx-sdk/Kits/FidelityFX/docs").exists())

    def test_clean_install_drops_files_a_newer_pin_no_longer_names(self) -> None:
        dest = self.tmp / "signedbin"

        def files(tag: str, members: dict[str, bytes]) -> list[str]:
            (self.tmp / tag).mkdir()
            for name, data in members.items():
                (self.tmp / tag / name).write_bytes(data)
            return [str(self.tmp / tag / name) for name in members]

        v1 = files("v1", {"a.dll": b"MZ a1", "old.dll": b"MZ old", "LICENSE.md": b"n"})
        v2 = files("v2", {"a.dll": b"MZ a2", "LICENSE.md": b"n"})
        e1 = {"id": "t", "version": "1", "sha256": "1" * 64}
        e2 = {"id": "t", "version": "2", "sha256": "2" * 64}
        self.assertEqual(tpp.install_files_clean(v1, str(dest), e1), 3)
        self.assertTrue((dest / "old.dll").is_file())
        self.assertTrue(tpp.is_installed(str(dest), e1))
        self.assertEqual(tpp.install_files_clean(v2, str(dest), e2), 2)
        self.assertFalse((dest / "old.dll").exists(), "stale file must not survive the upgrade")
        self.assertEqual((dest / "a.dll").read_bytes(), b"MZ a2")
        self.assertTrue(tpp.is_installed(str(dest), e2))
        self.assertFalse(tpp.is_installed(str(dest), e1))
        self.assertEqual(os.listdir(tpp._staging_root()), [], "no staging leftovers")
        stamp = json.loads((dest / tpp.STAMP_NAME).read_text())
        self.assertEqual(sorted(stamp["files"]), ["LICENSE.md", "a.dll"])

    def test_nvidia_install_is_transactional_and_replaces_the_whole_folder(self) -> None:
        def package(name: str, extra: dict | None = None, marker: bytes = b"v1") -> Path:
            members = {}
            for plugin in tpp.NVIDIA_PLUGINS:
                members[f"Plugins/{plugin}/{plugin}.uplugin"] = b"{}"
                members[f"Plugins/{plugin}/Source/{plugin}/{plugin}.Build.cs"] = marker
                members[f"Plugins/{plugin}/Binaries/Win64/UnrealEditor-{plugin}.dll"] = b"MZ"
            members["Plugins/DLSS/Binaries/ThirdParty/Win64/nvngx_dlss.dll"] = b"MZ ngx"
            members["Plugins/StreamlineDeepDVC/StreamlineDeepDVC.uplugin"] = b"{}"
            members.update(extra or {})
            return _write_zip(self.tmp / name, members)

        dest = self.tmp / "NVIDIA"
        entry = {"id": "nv", "version": "1", "sha256": "1" * 64}
        # A stale plugin from an earlier, wider install must not survive.
        (dest / "StreamlineDeepDVC").mkdir(parents=True)
        (dest / "StreamlineDeepDVC" / "StreamlineDeepDVC.uplugin").write_bytes(b"{}")
        total = tpp.install_nvidia_tree(str(package("v1.zip")), str(dest), entry)
        self.assertEqual(sorted(os.listdir(dest)), sorted([tpp.STAMP_NAME, *tpp.NVIDIA_PLUGINS]))
        self.assertFalse((dest / "StreamlineDeepDVC").exists())
        self.assertTrue((dest / "DLSS/Binaries/ThirdParty/Win64/nvngx_dlss.dll").is_file())
        self.assertFalse((dest / "DLSS/Binaries/Win64").exists(), "prebuilt output is dropped")
        self.assertEqual(total, len(tpp.NVIDIA_PLUGINS) * 2 + 1)
        self.assertTrue(tpp.is_installed(str(dest), entry))
        # A package that fails validation (unsafe member) leaves the working install intact.
        bad = package("bad.zip", extra={"Plugins/DLSS/Source/../../escape.txt": b"x"}, marker=b"v2")
        with self.assertRaises(RuntimeError):
            tpp.install_nvidia_tree(str(bad), str(dest), dict(entry, sha256="2" * 64))
        self.assertTrue(tpp.is_installed(str(dest), entry))
        self.assertEqual((dest / "DLSS/Source/DLSS/DLSS.Build.cs").read_bytes(), b"v1")
        # A package missing one of the five plugins is refused before anything is touched.
        with zipfile.ZipFile(package("short.zip", marker=b"v3")) as src:
            keep = {n: src.read(n) for n in src.namelist() if not n.startswith("Plugins/StreamlineReflex/")}
        with self.assertRaises(RuntimeError):
            tpp.install_nvidia_tree(str(_write_zip(self.tmp / "short2.zip", keep)), str(dest), entry)
        self.assertTrue(tpp.is_installed(str(dest), entry))
        self.assertEqual(os.listdir(tpp._staging_root()), [], "no staging leftovers")

    def test_discovered_bad_nvidia_zip_warns_instead_of_aborting(self) -> None:
        """A partial or wrong-release zip that provisioning merely FOUND (Downloads, env var,
        cache) must not sink the bootstrap: NVIDIA is optional. An explicitly named zip is
        the developer's statement and stays a hard error."""
        asset = "2026.07.21_UE5.8_DLSS4.5Plugin_v8.7.2.zip"
        # A GOOD package (the real plugin layout, minimal) and its pin.
        good_members = {}
        for plugin in tpp.NVIDIA_PLUGINS:
            good_members[f"Plugins/{plugin}/{plugin}.uplugin"] = b"{}"
            good_members[f"Plugins/{plugin}/Source/{plugin}/{plugin}.Build.cs"] = b"//"
        downloads = self.tmp / "Downloads"
        downloads.mkdir()
        good = _write_zip(downloads / asset, good_members)
        digest = hashlib.sha256(good.read_bytes()).hexdigest()
        entry = {"id": tpp.NVIDIA_ID, "version": "v", "upstream": "u", "asset": asset,
                 "sha256": digest, "size": good.stat().st_size, "install_dir": "x"}
        # A BAD copy (partial download) in the shared cache, which is searched BEFORE Downloads.
        cache = self.tmp / "cache"
        cache.mkdir()
        bad = cache / asset
        bad.write_bytes(b"PK partial download")
        saved = (tpp.load_manifest, tpp.NVIDIA_DIR, tpp.shared_cache_dir, tpp._refresh_cache,
                 os.environ.get("USERPROFILE"), os.environ.get("MATTEKAR_NVIDIA_DLSS_ZIP"))
        tpp.load_manifest = lambda: {"provisioned": [entry]}
        tpp.NVIDIA_DIR = str(self.tmp / "NVIDIA")
        tpp.shared_cache_dir = lambda: str(cache)
        tpp._refresh_cache = lambda z, e: None
        os.environ["USERPROFILE"] = str(self.tmp)
        os.environ.pop("MATTEKAR_NVIDIA_DLSS_ZIP", None)
        try:
            # Discovered: the bad cache copy is rejected AND removed, the good Downloads copy
            # is installed, no exception, True.
            self.assertTrue(tpp.provision(nvidia_zip=None, skip_fsr=True))
            self.assertFalse(bad.exists(), "a bad shared-cache copy must not shadow Downloads")
            self.assertTrue(tpp.is_installed(tpp.NVIDIA_DIR, entry))
            # Nothing discoverable and nothing installed: False after the help text.
            good.unlink()
            __import__("shutil").rmtree(tpp.NVIDIA_DIR)
            self.assertFalse(tpp.provision(nvidia_zip=None, skip_fsr=True))
            # Only a bad copy discoverable: rejected, False, no exception.
            bad.write_bytes(b"PK partial download")
            self.assertFalse(tpp.provision(nvidia_zip=None, skip_fsr=True))
            # The env var pointing AT the bad cache copy must not make it a duplicate
            # candidate that is re-tried after its deletion: the good Downloads copy wins.
            bad.write_bytes(b"PK partial download")
            good = _write_zip(downloads / asset, good_members)
            os.environ["MATTEKAR_NVIDIA_DLSS_ZIP"] = str(bad)
            self.assertEqual(len(tpp.nvidia_zip_candidates(None, entry)), 2)
            self.assertTrue(tpp.provision(nvidia_zip=None, skip_fsr=True))
            self.assertFalse(bad.exists())
            os.environ.pop("MATTEKAR_NVIDIA_DLSS_ZIP", None)
            good.unlink()
            __import__("shutil").rmtree(tpp.NVIDIA_DIR)
            # Explicit: the mismatch propagates (the developer named the file), and a typo'd
            # path is an error even when the plugins are already installed.
            bad.write_bytes(b"PK partial download")
            with self.assertRaises(tpp.PinMismatch):
                tpp.provision(nvidia_zip=str(bad), skip_fsr=True)
            with self.assertRaises(RuntimeError):
                tpp.provision(nvidia_zip=str(self.tmp / "missing.zip"), skip_fsr=True)
            good = _write_zip(downloads / asset, good_members)
            self.assertTrue(tpp.provision(nvidia_zip=None, skip_fsr=True))
            with self.assertRaises(RuntimeError):
                tpp.provision(nvidia_zip=str(self.tmp / "missing.zip"), skip_fsr=True)
            good.unlink()
            __import__("shutil").rmtree(tpp.NVIDIA_DIR)
            # A candidate that cannot be read (delete-pending / locked) is skipped, not fatal.
            locked = cache / asset
            locked.write_bytes(b"PK whatever")
            good = _write_zip(downloads / asset, good_members)
            real_verify = tpp.verify_file

            def verify_or_lock(path, e):
                if os.path.realpath(path) == os.path.realpath(str(locked)):
                    raise PermissionError("delete pending")
                return real_verify(path, e)
            tpp.verify_file = verify_or_lock
            try:
                self.assertTrue(tpp.provision(nvidia_zip=None, skip_fsr=True))
            finally:
                tpp.verify_file = real_verify
            locked.unlink()
            __import__("shutil").rmtree(tpp.NVIDIA_DIR)
            # An INSTALL failure (environment) is not a package rejection: it propagates.
            good = _write_zip(downloads / asset, good_members)

            def boom(*_a, **_k):
                raise PermissionError("nvngx_dlss.dll is in use")
            tpp._refresh_cache = boom
            with self.assertRaises(OSError):
                tpp.provision(nvidia_zip=None, skip_fsr=True)
        finally:
            (tpp.load_manifest, tpp.NVIDIA_DIR, tpp.shared_cache_dir, tpp._refresh_cache,
             profile, env_zip) = saved
            if profile is None:
                os.environ.pop("USERPROFILE", None)
            else:
                os.environ["USERPROFILE"] = profile
            if env_zip is None:
                os.environ.pop("MATTEKAR_NVIDIA_DLSS_ZIP", None)
            else:
                os.environ["MATTEKAR_NVIDIA_DLSS_ZIP"] = env_zip

    def test_non_object_stamp_reads_as_not_installed(self) -> None:
        d = self.tmp / "inst"
        d.mkdir()
        for raw in (b"[]", b"42", b'"x"', b"null", b"not json"):
            (d / tpp.STAMP_NAME).write_bytes(raw)
            self.assertIsNone(tpp.read_stamp(str(d)), raw)
            self.assertFalse(tpp.is_installed(str(d), {"sha256": "0" * 64}), raw)

    def test_missing_nvidia_help_qualifies_the_licence(self) -> None:
        text = tpp.nvidia_help({"version": "v", "upstream": "u", "asset": "a", "sha256": "s", "size": 1})
        self.assertNotIn("IS permitted", text)
        for needle in ("object-code", "subject to its distribution requirements",
                       "not legal advice", "release checklist"):
            self.assertIn(needle, text, needle)

    def test_failed_vendor_leaves_the_existing_tree_intact(self) -> None:
        """An archive that fails validation (unsafe member, missing extra, corrupt member)
        must be rejected BEFORE the tracked tree is cleared."""
        amd = self.tmp / "AMD"
        fsr = amd / "FSR"
        (fsr / "Source").mkdir(parents=True)
        (fsr / "FSR.uplugin").write_bytes(b"{}")
        (fsr / "Source" / "Keep.cpp").write_bytes(b"int keep;\n")
        pkg = "UE-FSR-9_9_9/FSR-580/"
        bad_zips = {
            # unsafe member path
            "unsafe.zip": {pkg + "FSR/FSR.uplugin": b"{}", pkg + "FSR/Source/../../x.cpp": b"x"},
            # a required extra is missing (no LICENSE.txt / readme / patch / notice)
            "noextras.zip": {pkg + "FSR/FSR.uplugin": b"{}", pkg + "FSR/Source/A.cpp": b"a"},
            # not an FSR package at all
            "foreign.zip": {"whatever/readme.md": b"x"},
        }
        saved = (tpp.FSR_DIR, tpp.AMD_DIR)
        tpp.FSR_DIR, tpp.AMD_DIR = str(fsr), str(amd)
        try:
            for name, members in bad_zips.items():
                with self.subTest(archive=name):
                    with self.assertRaises((RuntimeError, KeyError)):
                        tpp.vendor_fsr(str(_write_zip(self.tmp / name, members)))
                    self.assertEqual((fsr / "Source" / "Keep.cpp").read_bytes(), b"int keep;\n")
                    self.assertTrue((fsr / "FSR.uplugin").is_file())
        finally:
            tpp.FSR_DIR, tpp.AMD_DIR = saved

    def test_vendored_text_files_are_written_with_lf(self) -> None:
        pkg = self.tmp / "crlf.zip"
        # A real PNG header: signature (which itself contains CRLF) then the IHDR chunk length,
        # whose zero bytes are what marks the file as binary.
        png = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x80"
        _write_zip(pkg, {"P/Source/a.cpp": b"int a;\r\nint b;\r\n", "P/Resources/i.png": png})
        dest = self.tmp / "out"
        with zipfile.ZipFile(pkg) as zf:
            tpp.extract_members(zf, tpp.zip_subtree_members(zf, "P/"), str(dest), normalize_text_eol=True)
        self.assertEqual((dest / "Source" / "a.cpp").read_bytes(), b"int a;\nint b;\n")
        # Binary files (any NUL byte) are untouched, the CRLF inside the PNG signature included.
        self.assertEqual((dest / "Resources" / "i.png").read_bytes(), png)

    def test_fsr_package_root_picks_the_5_8_folder(self) -> None:
        with zipfile.ZipFile(_fsr_package(self.tmp)) as zf:
            self.assertEqual(tpp._fsr_package_root(zf), "UE-FSR-9_9_9/FSR-580/")

    def test_fsr_package_root_rejects_a_foreign_zip(self) -> None:
        zf_path = _write_zip(self.tmp / "other.zip", {"a/b.txt": b"x"})
        with zipfile.ZipFile(zf_path) as zf:
            with self.assertRaises(RuntimeError):
                tpp._fsr_package_root(zf)

    def test_vendor_trim_drops_output_docs_and_signedbin(self) -> None:
        pkg = _fsr_package(self.tmp)
        with zipfile.ZipFile(pkg) as zf:
            rels = sorted(rel for _, rel in tpp.zip_subtree_members(
                zf, "UE-FSR-9_9_9/FSR-580/FSR/",
                tpp._OUTPUT_PREFIXES + (tpp._FSR_DOCS_PREFIX, tpp.FSR_SIGNEDBIN_REL + "/")))
        self.assertEqual(rels, [
            "FSR.uplugin",
            "Resources/Icon128.png",
            "Shaders/Private/x.usf",
            "Source/FFXShared/FFXShared.Build.cs",
            "Source/FFXShared/Private/A.cpp",
            "Source/fidelityfx-sdk/Kits/FidelityFX/api/include/ffx_api.h",
        ])


class ProvisioningContractTests(unittest.TestCase):
    """The repository state provisioning depends on, checked through git and as mirrors
    between the hand-maintained copies (installer, manifest, .uproject, plugin descriptors)."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.project = json.loads(UPROJECT.read_text(encoding="utf-8"))
        cls.plugins = {p["Name"]: p for p in cls.project["Plugins"]}
        cls.manifest = json.loads(MANIFEST.read_text(encoding="ascii"))
        cls.provisioned = {e["id"]: e for e in cls.manifest["provisioned"]}

    def test_uproject_references_match_what_the_installer_provides(self) -> None:
        # Developer-supplied (the installer's NVIDIA set, as the manifest also records it) is
        # exactly what the .uproject marks Optional, so a clone without the package loads; the
        # vendored plugins (every tracked .uplugin under third_party) are required references.
        installed = set(tpp.NVIDIA_PLUGINS)
        self.assertEqual(set(self.provisioned[tpp.NVIDIA_ID]["plugins"]), installed)
        optional = {name for name, ref in self.plugins.items() if ref.get("Optional") is True}
        self.assertEqual(optional, installed)
        vendored = {Path(path).stem
                    for path in _git("ls-files", "ue/Plugins/third_party/*.uplugin").split()}
        self.assertTrue(vendored, "no vendored plugin descriptor is tracked")
        for name in installed | vendored:
            with self.subTest(plugin=name):
                self.assertIn(name, self.plugins)
                self.assertTrue(self.plugins[name].get("Enabled"))
        self.assertEqual({name for name in vendored if self.plugins[name].get("Optional") is True},
                         set())

    def test_references_read_the_way_the_editor_reads_them(self) -> None:
        # FPluginReferenceDescriptor::Read rejects a reference without a bool Enabled, and
        # reads Optional only as a bool (anything else leaves it false, i.e. required) -- so
        # the Optional checks here classify with `is True` and a non-bool value fails. Every
        # raw entry is read, and names are unique, so the by-name view the other checks use
        # cannot hide one.
        references = self.project["Plugins"]
        for index, ref in enumerate(references):
            with self.subTest(reference=ref.get("Name", index)):
                self.assertIsInstance(ref.get("Name"), str)
                self.assertIsInstance(ref.get("Enabled"), bool)
                self.assertIsInstance(ref.get("Optional", False), bool)
        self.assertEqual(len(self.plugins), len(references), "duplicate plugin reference names")

    def test_required_references_resolve_without_the_nvidia_package(self) -> None:
        # What a clone with no NVIDIA package can load: every enabled, non-Optional reference
        # must name a plugin the editor discovers under the project or engine plugin roots,
        # with the NVIDIA folder left out. An NVIDIA plugin referenced without Optional (the
        # installer's or not) fails here. Needs the engine checkout.
        engine_plugins = ROOT / "engine" / "Engine" / "Plugins"
        if not engine_plugins.is_dir():
            self.skipTest("engine checkout not present")
        # Project plugins count only when tracked: a local, untracked one is not in a clone.
        tracked = {Path(path).stem for path in _git("ls-files", "ue/Plugins/*.uplugin").split()}
        project = _discoverable_plugins(Path(tpp.THIRD_PARTY).parent, exclude=Path(tpp.NVIDIA_DIR))
        available = (project & tracked) | _discoverable_plugins(engine_plugins)
        required = {name for name, ref in self.plugins.items()
                    if ref.get("Enabled") is True and ref.get("Optional") is not True}
        self.assertEqual(required - available, set(), "required references nothing provides")

    def test_uproject_references_agree_with_the_plugin_descriptors(self) -> None:
        # The editor compares these reference fields with the plugin's own descriptor and nags
        # "project requires update" on every launch when they differ. An empty descriptor value
        # and an absent reference key are the same thing to it.
        descriptors = {path.stem: path for path in Path(tpp.THIRD_PARTY).glob("*/*/*.uplugin")}
        self.assertIn("FSR", descriptors, "the vendored FSR descriptor is missing")
        for name, path in descriptors.items():
            if name not in self.plugins:
                continue
            with self.subTest(plugin=name):
                descriptor = json.loads(path.read_text(encoding="utf-8-sig"))
                for field in ("MarketplaceURL", "SupportedTargetPlatforms"):
                    self.assertEqual(self.plugins[name].get(field) or None,
                                     descriptor.get(field) or None, field)

    def test_manifest_entries_agree_with_the_installer(self) -> None:
        source = self.provisioned[tpp.FSR_SOURCE_ID]
        binaries = self.provisioned[tpp.FSR_BINARIES_ID]
        nvidia = self.provisioned[tpp.NVIDIA_ID]
        for entry, path in ((source, tpp.FSR_DIR), (binaries, tpp.FSR_SIGNEDBIN_DIR),
                            (nvidia, tpp.NVIDIA_DIR)):
            with self.subTest(entry=entry["id"]):
                self.assertEqual(entry["install_dir"], _rel(path))
        # Fetched from AMD's own FidelityFX SDK repository, and the entry digest is the one the
        # installer computes over the per-file pins.
        self.assertTrue(binaries["base_url"].startswith(tpp.FSR_SDK_RAW), binaries["base_url"])
        self.assertEqual(binaries["sha256"], tpp.file_pins_digest(binaries["files"]))
        # The fetched DLLs belong to the same plugin release as the tracked tree.
        self.assertEqual(source["version"], binaries["version"])
        # fetch_fsr installs AMD's redistribution notice from the tracked tree beside the DLLs.
        self.assertEqual(_git("ls-files", _rel(tpp.FSR_NOTICE)).strip(), _rel(tpp.FSR_NOTICE))

    def test_installed_and_staged_files_are_ignored_and_never_tracked(self) -> None:
        # Everything the installers write -- final trees, stamps, and the same trees while they
        # sit in staging (and staging's ".old" swap-out) -- is ignored by git's own rules
        # (--no-index: as if nothing were tracked), while the vendored FSR source they install
        # beside stays trackable. The paths come from running the real installers into a temp
        # dir, so a layout change in the installer is probed as it now is.
        written = []
        for dest, rels in ((tpp.NVIDIA_DIR, self._installed_nvidia_files()),
                           (tpp.FSR_SIGNEDBIN_DIR, self._installed_signedbin_files())):
            staged = Path(tpp._staging_root(), Path(dest).name)
            for tree in (Path(dest), staged, Path(f"{staged}.old")):
                written += [_rel(tree / rel) for rel in rels]
        vendored = [_rel(Path(tpp.FSR_DIR, "FSR.uplugin")), _rel(tpp.FSR_NOTICE)]
        ignored = set(_git("check-ignore", "--no-index", *written, *vendored, check=False).split())
        self.assertEqual(set(written) - ignored, set(), "installer output git would pick up")
        self.assertEqual(set(vendored) & ignored, set(), "vendored source git would drop")
        self.assertEqual(_git("ls-files", _rel(tpp.NVIDIA_DIR)).strip(), "",
                         "nothing from the NVIDIA package may ever be committed")
        # Staging stays outside ue/Plugins: the engine mounts any .uplugin it finds there, so a
        # half-built tree would load as a duplicate plugin.
        plugins_root = Path(tpp.THIRD_PARTY).parent.resolve()
        staging = Path(tpp._staging_root()).resolve()
        self.assertFalse(staging == plugins_root or plugins_root in staging.parents, staging)

    def _run_installer_in_temp(self, install) -> list[str]:
        """Run an installer into a temp dest with temp staging; return the files it wrote,
        relative to its dest."""
        tmp = Path(tempfile.mkdtemp(prefix="tpp-layout-"))
        self.addCleanup(lambda: __import__("shutil").rmtree(tmp, ignore_errors=True))
        saved = tpp._staging_root
        (tmp / "staging").mkdir()
        tpp._staging_root = lambda: str(tmp / "staging")
        try:
            dest = install(tmp)
        finally:
            tpp._staging_root = saved
        return [path.relative_to(dest).as_posix() for path in dest.rglob("*") if path.is_file()]

    def _installed_nvidia_files(self) -> list[str]:
        def install(tmp: Path) -> Path:
            members = {}
            for plugin in tpp.NVIDIA_PLUGINS:
                members[f"Plugins/{plugin}/{plugin}.uplugin"] = b"{}"
                members[f"Plugins/{plugin}/Source/{plugin}/Private/{plugin}.cpp"] = b"//"
                members[f"Plugins/{plugin}/Binaries/ThirdParty/Win64/{plugin}.dll"] = b"MZ"
                members[f"Plugins/{plugin}/Config/Base{plugin}.ini"] = b"[x]"
            dest = tmp / "NVIDIA"
            tpp.install_nvidia_tree(str(_write_zip(tmp / "nv.zip", members)), str(dest),
                                    {"id": "nv", "version": "1", "sha256": "1" * 64})
            return dest
        return self._run_installer_in_temp(install)

    def _installed_signedbin_files(self) -> list[str]:
        def install(tmp: Path) -> Path:
            fetched = []
            for pin in self.provisioned[tpp.FSR_BINARIES_ID]["files"]:
                path = tmp / pin["name"]
                path.write_bytes(b"MZ")
                fetched.append(str(path))
            dest = tmp / "signedbin"
            tpp.install_files_clean(fetched + [tpp.FSR_NOTICE], str(dest),
                                    {"id": "fsr", "version": "1", "sha256": "1" * 64})
            return dest
        return self._run_installer_in_temp(install)

    def test_vendored_tree_is_exempt_from_whitespace_rules(self) -> None:
        # Vendor text keeps its upstream whitespace and is not counted as project code.
        path = _rel(Path(tpp.FSR_DIR, "FSR.uplugin"))
        attrs = dict(line.split(": ")[1:] for line in
                     _git("check-attr", "whitespace", "linguist-vendored", "--", path).splitlines())
        self.assertEqual(attrs, {"whitespace": "unset", "linguist-vendored": "set"})

    def test_tracked_fsr_tree_carries_no_output_or_binaries(self) -> None:
        tracked = subprocess.run(
            ["git", "-C", str(ROOT), "ls-files", "ue/Plugins/third_party/AMD"],
            capture_output=True, text=True, check=True).stdout.split()
        if not tracked:
            self.skipTest("AMD/FSR tree not yet staged in this checkout")
        self.assertIn("ue/Plugins/third_party/AMD/FSR/FSR.uplugin", tracked)
        self.assertIn("ue/Plugins/third_party/AMD/FSR/LICENSE.txt", tracked)
        self.assertIn("ue/Plugins/third_party/AMD/FSR/Source/fidelityfx-sdk/"
                      "LICENSE-FidelityFX-SDK.md", tracked)
        for path in tracked:
            lower = path.lower()
            self.assertNotIn("/binaries/", lower, path)
            self.assertNotIn("/intermediate/", lower, path)
            self.assertNotIn("/kits/fidelityfx/docs/", lower, path)
            self.assertNotIn("/signedbin/", lower, path)
            self.assertFalse(lower.endswith((".dll", ".lib", ".pdb", ".exe")), path)

    def test_missing_nvidia_help_is_complete_for_a_developer_or_their_agent(self) -> None:
        help_text = tpp.nvidia_help(self.provisioned[tpp.NVIDIA_ID])
        for needle in ("EULA", "developer.nvidia.com", "sha256", "install-nvidia --nvidia-zip",
                       "setup.bat --nvidia-zip", "MATTEKAR_NVIDIA_DLSS_ZIP",
                       "ue/Plugins/third_party/NVIDIA/", "never commit"):
            self.assertIn(needle, help_text, needle)
        self.assertTrue(all(ord(ch) < 128 for ch in help_text))

if __name__ == "__main__":
    unittest.main()
