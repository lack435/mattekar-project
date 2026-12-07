"""Third-party rendering plugins: vendor, fetch, install, and pin (ADR 0042, issue #1147).

The vendor upscaler / latency / frame-generation plugins the client can use come from two
licensors with two different licences, so they reach a checkout by two different routes:

  AMD FSR (upscaling + frame generation)  MIT plugin source, binary-redistributable SDK DLLs
    * the plugin SOURCE is vendored in git under ue/Plugins/third_party/AMD/FSR (trimmed:
      no prebuilt Binaries/, no Intermediate/, no SDK documentation media);
    * the signed FidelityFX DLLs (~83 MB) are NOT in git: AMD commits the very same files to
      its FidelityFX SDK repository (Kits/FidelityFX/signedbin at a release tag), so
      `fetch-fsr` downloads each one from there, verifies it against its per-file pin in
      tools/vendored-binaries.json, and installs them with AMD's redistribution notice.

  NVIDIA DLSS / Streamline (DLSS SR, DLSS-FG, Reflex)  NVIDIA RTX SDK EULA
    * the EULA permits shipping the runtime DLLs inside the game, but forbids redistributing
      the plugin source or SDK in source form or under redistributable terms. This repo will
      be public, so NOTHING from that package is committed or rehosted. Every developer who
      wants DLSS in their build downloads the package from NVIDIA under their own EULA
      acceptance and points `install-nvidia` (or `setup.bat --nvidia-zip`) at the zip. The
      zip's hash is pinned in the manifest so everyone builds the same plugin version; the
      plugins install into ue/Plugins/third_party/NVIDIA/ (gitignored) and the .uproject
      references them as Optional, so a clone without them still builds and runs (FSR/TSR).

Usage (repo-relative paths are fine from any cwd):

  py tools/third_party_plugins.py status                      what is installed / missing
  py tools/third_party_plugins.py provision [--nvidia-zip Z]  bootstrap step: fetch FSR
                                                               DLLs, install NVIDIA if a zip
                                                               is given/found, warn if not
  py tools/third_party_plugins.py fetch-fsr [--force]         just the FSR signed DLLs
  py tools/third_party_plugins.py install-nvidia --nvidia-zip Z
  py tools/third_party_plugins.py vendor-fsr --fsr-zip UE-FSR-x_y_z.zip
                                                               (maintainer) rewrite the
                                                               tracked AMD/FSR tree from an
                                                               upstream package
  py tools/third_party_plugins.py pin-fsr <sdk-tag> --fsr-zip UE-FSR-x_y_z.zip
                                                               (maintainer) pin the signed
                                                               DLLs at an SDK tag, after
                                                               checking they are byte-identical
                                                               to the plugin package's own
  py tools/third_party_plugins.py pin <id> <file>             (maintainer) write a file's
                                                               sha256/size into the manifest
                                                               entry <id>

The NVIDIA zip is looked for, in order: --nvidia-zip, $MATTEKAR_NVIDIA_DLSS_ZIP, the shared
cache (<primary checkout>/dist/third_party/), and %USERPROFILE%\\Downloads. Stdlib only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _provision as p  # noqa: E402

# The repo's one JSON writer: a killed run leaves the old file or the new one, never a torn
# manifest or stamp (the harness's writer guard rejects any other json.dump in tools/).
sys.path.insert(0, os.path.join(p.REPO, "ue", "Tools"))
from manifest_io import write_json_atomic  # noqa: E402
# The one definition of a 'fetched-files' entry's identity (the manifest checker's).
from check_vendored_binaries import file_pins_digest  # noqa: E402

MANIFEST_REL = os.path.join("tools", "vendored-binaries.json")
THIRD_PARTY_REL = os.path.join("ue", "Plugins", "third_party")
THIRD_PARTY = os.path.join(p.REPO, THIRD_PARTY_REL)
AMD_DIR = os.path.join(THIRD_PARTY, "AMD")
FSR_DIR = os.path.join(AMD_DIR, "FSR")
FSR_SIGNEDBIN_REL = "Source/fidelityfx-sdk/Kits/FidelityFX/signedbin"
FSR_SIGNEDBIN_DIR = os.path.join(FSR_DIR, *FSR_SIGNEDBIN_REL.split("/"))
# AMD's binary-redistribution notice (tracked, from the vendored package); it is installed
# beside the fetched DLLs because the licence requires it to accompany them.
FSR_NOTICE = os.path.join(FSR_DIR, "Source", "fidelityfx-sdk", "LICENSE-FidelityFX-SDK.md")
# Where AMD publishes the signed DLLs: its FidelityFX SDK repository, per release tag.
FSR_SDK_RAW = "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/"
FSR_SDK_TREE = "https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/"
NVIDIA_DIR = os.path.join(THIRD_PARTY, "NVIDIA")
STAMP_NAME = ".provisioned.json"

# Manifest ids (tools/vendored-binaries.json, "provisioned" list).
FSR_SOURCE_ID = "amd-fsr-plugin-source"
FSR_BINARIES_ID = "amd-fsr-fidelityfx-signedbin"
NVIDIA_ID = "nvidia-dlss-streamline-plugins"

# The NVIDIA plugins we install from the package. Not installed on purpose: NIS (a spatial
# upscaler nobody asked for), StreamlineDeepDVC (a colour filter), DLSSMoviePipelineSupport,
# and the deprecated "Streamline" umbrella plugin (it would enable DeepDVC).
NVIDIA_PLUGINS = ("DLSS", "StreamlineNGXCommon", "StreamlineCore",
                  "StreamlineReflex", "StreamlineDLSSG")

# Plugin subtrees that are build output: UBT regenerates them from Source/ for our engine
# fork, and a stale prebuilt set from stock 5.8 would only confuse it. Binaries/ThirdParty
# (the redistributable runtime DLLs the plugins load) is NOT output and is kept.
_OUTPUT_PREFIXES = ("Binaries/Win64/", "Intermediate/")
# FSR-only: the SDK's documentation images (~76 MB) that nothing builds against.
_FSR_DOCS_PREFIX = "Source/fidelityfx-sdk/Kits/FidelityFX/docs/"

NVIDIA_MISSING_HELP = """\
NVIDIA DLSS / Streamline plugins: NOT INSTALLED (optional -- the client builds and runs
without them and falls back to AMD FSR, then the engine's TSR).

  What      NVIDIA DLSS Unreal Engine plugin package {version}
  Why       The NVIDIA RTX SDK EULA (shipped inside the package) forbids redistributing the
            plugin source or SDK in source form or under redistributable terms, so this
            repository can neither commit nor host it. Each developer downloads it from NVIDIA
            under their own EULA acceptance. The EULA does allow the SDK's redistributable
            runtime components to ship in object-code form as incorporated into an application,
            subject to its distribution requirements -- see the release checklist in
            ue/Plugins/third_party/README.md. This is the project's reading, not legal advice.
  Get it    {upstream}
            -> the "DLSS for Unreal Engine 5.8" package; the exact file this project pins is
               {asset}
               sha256 {sha256}
               size   {size} bytes
  Then      py tools/third_party_plugins.py install-nvidia --nvidia-zip "<path-to-that-zip>"
            or: setup.bat --nvidia-zip "<path>"
            or: leave the zip in %USERPROFILE%\\Downloads (or set MATTEKAR_NVIDIA_DLSS_ZIP)
                and re-run setup.bat / `py tools/third_party_plugins.py provision`
  Installs  {install_dir}  (gitignored -- never commit it, never upload it anywhere)
"""


# --- manifest -------------------------------------------------------------------------
def load_manifest() -> dict:
    with open(os.path.join(p.REPO, MANIFEST_REL), "r", encoding="ascii") as fh:
        return json.load(fh)


def save_manifest(manifest: dict) -> None:
    write_json_atomic(os.path.join(p.REPO, MANIFEST_REL), manifest, indent=2,
                      encoding="ascii", newline="\n", trailing_newline=True)


def provisioned_entry(manifest: dict, entry_id: str) -> dict:
    for entry in manifest.get("provisioned", []):
        if entry.get("id") == entry_id:
            return entry
    raise RuntimeError(f"{MANIFEST_REL}: no 'provisioned' entry with id {entry_id!r}")


# --- hashing / stamps -----------------------------------------------------------------
def sha256_file(path: str) -> tuple[str, int]:
    digest = hashlib.sha256()
    size = 0
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 24), b""):
            digest.update(chunk)
            size += len(chunk)
    return digest.hexdigest(), size


class PinMismatch(RuntimeError):
    """A file does not match its manifest pin (corrupt/partial download, or another release)."""


def verify_file(path: str, entry: dict) -> None:
    """Raise PinMismatch unless `path` has the manifest entry's size and sha256."""
    digest, size = sha256_file(path)
    if size != entry["size"] or digest != entry["sha256"]:
        raise PinMismatch(
            f"{path}: does not match {MANIFEST_REL} entry '{entry['id']}' "
            f"({entry['version']}).\n  expected sha256 {entry['sha256']} ({entry['size']} bytes)"
            f"\n  actual   sha256 {digest} ({size} bytes)\n"
            "  Either the download is corrupt/incomplete or it is a different release than "
            "the one this project pins; a deliberate version bump re-pins the manifest "
            "(see tools/third_party_plugins.py --help).")


def read_stamp(directory: str) -> dict | None:
    """The stamp as a dict, or None when absent, unreadable, not JSON, or not an object."""
    try:
        with open(os.path.join(directory, STAMP_NAME), "r", encoding="ascii") as fh:
            stamp = json.load(fh)
    except (OSError, ValueError):
        return None
    return stamp if isinstance(stamp, dict) else None


def _display_path(path: str) -> str:
    """Repo-relative form of `path` for log lines, or the absolute path when it is not
    under the repo -- os.path.relpath raises across drives on Windows (a checkout on D:
    with a target on C:), and a log message must never abort an install."""
    try:
        rel = os.path.relpath(path, p.REPO)
    except ValueError:
        return os.path.abspath(path)
    return path if rel.startswith("..") else rel


def _hash_tree(directory: str) -> dict[str, str]:
    """{relative forward-slash path: sha256} for every file under directory (stamp excluded)."""
    hashes: dict[str, str] = {}
    for root, _dirs, files in os.walk(directory):
        for name in files:
            if name == STAMP_NAME:
                continue
            full = os.path.join(root, name)
            rel = os.path.relpath(full, directory).replace("\\", "/")
            hashes[rel] = sha256_file(full)[0]
    return hashes


def write_stamp(directory: str, entry: dict, **extra) -> None:
    """Record what was installed: the manifest pin plus a sha256 of every installed file,
    so is_installed() can tell a damaged or partially deleted install from a good one."""
    os.makedirs(directory, exist_ok=True)
    stamp = {"id": entry["id"], "version": entry["version"], "sha256": entry["sha256"],
             "files": _hash_tree(directory)}
    stamp.update(extra)
    write_json_atomic(os.path.join(directory, STAMP_NAME), stamp, indent=2,
                      encoding="ascii", newline="\n", trailing_newline=True)


def is_installed(directory: str, entry: dict) -> bool:
    """True only when the stamp matches the manifest pin AND every stamped file is still
    present with its stamped hash. A stamp without a file list (or a missing/altered file)
    reads as not installed, so provisioning reinstalls instead of trusting it."""
    stamp = read_stamp(directory)
    if not stamp or stamp.get("sha256") != entry["sha256"]:
        return False
    files = stamp.get("files")
    if not isinstance(files, dict) or not files:
        return False
    for rel, digest in files.items():
        path = os.path.join(directory, *rel.split("/"))
        if not os.path.isfile(path) or sha256_file(path)[0] != digest:
            return False
    return True


# --- shared cache (one per primary checkout; linked worktrees reuse it) ---------------
def shared_cache_dir() -> str:
    root = p.REPO
    try:
        common = subprocess.run(["git", "-C", p.REPO, "rev-parse", "--git-common-dir"],
                                text=True, encoding="utf-8", stdout=subprocess.PIPE,
                                stderr=subprocess.DEVNULL, check=False)
        if common.returncode == 0 and common.stdout.strip():
            common_dir = common.stdout.strip()
            if not os.path.isabs(common_dir):
                common_dir = os.path.join(p.REPO, common_dir)
            root = os.path.dirname(os.path.abspath(common_dir))
    except OSError:
        pass
    return os.path.join(root, "dist", "third_party")


# --- zip helpers ----------------------------------------------------------------------
_DRIVE_QUALIFIED = re.compile(r"^[A-Za-z]:")


def is_unsafe_member_path(rel: str) -> bool:
    """True for any relative member path that could escape the extraction root: a `..`
    segment, an absolute or UNC path, a Windows drive-qualified name (`C:/x`, `C:x`), a
    backslash (zip paths are forward-slash only), or an empty segment."""
    if not rel or "\\" in rel or "\0" in rel:
        return True
    if rel.startswith("/") or _DRIVE_QUALIFIED.match(rel) or os.path.isabs(rel):
        return True
    segments = rel.split("/")
    return any(seg in ("", ".", "..") for seg in segments)


def zip_subtree_members(zf: zipfile.ZipFile, prefix: str, skip_prefixes: tuple[str, ...] = ()):
    """Yield (member, relative path) for every file under `prefix`, minus the skip list
    (relative, forward-slash prefixes). Directory entries are dropped: extraction creates
    the directories it needs, and any member path that could escape the destination is
    refused outright (see is_unsafe_member_path)."""
    for info in zf.infolist():
        name = info.filename
        if not name.startswith(prefix) or name.endswith("/"):
            continue
        rel = name[len(prefix):]
        if not rel or any(rel.startswith(s) for s in skip_prefixes):
            continue
        if is_unsafe_member_path(rel):
            raise RuntimeError(f"refusing unsafe zip member path: {name}")
        yield info, rel


def _text_like(data: bytes) -> bool:
    """Text = no NUL byte anywhere. Source, shaders, Build.cs, descriptors and docs never
    carry one; every binary the vendored trees hold (PNG icons, DLLs, .lib) does."""
    return b"\0" not in data


def extract_members(zf: zipfile.ZipFile, members, dest_dir: str,
                    normalize_text_eol: bool = False) -> int:
    """Extract (member, rel) pairs beneath dest_dir. The resolved target is checked to lie
    under dest_dir as a second line of defence behind is_unsafe_member_path. With
    normalize_text_eol, CRLF in text files becomes LF -- the repo's `text=auto eol=lf`
    attribute would do that on commit anyway; doing it here keeps the working tree equal
    to the index (no CRLF churn or warnings on every `git add`)."""
    root = os.path.realpath(dest_dir)
    count = 0
    for info, rel in members:
        target = os.path.realpath(os.path.join(dest_dir, *rel.split("/")))
        if os.path.commonpath([root, target]) != root:
            raise RuntimeError(f"refusing zip member that resolves outside {dest_dir}: {rel}")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        data = zf.read(info)
        if normalize_text_eol and _text_like(data):
            data = data.replace(b"\r\n", b"\n")
        with open(target, "wb") as dst:
            dst.write(data)
        count += 1
    return count


def _clear_tree(path: str, keep_rel: tuple[str, ...] = ()) -> None:
    """Delete every file under `path` except those beneath a kept relative subtree (forward
    slashes), then prune the directories left empty. Used by vendor-fsr so a re-vendor
    replaces the tracked content but leaves the machine-local build output (Binaries/,
    Intermediate/) and the fetched signedbin DLLs in place -- wiping those breaks the editor
    until the next build and fetch."""
    if not os.path.isdir(path):
        return
    root = os.path.realpath(path)
    keep = tuple(os.path.realpath(os.path.join(root, *k.split("/"))) for k in keep_rel)

    def kept(full: str) -> bool:
        real = os.path.realpath(full)
        return any(real == k or real.startswith(k + os.sep) for k in keep)

    for dirpath, dirnames, filenames in os.walk(root, topdown=True):
        dirnames[:] = [d for d in dirnames if not kept(os.path.join(dirpath, d))]
        for name in filenames:
            full = os.path.join(dirpath, name)
            if not kept(full):
                os.remove(full)
    for dirpath, dirnames, filenames in os.walk(root, topdown=False):
        if dirpath != root and not dirnames and not filenames and not kept(dirpath):
            os.rmdir(dirpath)


def _fsr_package_root(zf: zipfile.ZipFile) -> str:
    """The `<pkg>/FSR-580/` prefix inside an upstream UE-FSR zip (the engine-version folder
    that matches our 5.8 fork)."""
    roots = sorted({n.split("/")[0] for n in zf.namelist() if "/" in n})
    for root in roots:
        candidate = f"{root}/FSR-580/"
        if any(n.startswith(candidate + "FSR/FSR.uplugin") for n in zf.namelist()):
            return candidate
    raise RuntimeError("not an upstream UE-FSR package: no <pkg>/FSR-580/FSR/FSR.uplugin inside")


# --- AMD FSR --------------------------------------------------------------------------
def vendor_fsr(fsr_zip: str) -> None:
    """Rewrite the tracked ue/Plugins/third_party/AMD/FSR tree from an upstream package.

    Trim rules (the whole reason the tree fits in git): drop Binaries/Win64 and
    Intermediate (UBT rebuilds them), drop the SDK documentation media, and leave the signed
    DLLs to `fetch-fsr`. The upstream LICENSE, readme and engine patch ride along so the
    provenance and the licence notice stay next to the code.
    """
    with zipfile.ZipFile(fsr_zip) as zf:
        pkg = _fsr_package_root(zf)
        # Preflight EVERYTHING before touching the tracked tree: enumerate and path-check the
        # members, and read every extra, so a malformed archive or an unsafe member path
        # fails here with the existing tree intact rather than half-deleted.
        members = list(zip_subtree_members(
            zf, pkg + "FSR/", _OUTPUT_PREFIXES + (_FSR_DOCS_PREFIX, FSR_SIGNEDBIN_REL + "/")))
        if not any(rel == "FSR.uplugin" for _info, rel in members):
            raise RuntimeError(f"{fsr_zip}: package carries no FSR/FSR.uplugin under {pkg}")
        extras = {
            pkg + "LICENSE.txt": os.path.join(FSR_DIR, "LICENSE.txt"),
            pkg + "readme.md": os.path.join(FSR_DIR, "README-upstream.md"),
            pkg + "5.8-LitReactiveShadingModel.patch":
                os.path.join(AMD_DIR, "5.8-LitReactiveShadingModel.patch"),
            # The SDK's binary-redistribution notice must accompany the DLLs (fetch-fsr
            # installs it beside them) and it is also the licence of the SDK headers here.
            pkg + "FSR/" + _FSR_DOCS_PREFIX + "license.md":
                os.path.join(FSR_DIR, "Source", "fidelityfx-sdk", "LICENSE-FidelityFX-SDK.md"),
        }
        extra_data = {}
        for member, target in extras.items():
            data = zf.read(member)  # KeyError -> BadZipFile-like failure before any deletion
            if _text_like(data):
                data = data.replace(b"\r\n", b"\n")
            extra_data[target] = data
        # Test the archive's integrity too (CRC of every member) before deleting anything.
        bad = zf.testzip()
        if bad is not None:
            raise RuntimeError(f"{fsr_zip}: corrupt member {bad}")

        _clear_tree(FSR_DIR, keep_rel=("Binaries", "Intermediate", FSR_SIGNEDBIN_REL))
        os.makedirs(FSR_DIR, exist_ok=True)
        count = extract_members(zf, members, FSR_DIR, normalize_text_eol=True)
        for target, data in extra_data.items():
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as dst:
                dst.write(data)
    digest, size = sha256_file(fsr_zip)
    p.log(f"vendored {count} FSR plugin files into {_display_path(FSR_DIR)} from "
          f"{os.path.basename(fsr_zip)} (sha256 {digest}, {size} bytes). Re-pin the "
          f"'{FSR_SOURCE_ID}' manifest entry with: py tools/third_party_plugins.py pin "
          f"{FSR_SOURCE_ID} \"{fsr_zip}\"")


def pin_fsr(tag: str, fsr_zip: str | None = None) -> None:
    """Pin the signed FidelityFX DLLs at FidelityFX SDK release `tag`.

    Downloads each file the current entry names from AMD's repository at that tag, and
    (with `fsr_zip`) refuses unless every one is byte-identical to the signedbin the upstream
    UE-FSR package ships, so the pinned DLLs are exactly the ones the vendored plugin source
    was built against. Rewrites the entry's base_url/upstream/files/sha256/size."""
    manifest = load_manifest()
    entry = provisioned_entry(manifest, FSR_BINARIES_ID)
    base = f"{FSR_SDK_RAW}{tag}/{FSR_SIGNEDBIN_REL.split('Source/fidelityfx-sdk/', 1)[1]}/"
    staging = _begin_staging("pin-fsr")
    try:
        expected = {}
        if fsr_zip:
            with zipfile.ZipFile(fsr_zip) as zf:
                pkg = _fsr_package_root(zf)
                for info, rel in zip_subtree_members(zf, pkg + "FSR/" + FSR_SIGNEDBIN_REL + "/"):
                    expected[rel] = hashlib.sha256(zf.read(info)).hexdigest()
        pins = []
        notice = os.path.basename(FSR_NOTICE)  # installed from the tracked tree, not fetched
        names = sorted({f if isinstance(f, str) else f["name"] for f in entry["files"]} - {notice})
        for name in names:
            path = os.path.join(staging, name)
            p.download(base + name, path)
            digest, size = sha256_file(path)
            if fsr_zip and expected.get(name) != digest:
                raise RuntimeError(f"{name} at SDK {tag} differs from the one in {fsr_zip} "
                                   "(or the package lacks it); pick the matching SDK tag")
            pins.append({"name": name, "sha256": digest, "size": size})
        if fsr_zip and set(expected) != {pin["name"] for pin in pins}:
            raise RuntimeError(f"the package's signedbin set {sorted(expected)} differs from "
                               f"the pinned names {[pin['name'] for pin in pins]}")
    finally:
        shutil.rmtree(staging, ignore_errors=True)
    entry.update(base_url=base, upstream=FSR_SDK_TREE + tag + "/Kits/FidelityFX/signedbin",
                 asset=f"FidelityFX-SDK-{tag}-signedbin", files=pins,
                 sha256=file_pins_digest(pins), size=sum(pin["size"] for pin in pins))
    save_manifest(manifest)
    p.log(f"pinned {FSR_BINARIES_ID} to FidelityFX SDK {tag} ({len(pins)} files) -> "
          f"{MANIFEST_REL}. Set the entry's version if the plugin moved, and commit.")


def fetch_fsr(force: bool = False) -> bool:
    """Download + verify + install the signed FidelityFX DLLs. Returns True when installed."""
    entry = provisioned_entry(load_manifest(), FSR_BINARIES_ID)
    if not force and is_installed(FSR_SIGNEDBIN_DIR, entry):
        p.log(f"fsr: signed FidelityFX DLLs {entry['version']} already installed")
        return True
    cache_dir = os.path.join(shared_cache_dir(), entry["asset"])
    fetched = []
    for pin in entry["files"]:
        cached = os.path.join(cache_dir, pin["name"])
        if os.path.exists(cached) and sha256_file(cached) != (pin["sha256"], pin["size"]):
            p.log(f"fsr: cached {cached} does not match its pin; re-downloading")
            os.remove(cached)
        if not os.path.exists(cached):
            p.download(entry["base_url"] + pin["name"], cached)
        verify_file(cached, dict(pin, id=entry["id"], version=entry["version"]))
        fetched.append(cached)
    count = install_files_clean(fetched + [FSR_NOTICE], FSR_SIGNEDBIN_DIR, entry)
    p.log(f"fsr: installed {count} files into {_display_path(FSR_SIGNEDBIN_DIR)}")
    return True


def _staging_root() -> str:
    """Scratch space for transactional installs. Deliberately OUTSIDE ue/Plugins (the engine
    discovers .uplugin files recursively, so a half-built NVIDIA tree left inside the plugin
    folder would be mounted as a duplicate plugin) and under this checkout's gitignored
    dist/, on the same volume as ue/ so the final os.replace is a rename."""
    return os.path.join(p.REPO, "dist", "third_party", "staging")


def _begin_staging(name: str) -> str:
    staging = os.path.join(_staging_root(), name)
    for leftover in (staging, staging + ".old"):
        if os.path.isdir(leftover):
            shutil.rmtree(leftover)
    os.makedirs(staging)
    return staging


def _swap_in(staging: str, dest_dir: str) -> None:
    """Replace dest_dir with the fully built staging tree: the old tree is moved aside first
    (so a failure leaves either the old or the new tree, never a mixture), then deleted."""
    os.makedirs(os.path.dirname(os.path.abspath(dest_dir)), exist_ok=True)
    old = staging + ".old"
    if os.path.isdir(dest_dir):
        os.replace(dest_dir, old)
    try:
        os.replace(staging, dest_dir)
    except OSError:
        if os.path.isdir(old):
            os.replace(old, dest_dir)
        raise
    if os.path.isdir(old):
        # The install has already succeeded; a DLL from the outgoing tree still mapped by a
        # running editor must not turn that into a failure. The next _begin_staging sweeps
        # any leftover.
        shutil.rmtree(old, ignore_errors=True)
        if os.path.isdir(old):
            p.warn(f"could not remove the previous install at {old} (a file is in use); "
                   "it is cleaned up on the next run")


def install_files_clean(paths: list[str], dest_dir: str, entry: dict) -> int:
    """Install verified files (flat, by base name) into dest_dir REPLACING whatever was there:
    they are staged outside the plugin tree, stamped, and swapped in, so a file that a newer
    pin no longer names cannot survive an upgrade and be hashed into the stamp as if it
    belonged, and a failure mid-copy leaves the previous install untouched. Returns the
    number of files installed."""
    staging = _begin_staging(os.path.basename(os.path.normpath(dest_dir)))
    for path in paths:
        shutil.copyfile(path, os.path.join(staging, os.path.basename(path)))
    write_stamp(staging, entry)
    _swap_in(staging, dest_dir)
    return len(paths)


# --- NVIDIA ---------------------------------------------------------------------------
def nvidia_zip_candidates(explicit: str | None, entry: dict) -> list[str]:
    """Where the developer's NVIDIA package may be, in priority order: the explicit path
    (alone; a missing one is a hard error), else the env var, the shared cache, and the
    Downloads folder -- every one that exists, so a bad copy in one place cannot shadow a
    good copy in the next."""
    if explicit:
        if not os.path.isfile(explicit):
            raise RuntimeError(f"--nvidia-zip {explicit}: no such file")
        return [explicit]
    candidates = []
    env = os.environ.get("MATTEKAR_NVIDIA_DLSS_ZIP")
    if env:
        if not os.path.isfile(env):
            p.warn(f"MATTEKAR_NVIDIA_DLSS_ZIP is set but {env} is not a file; ignoring it")
        else:
            candidates.append(env)
    candidates.append(os.path.join(shared_cache_dir(), entry["asset"]))
    home = os.environ.get("USERPROFILE") or os.path.expanduser("~")
    candidates.append(os.path.join(home, "Downloads", entry["asset"]))
    # De-duplicate by real path, keeping priority order: the env var commonly points AT the
    # shared-cache copy, and a rejected duplicate would be tried again after its deletion.
    unique: dict[str, str] = {}
    for candidate in candidates:
        if os.path.isfile(candidate):
            unique.setdefault(os.path.realpath(candidate), candidate)
    return list(unique.values())


def _in_shared_cache(path: str) -> bool:
    cache = os.path.realpath(shared_cache_dir())
    return os.path.realpath(path).startswith(cache + os.sep)


def install_nvidia(zip_path: str, verified: bool = False) -> None:
    entry = provisioned_entry(load_manifest(), NVIDIA_ID)
    if not verified:
        verify_file(zip_path, entry)
    total = install_nvidia_tree(zip_path, NVIDIA_DIR, entry)
    _refresh_cache(zip_path, entry)
    p.log(f"nvidia: installed {', '.join(NVIDIA_PLUGINS)} ({total} files, package "
          f"{entry['version']}) into {_display_path(NVIDIA_DIR)}; the next editor "
          "build compiles them")


def install_nvidia_tree(zip_path: str, dest_dir: str, entry: dict) -> int:
    """Build the whole managed NVIDIA plugin folder from the (already verified) package in a
    staging tree outside ue/Plugins, then swap it in. The folder is managed as a unit: a
    plugin the package or NVIDIA_PLUGINS no longer names does not survive, and a failure
    during extraction leaves the previous install untouched. Returns the file count."""
    with zipfile.ZipFile(zip_path) as zf:
        names = set(zf.namelist())
        for plugin in NVIDIA_PLUGINS:
            if f"Plugins/{plugin}/{plugin}.uplugin" not in names:
                raise RuntimeError(
                    f"{zip_path}: Plugins/{plugin}/{plugin}.uplugin not found in the package")
        # Path-check every member of every plugin before writing anything.
        plan = {plugin: list(zip_subtree_members(zf, f"Plugins/{plugin}/", _OUTPUT_PREFIXES))
                for plugin in NVIDIA_PLUGINS}
        staging = _begin_staging(os.path.basename(os.path.normpath(dest_dir)))
        total = 0
        for plugin, members in plan.items():
            total += extract_members(zf, members, os.path.join(staging, plugin))
    write_stamp(staging, entry, plugins=list(NVIDIA_PLUGINS))
    _swap_in(staging, dest_dir)
    return total


def _refresh_cache(verified_zip: str, entry: dict) -> None:
    """Keep a copy of a just-verified package in the shared cache so linked worktrees (and a
    re-clone) provision without another download or NVIDIA visit. A same-name cache file
    that does not match the manifest is replaced atomically (write beside, then rename), so
    a stale or truncated copy cannot outlive a good one."""
    cache = os.path.join(shared_cache_dir(), entry["asset"])
    if os.path.abspath(cache) == os.path.abspath(verified_zip):
        return
    if os.path.exists(cache):
        digest, size = sha256_file(cache)
        if digest == entry["sha256"] and size == entry["size"]:
            return
        p.log(f"cache: {cache} does not match the manifest; replacing it")
    os.makedirs(os.path.dirname(cache), exist_ok=True)
    tmp = cache + ".partial"
    shutil.copy2(verified_zip, tmp)
    os.replace(tmp, cache)


def nvidia_help(entry: dict) -> str:
    return NVIDIA_MISSING_HELP.format(
        version=entry["version"], upstream=entry["upstream"], asset=entry["asset"],
        sha256=entry["sha256"], size=entry["size"],
        install_dir=THIRD_PARTY_REL.replace("\\", "/") + "/NVIDIA/")


def provision(nvidia_zip: str | None = None, skip_fsr: bool = False,
              skip_nvidia: bool = False) -> bool:
    """The bootstrap step. FSR is mandatory (the tracked plugin does not build without its
    DLLs); NVIDIA is optional and only warns. Returns True when NVIDIA ended up installed."""
    if not skip_fsr:
        fetch_fsr()
    if skip_nvidia:
        return False
    entry = provisioned_entry(load_manifest(), NVIDIA_ID)
    if nvidia_zip:
        # Resolve the explicit path first so a typo is an error even when nothing needs doing.
        candidates = nvidia_zip_candidates(nvidia_zip, entry)
    if is_installed(NVIDIA_DIR, entry):
        # Same pin, intact install: nothing to do. (Reinstalling replaces the whole managed
        # folder, including the plugins' locally built Binaries/, which the next editor
        # build then recompiles -- right for a version bump, pointless for a re-run. The
        # explicit `install-nvidia` subcommand is the force path.)
        p.log(f"nvidia: DLSS/Streamline plugins {entry['version']} already installed")
        return True
    if nvidia_zip:
        install_nvidia(candidates[0])  # the developer named this file: any failure is theirs
        return True
    candidates = nvidia_zip_candidates(None, entry)
    # Auto-discovered (env var, shared cache, Downloads): NVIDIA is optional, so a partial or
    # wrong-release PACKAGE must not sink the bootstrap -- it is rejected (and, in the shared
    # cache, deleted so it cannot shadow a good copy) and the next candidate is tried. A
    # candidate that cannot be read (vanished since discovery, delete-pending or locked by
    # another worktree's provision or a scanner) is skipped with a warning. Failures of the
    # INSTALL itself (a mapped DLL blocking the swap, disk full, an unwritable cache) are
    # environment errors and propagate; they are not "your package is bad". verify_file is
    # the whole integrity check: a byte-identical copy of the pinned asset needs no zip test.
    for zip_path in candidates:
        try:
            verify_file(zip_path, entry)
        except OSError as exc:  # verify_file's only non-pin failure is reading the file
            p.warn(f"nvidia: skipped unreadable candidate {zip_path}: {exc}")
            continue
        except PinMismatch as exc:
            p.warn(f"nvidia: rejected {zip_path} --\n{exc}")
            if _in_shared_cache(zip_path):
                try:
                    os.remove(zip_path)
                    p.log(f"nvidia: removed the bad shared-cache copy {zip_path}")
                except OSError as rm_exc:  # shared with other worktrees; never fatal
                    p.warn(f"nvidia: could not remove the bad shared-cache copy: {rm_exc}")
            continue
        install_nvidia(zip_path, verified=True)
        return True
    p.warn("NVIDIA DLSS/Streamline plugins not installed (developer-supplied; see the "
           "instructions above). The build falls back to FSR/TSR.")
    print(nvidia_help(entry), flush=True)
    return False


# --- status / pin ---------------------------------------------------------------------
def status_lines() -> list[tuple[bool, str, str]]:
    """(ok, name, fix) rows in the shape bootstrap.report_prereqs prints."""
    manifest = load_manifest()
    fsr = provisioned_entry(manifest, FSR_BINARIES_ID)
    nv = provisioned_entry(manifest, NVIDIA_ID)
    rows = [
        (is_installed(FSR_SIGNEDBIN_DIR, fsr),
         f"AMD FSR signed DLLs {fsr['version']} (fetched from AMD's FidelityFX SDK)",
         "py tools/third_party_plugins.py fetch-fsr"),
        (is_installed(NVIDIA_DIR, nv),
         f"NVIDIA DLSS/Streamline plugins {nv['version']} (developer-supplied, optional)",
         "download from NVIDIA, then setup.bat --nvidia-zip <path>; "
         "see `py tools/third_party_plugins.py status`"),
    ]
    return rows


def print_status() -> int:
    manifest = load_manifest()
    for ok, name, fix in status_lines():
        p.log(f"  [{'OK  ' if ok else 'MISS'}] {name}" + ("" if ok else f"  ->  {fix}"))
    nv = provisioned_entry(manifest, NVIDIA_ID)
    if not is_installed(NVIDIA_DIR, nv):
        print(nvidia_help(nv), flush=True)
    return 0


def pin(entry_id: str, path: str) -> None:
    manifest = load_manifest()
    entry = provisioned_entry(manifest, entry_id)
    digest, size = sha256_file(path)
    if entry.get("kind") == "fetched-files":
        raise RuntimeError(f"{entry_id} pins one file per entry in 'files'; use pin-fsr")
    entry["sha256"], entry["size"] = digest, size
    save_manifest(manifest)
    p.log(f"pinned {entry_id}: sha256 {digest}, {size} bytes -> {MANIFEST_REL}. Update the "
          "entry's version/asset/url by hand if they moved, and commit the manifest with the change.")


# --- CLI ------------------------------------------------------------------------------
def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status", help="report what is installed")
    prov = sub.add_parser("provision", help="fetch FSR DLLs; install NVIDIA if a zip is found")
    prov.add_argument("--nvidia-zip", default=None)
    prov.add_argument("--skip-fsr", action="store_true")
    prov.add_argument("--skip-nvidia", action="store_true")
    f = sub.add_parser("fetch-fsr", help="download + verify + unpack the FSR signed DLLs")
    f.add_argument("--force", action="store_true")
    n = sub.add_parser("install-nvidia", help="install the NVIDIA plugins from your own download")
    n.add_argument("--nvidia-zip", required=True)
    v = sub.add_parser("vendor-fsr", help="(maintainer) rewrite the tracked AMD/FSR tree")
    v.add_argument("--fsr-zip", required=True)
    m = sub.add_parser("pin-fsr", help="(maintainer) pin the signed DLLs at a FidelityFX SDK tag")
    m.add_argument("tag", help="FidelityFX SDK release tag, e.g. v2.3.0")
    m.add_argument("--fsr-zip", default=None,
                   help="upstream UE-FSR package; refuse unless its signedbin matches the tag")
    pn = sub.add_parser("pin", help="(maintainer) write a file's sha256/size into a manifest entry")
    pn.add_argument("entry_id")
    pn.add_argument("path")
    args = ap.parse_args()
    try:
        if args.cmd == "status":
            return print_status()
        if args.cmd == "provision":
            provision(args.nvidia_zip, args.skip_fsr, args.skip_nvidia)
        elif args.cmd == "fetch-fsr":
            fetch_fsr(args.force)
        elif args.cmd == "install-nvidia":
            install_nvidia(args.nvidia_zip)
        elif args.cmd == "vendor-fsr":
            vendor_fsr(args.fsr_zip)
        elif args.cmd == "pin-fsr":
            pin_fsr(args.tag, args.fsr_zip)
        elif args.cmd == "pin":
            pin(args.entry_id, args.path)
    except (OSError, RuntimeError, ValueError, zipfile.BadZipFile) as exc:
        p.die(str(exc), code=1)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
