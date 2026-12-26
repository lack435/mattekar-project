"""Shared provisioning helpers for the Mattekar setup toolchain (ADR 0009).

Stdlib only. Every step in bootstrap.py / build_engine.py / the ported RE scripts
builds on these. No PowerShell: external tools (gh, dotnet, msbuild, UBT, winget,
GitDependencies, Ghidra) are invoked via subprocess; downloads/zips/env use urllib,
zipfile, and winreg.

Self-contained layout (ADR 0009): our clones + caches live UNDER the repo root, all
gitignored. Only the retail DAT source stays external.
"""

import fnmatch
import json
import os
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from concurrent.futures import ThreadPoolExecutor

try:
    from . import ue_engine
except ImportError:
    import ue_engine

# --- repo-rooted paths (ADR 0009: everything self-contained under the repo) ---------
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

ENGINE = str(ue_engine.engine_root(REPO))           # shared by linked worktrees
BRIDGE_OUT = os.path.join(REPO, "bridge", "Release")
BRIDGE_DLL = os.path.join(BRIDGE_OUT, "acbridge.dll")
# The client-host binaries (ADR 0006): each bridge/*.vcxproj and the binary it builds into
# BRIDGE_OUT. A binary is named by its project's TargetName, not its file name -- achost.vcxproj
# builds MattekarHost.exe (#1751) -- so the setup, nightly and bundle builds all read it here.
HOST_BINARIES = (
    ("acbridge.vcxproj", "acbridge.dll"),
    ("acinject.vcxproj", "acinject.exe"),
    ("achost.vcxproj", "MattekarHost.exe"),
    # The loader-launch boot DLL (#3127): MattekarHost copies it into the player's AC folder
    # beside a generated acclient_mattekar.exe, so the Windows loader brings the bridge in.
    ("acbridgeboot.vcxproj", "acbridge_boot.dll"),
)
_ERROR_SHARING_VIOLATION = 32


def output_in_use(path, attempts=3):
    """True when a running process has `path` (a built .dll/.exe) loaded, so a rebuild cannot
    replace it: a mapped image refuses a write open with a sharing violation. Only that
    error counts. A missing file is not in use, and any other failure (read-only, access
    denied) is left for the build itself to report. A process loading another checkout's
    copy does not count. Retries briefly, because a virus scanner's open looks the same
    for a moment."""
    if os.name != "nt":
        return False
    import ctypes
    import time
    from ctypes import wintypes
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.restype = wintypes.HANDLE
    kernel32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                     wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD,
                                     wintypes.HANDLE]
    invalid = wintypes.HANDLE(-1).value
    for attempt in range(attempts):
        # GENERIC_WRITE, share everything, OPEN_EXISTING: opened, never written.
        handle = kernel32.CreateFileW(path, 0x40000000, 0x7, None, 3, 0x80, None)
        if handle != invalid:
            kernel32.CloseHandle(handle)
            return False
        if ctypes.get_last_error() != _ERROR_SHARING_VIOLATION:
            return False
        if attempt + 1 < attempts:
            time.sleep(0.5)
    return True


def bridge_dll_locked(dll=BRIDGE_DLL):
    """True when a running client has this checkout's bridge DLL loaded."""
    return output_in_use(dll)
MATTEKAR_REPOSITORY_URL = "https://github.com/lack435/mattekar-project"
DAT_CACHE = os.path.join(REPO, "dat")             # DAT copy, immune to the live-client lock
RE_TOOLS = os.path.join(REPO, "re-tools")         # opt-in RE toolchain (--with-re)
JDK_DIR = os.path.join(RE_TOOLS, "jdk")           # portable JDK for Ghidra (per-process JAVA_HOME)
DIST = os.path.join(REPO, "dist")                 # distribution build outputs (gitignored)

DAT_RETAIL = r"C:\Turbine\Asheron's Call"         # retail install: the DAT *source* (user's, external)
VSWHERE = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"

EDITOR_EXE = os.path.join(ENGINE, "Engine", "Binaries", "Win64",
                          "UnrealEditor.exe")
SCW_EXE = os.path.join(ENGINE, "Engine", "Binaries", "Win64", "ShaderCompileWorker.exe")
RUNUBT = os.path.join(ENGINE, "Engine", "Build", "BatchFiles", "RunUBT.bat")
GENPROJ = os.path.join(ENGINE, "GenerateProjectFiles.bat")
GITDEPS = os.path.join(ENGINE, "Engine", "Binaries", "DotNET", "GitDependencies",
                       "win-x64", "GitDependencies.exe")
UPROJECT = os.path.join(REPO, "ue", "Mattekar.uproject")


# --- logging ------------------------------------------------------------------------
def log(msg):
    print(f"[setup] {msg}", flush=True)


_WARNINGS = []


def warn(msg):
    _WARNINGS.append(msg)
    print(f"[setup] WARNING: {msg}", flush=True)


def warnings():
    """Every warn() message so far -- lets bootstrap give an honest end-of-run rollup
    instead of a bare 'OK' when load-bearing steps were skipped."""
    return list(_WARNINGS)


def die(msg, code=2):
    print(f"[setup] FATAL: {msg}", flush=True)
    sys.exit(code)


# --- process ------------------------------------------------------------------------
def run(cmd, cwd=None, env=None, check=True, quiet=False):
    """Run a command (list). Streams to console. Returns exit code; raises on nonzero
    when check=True. `cmd[0]` may be a .bat/.exe; we do NOT use shell=True."""
    if not quiet:
        log("run: " + " ".join(str(c) for c in cmd))
    full_env = None
    if env:
        full_env = os.environ.copy()
        full_env.update(env)
    proc = subprocess.run(cmd, cwd=cwd, env=full_env)
    if check and proc.returncode != 0:
        raise RuntimeError(f"command failed ({proc.returncode}): {cmd[0]}")
    return proc.returncode


def capture(cmd, cwd=None):
    """Run and return (returncode, stdout_text). Never raises on nonzero."""
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return p.returncode, (p.stdout or "")


def capture_diagnostics(cmd, cwd=None, env=None, timeout=None):
    """Capture stdout and stderr, with optional environment additions and timeout."""
    full_env = None
    if env:
        full_env = os.environ.copy()
        full_env.update(env)
    try:
        proc = subprocess.run(
            cmd, cwd=cwd, env=full_env, capture_output=True, text=True,
            encoding="utf-8", errors="replace", timeout=timeout,
        )
    except subprocess.TimeoutExpired:
        return 124, "", f"timed out after {timeout} seconds"
    return proc.returncode, (proc.stdout or ""), (proc.stderr or "")


def which(name):
    return shutil.which(name)


# --- Visual Studio / MSBuild --------------------------------------------------------
def find_msbuild():
    """Locate MSBuild.exe via vswhere (bridge is an x86 MSBuild project). None if absent."""
    if not os.path.exists(VSWHERE):
        return None
    rc, out = capture([VSWHERE, "-latest", "-products", "*", "-requires",
                       "Microsoft.Component.MSBuild", "-find",
                       r"MSBuild\**\Bin\MSBuild.exe"])
    line = out.strip().splitlines()[0].strip() if out.strip() else ""
    return line if line and os.path.exists(line) else None


def has_vc_toolset(prefixes=("14.3", "14.4", "14.5")):
    """True if a VC toolset matching one of `prefixes` is installed. The bridge vcxproj
    targets v143, whose MSVC compiler versions span 14.30-14.4x; VS 2026 (VS 18) ships a
    14.5x toolset that also builds the v143 projects, so all three prefixes count.
    Best-effort via vswhere."""
    if not os.path.exists(VSWHERE):
        return False
    rc, out = capture([VSWHERE, "-latest", "-property", "installationPath"])
    root = out.strip().splitlines()[0].strip() if out.strip() else ""
    msvc = os.path.join(root, "VC", "Tools", "MSVC")
    if not (root and os.path.isdir(msvc)):
        return False
    return any(v.startswith(tuple(prefixes)) for v in os.listdir(msvc))


# --- downloads / archives -----------------------------------------------------------
def download(url, dest, headers=None):
    """Download url -> dest (streamed). Creates parent dirs."""
    os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
    log(f"download: {url} -> {dest}")
    req = urllib.request.Request(url, headers=headers or {"User-Agent": "mattekar-setup"})
    with urllib.request.urlopen(req) as r, open(dest, "wb") as f:
        shutil.copyfileobj(r, f)
    return dest


def unzip(zip_path, dest_dir):
    os.makedirs(dest_dir, exist_ok=True)
    log(f"unzip: {zip_path} -> {dest_dir}")
    with zipfile.ZipFile(zip_path) as z:
        z.extractall(dest_dir)
    return dest_dir


def _long(path):
    r"""Windows: prefix an absolute path with \\?\ so file ops survive paths > MAX_PATH
    (260) -- UE engine trees routinely exceed it; robocopy handles it natively, shutil
    does not. No-op off Windows / on already-prefixed paths."""
    if os.name != "nt":
        return path
    ap = os.path.abspath(path)
    if ap.startswith("\\\\?\\"):
        return ap
    if ap.startswith("\\\\"):          # UNC \\server\share -> \\?\UNC\server\share
        return "\\\\?\\UNC\\" + ap[2:]
    return "\\\\?\\" + ap


def copytree_filtered(src, dst, exclude_dir_names=(), exclude_files=(), exclude_paths=(), workers=16):
    r"""Recursive copy src -> dst, replacing robocopy `/E /XF /XD /MT`. Returns bytes copied.

    exclude_dir_names: directory BASENAMES pruned at ANY depth (robocopy /XD <name>).
    exclude_files:     fnmatch globs on file basenames (robocopy /XF, e.g. '*.pdb').
    exclude_paths:     absolute directory or file paths left out exactly (robocopy /XD, /XF <full path>).
    Follows directory junctions/symlinks like robocopy /E (with a realpath cycle guard),
    handles > MAX_PATH via \\?\, and copies on a small thread pool (robocopy /MT). A genuine
    copy failure raises (parity: robocopy returns >= 8 on a real failure).
    """
    names = set(exclude_dir_names)
    paths = set(os.path.normcase(os.path.abspath(x)) for x in exclude_paths)
    seen_real = set()
    jobs = []
    for root, dirs, files in os.walk(src, followlinks=True):
        real = os.path.normcase(os.path.realpath(root))
        if real in seen_real:      # junction/symlink cycle -> do not re-descend
            dirs[:] = []
            continue
        seen_real.add(real)
        # Prune in-place so os.walk does not descend into excluded dirs.
        dirs[:] = [d for d in dirs if d not in names
                   and os.path.normcase(os.path.abspath(os.path.join(root, d))) not in paths]
        rel = os.path.relpath(root, src)
        target = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(_long(target), exist_ok=True)
        for f in files:
            if any(fnmatch.fnmatch(f, pat) for pat in exclude_files):
                continue
            if paths and os.path.normcase(os.path.abspath(os.path.join(root, f))) in paths:
                continue
            jobs.append((os.path.join(root, f), os.path.join(target, f)))

    def _cp(pair):
        s, d = pair
        shutil.copy2(_long(s), _long(d))
        return os.path.getsize(_long(d))

    total = 0
    with ThreadPoolExecutor(max_workers=workers) as ex:
        for sz in ex.map(_cp, jobs):
            total += sz
    return total


def _gh_api_json(path):
    """GET api.github.com/<path> as JSON. Prefer the gh CLI (auth + rate limits);
    fall back to unauthenticated urllib."""
    if which("gh"):
        rc, out = capture(["gh", "api", path])
        if rc == 0 and out.strip():
            return json.loads(out)
    req = urllib.request.Request(
        "https://api.github.com/" + path.lstrip("/"),
        headers={"User-Agent": "mattekar-setup",
                 "Accept": "application/vnd.github+json"})
    with urllib.request.urlopen(req) as r:
        return json.loads(r.read().decode("utf-8"))


def github_release_asset(repo, suffix):
    """Return (name, browser_download_url) of the latest-release asset whose name ENDS
    WITH `suffix` (e.g. '.zip'). endswith (not substring) so a sibling '*.zip.sha256' or
    '*.zip.asc' is not mistaken for the archive. repo like 'x64dbg/x64dbg'."""
    data = _gh_api_json(f"repos/{repo}/releases/latest")
    for a in data.get("assets", []):
        if a.get("name", "").endswith(suffix):
            return a["name"], a["browser_download_url"]
    raise RuntimeError(f"no asset ending with '{suffix}' in {repo} latest release")


def github_content_url(repo, path):
    """Return download_url of a file in a repo (contents API). Used for cvdump.exe."""
    data = _gh_api_json(f"repos/{repo}/contents/{path}")
    return data["download_url"]


# --- git / gh clone -----------------------------------------------------------------
def ensure_clone(repo_url, dest, branch=None, depth=None):
    """Clone repo_url -> dest if dest is not already a git work tree. No-op if present."""
    if os.path.isdir(os.path.join(dest, ".git")):
        log(f"clone: {dest} already present, skipping")
        return False
    cmd = ["git", "clone"]
    if branch:
        cmd += ["-b", branch]
    if depth:
        cmd += ["--depth", str(depth)]
    cmd += [repo_url, dest]
    run(cmd)
    return True
