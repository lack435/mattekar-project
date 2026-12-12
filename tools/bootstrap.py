"""One-shot, self-contained setup for a fresh Mattekar clone (ADR 0009).

    setup.bat                 # default: build the whole project + register nightly
    setup.bat --with-re       # + frida/frida-tools + Ghidra/cvdump/x64dbg + portable JDK
    setup.bat --skip-engine   # iterate without the (long) engine build
    setup.bat --nvidia-zip Z  # + install NVIDIA DLSS/Streamline from YOUR download (ADR 0042)

Idempotent and resumable: every step checks-then-acts, so re-running is cheap. All our
clones/caches live under the repo (dat/, re-tools/, engine/ -- gitignored); only
the retail DAT source stays external -- and, since ADR 0042, the NVIDIA plugin package:
its EULA forbids redistributing it, so each developer downloads it from NVIDIA and hands
the zip to setup.bat (see tools/third_party_plugins.py; the AMD FSR DLLs are fetched from
AMD's FidelityFX SDK repository automatically). Without the NVIDIA zip the build is complete and
falls back to FSR/TSR; `setup.bat --check` says exactly what to download and where.

Default provisions what building/running the product needs:
  Python(numpy, Pillow, fonttools, resvg-py; + mcp and the harness deps when those trees exist), git hooks, DAT cache, third-party rendering
  plugins, the ACE world database dump (weenie lookups), engine + editor + Program tools, bridge + datpipe + wizard, nightly scheduled task.
--with-re adds the reverse-engineering toolchain (Ghidra/cvdump/x64dbg + portable JDK)
and frida for the 30+ manual RE probe scripts. Running the STACK no longer needs frida
(ADR 0009 P4: login is a native ReadProcessMemory probe, injection is native acinject),
so the default install can log in + inject + mirror.
"""

import argparse
import hashlib
import ntpath
import os
import re
import subprocess
import sys
from xml.etree import ElementTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _provision as p  # noqa: E402
import build_engine  # noqa: E402
import third_party_plugins  # noqa: E402
sys.path.insert(0, os.path.join(p.REPO, "re", "tools"))
import copy_dats  # noqa: E402
import fetch_tools  # noqa: E402

# numpy + Pillow back the deterministic content recipes (world-art terrain, interface-art
# icons, brand assets, map spikes) and the 648-cell audio conformance analysis; fonttools +
# resvg-py let tools/make_brand_assets.py outline the brand type and rasterize the brand SVGs.
# Provisioning them here is what keeps every machine off a manual `pip install` before those
# recipes run.
# cryptography: signing player release channels (tools/player_release.py, ADR 0047).
CORE_PIP = ["numpy", "Pillow", "fonttools", "resvg-py", "cryptography"]
RE_PIP = ["frida", "frida-tools"]
# The MCP debug server, the offline harness and their deps are optional: a checkout
# without them (the public mirror) still provisions and builds everything else.
MCP_SERVER = os.path.join(p.REPO, "mcp", "ac_mcp_server.py")
MCP_PIP = ["mcp"]
HARNESS_REQUIREMENTS = os.path.join(p.REPO, "tools", "harness", "requirements.txt")
# Each checkout registers its own task, named after its path, so a second full checkout on the
# machine (docs/setup.md "A second checkout") adds a nightly instead of replacing the first one's.
# LEGACY_NIGHTLY_TASK is the one name every checkout used before; register_nightly retires it when
# it runs this checkout's refresh.
LEGACY_NIGHTLY_TASK = "Mattekar nightly"
DEFAULT_NIGHTLY_AT = "03:00"
SETUP_REFRESH = os.path.join(p.REPO, "tools", "setup_and_refresh.py")
INSTALL_HOOKS = os.path.join(p.REPO, "tools", "install_hooks.py")
FETCH_MUSIC_BANK = os.path.join(p.REPO, "tools", "music", "fetch_bank.py")
FETCH_ITEM_ICONS = os.path.join(p.REPO, "tools", "interface_art", "fetch_item_icons.py")
FETCH_ITEM_PAYLOADS = os.path.join(p.REPO, "tools", "items", "fetch_payloads.py")
FETCH_WORN_PAYLOADS = os.path.join(p.REPO, "tools", "garments", "fetch_payloads.py")
ACE_WORLD = os.path.join(p.REPO, "tools", "ace_world.py")
LFS_CREDENTIAL = os.path.join(p.REPO, "tools", "lfs_credential.py")


# --- individual steps ----------------------------------------------------------------
def preflight():
    """Report the toolchain; return dict of what's available. Fatal only on git/dotnet."""
    if not p.which("git"):
        p.die("git not on PATH.")
    if not p.which("dotnet"):
        p.die("dotnet SDK not on PATH (needed for datpipe/wizard). Install .NET 10 SDK.")
    msbuild = p.find_msbuild()
    if not msbuild:
        p.warn("MSBuild not found via vswhere -- the x86 bridge build will be skipped "
               "(install VS 2022/2026 with the C++ workload).")
    elif not p.has_vc_toolset():
        p.warn("no VS v143+ C++ toolset detected -- the bridge vcxproj targets v143 (and "
               "auto-falls-back to v145 on VS 2026); add a C++ toolset via the VS installer "
               "if the bridge build fails.")
    if not p.which("gh"):
        p.warn("gh (GitHub CLI) not found -- the UE engine fork "
               "(lack435/UnrealEngine) is Epic-gated: cloning it needs GitHub creds whose "
               "account is linked to Epic Games with the UE EULA accepted (gh auth login, or git "
               "credential manager). Without that, the engine clone 404s.")
    return {"msbuild": msbuild}


def _has_dotnet10():
    """dotnet with a 10.x SDK actually installed (datpipe/wizard target net10.0). Mere
    presence of any dotnet is not enough."""
    if not p.which("dotnet"):
        return False
    rc, out = p.capture(["dotnet", "--list-sdks"])
    return rc == 0 and any(line.strip().startswith("10.") for line in out.splitlines())


def report_windows_long_paths():
    """Warn about the machine opt-in; setup never changes Windows policy."""
    if os.name != "nt":
        return
    import winreg

    key_path = r"SYSTEM\CurrentControlSet\Control\FileSystem"
    enabled = False
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, key_path) as key:
            enabled = winreg.QueryValueEx(key, "LongPathsEnabled")[0] == 1
    except OSError:
        pass
    if not enabled:
        p.warn("Windows LongPathsEnabled is not 1 (or could not be read); deeply nested "
               "build/bundle paths may fail. To enable, run as Administrator: "
               f'reg add "HKLM\\{key_path}" /v LongPathsEnabled /t REG_DWORD /d 1 /f')


def report_prereqs():
    """Report the BASE toolchain setup.bat assumes (it can't install these itself), so a
    newcomer can see what to install before the long run. Returns True iff all present.
    `setup.bat --check`."""
    msbuild = p.find_msbuild()
    checks = [
        (True, f"Python {sys.version.split()[0]} (running this)", ""),
        (bool(p.which("git")), "git", "install Git for Windows"),
        (_has_dotnet10(), ".NET 10 SDK", "install the .NET 10 SDK (an older SDK will not build net10.0)"),
        (bool(msbuild), "Visual Studio + MSBuild (Desktop C++ workload)", "install VS 2022/2026 + Desktop C++"),
        (p.has_vc_toolset() if msbuild else False, "VS C++ toolset v143 or newer (the x86 bridge targets v143, falls back to v145)",
         "add 'MSVC v143' (or newer) in the VS installer"),
        (bool(p.which("gh")), "gh CLI (for the UE engine-fork clone)",
         "install gh + `gh auth login`"),
        (os.path.isdir(p.DAT_RETAIL), f"retail DATs at {p.DAT_RETAIL} (run/export only, not build)",
         "install the AC client (the DAT source)"),
    ]
    p.log("base prerequisites (install these first; setup.bat provisions everything else):")
    for ok, name, fix in checks:
        p.log(f"  [{'OK  ' if ok else 'MISS'}] {name}" + ("" if ok else f"  ->  {fix}"))
    report_windows_long_paths()
    # Third-party rendering plugins (ADR 0042). The AMD DLLs are provisioned automatically;
    # the NVIDIA package is licence-gated, so a MISS here prints the exact download + command
    # a developer (or their coding agent) needs -- it is optional and never fails the run.
    p.log("third-party rendering plugins (setup.bat provisions AMD; NVIDIA is yours to download):")
    third_party_plugins.print_status()
    p.log("IMPORTANT: the UE engine fork (lack435/UnrealEngine) is Epic-gated -- your GitHub "
          "account MUST be linked to Epic Games (accept the UE EULA at unrealengine.com/account) or "
          "the clone 404s even with gh authenticated. This is not auto-detectable; verify it yourself.")
    p.log("setup.bat then provisions: engine clone+build+tools, deps, DAT cache, "
          "bridge/datpipe/wizard, nightly. An ACE server is needed only to RUN, not build.")
    # gh/DATs are non-fatal to a build-only run; the hard gate is git + dotnet10 + VS/C++.
    required = [checks[1], checks[2], checks[3], checks[4]]
    return all(ok for ok, _, _ in required)


def install_python_deps(with_re):
    pkgs = (list(CORE_PIP) + (MCP_PIP if os.path.isfile(MCP_SERVER) else [])
            + (RE_PIP if with_re else []))
    p.run([sys.executable, "-m", "pip", "install", "--quiet", *pkgs])
    installed = ", ".join(pkgs)
    # Harness-specific deps (tree-sitter for the source-hygiene guard) are pinned in one file that
    # CI installs too, so a fresh clone and the CI runner stay in lockstep with no manual step.
    if os.path.isfile(HARNESS_REQUIREMENTS):
        p.run([sys.executable, "-m", "pip", "install", "--quiet", "-r", HARNESS_REQUIREMENTS])
        installed += " + tools/harness/requirements.txt"
    p.log(f"pip deps installed: {installed}")


def install_git_hooks():
    if os.path.exists(INSTALL_HOOKS):
        p.run([sys.executable, INSTALL_HOOKS], check=False)


def cache_dats():
    missing = copy_dats.copy_dats()
    if missing:
        p.warn("DAT source incomplete; asset export will be limited until the retail "
               f"install ({p.DAT_RETAIL}) is available and copy_dats.py re-run.")


def provision_third_party_plugins(nvidia_zip):
    """ADR 0042: fetch the AMD FSR signed DLLs (mandatory -- the tracked plugin does not
    build without them) and install the NVIDIA plugins from the developer's own download
    when one is given or found. NVIDIA is optional: a missing, partial or wrong-release
    package found by discovery only warns with instructions; an explicitly named bad zip,
    or a failure of the install itself (path in use, disk full), is a real error. Must run
    BEFORE the editor build, which compiles the project plugins."""
    try:
        third_party_plugins.provision(nvidia_zip=nvidia_zip)
    except OSError as exc:
        # An environment failure, not a bad package: a download error (URLError is an
        # OSError), a permissions/disk error writing under ue/Plugins/third_party, or a DLL
        # still mapped by an open editor blocking the swap.
        raise RuntimeError(
            f"third-party plugins: installing failed -- {exc}\n  The AMD FSR signed DLLs are "
            "fetched from AMD's FidelityFX SDK repository and the tracked FSR plugin does not build "
            "without them. A download error means check the network/proxy; a permission or "
            "in-use error means close the editor / free the path. The step is idempotent: "
            "re-run setup.bat, or `py tools/third_party_plugins.py provision` on its own.") from exc


def build_engine_step(config, skip_engine):
    if skip_engine:
        p.log("engine: --skip-engine set, skipping build")
        return
    build_engine.build(config=config)


def build_components(msbuild):
    # datpipe + wizard (.NET).
    p.run(["dotnet", "build", os.path.join(p.REPO, "datpipe"), "-c", "Release",
           "-v", "minimal", "--nologo"], cwd=p.REPO)
    p.run(["dotnet", "build", os.path.join(p.REPO, "wizard", "ACSetupWizard.csproj"),
           "-c", "Release", "-v", "minimal", "--nologo"], cwd=p.REPO)
    # bridge (x86) -- needs MSBuild, and each output not loaded by a running process (the
    # client holds acbridge.dll; a hosted session keeps MattekarHost.exe running).
    if not msbuild:
        p.warn("skipping bridge build (no MSBuild).")
        return
    skipped = set()
    for project, output in p.HOST_BINARIES:
        proj = os.path.splitext(project)[0]
        if p.output_in_use(os.path.join(p.BRIDGE_OUT, output)):
            p.warn(f"this checkout's {output} is in use by a running process; skipping {proj}.")
            skipped.add(proj)
            continue
        # The host waits for the shared section named by the protocol version the bridge DLL
        # publishes, so it must never be newer than the DLL left on disk.
        if proj == "achost" and "acbridge" in skipped:
            p.warn(f"skipping {output} too: it must match the protocol of the skipped bridge DLL.")
            continue
        p.run([msbuild, os.path.join(p.REPO, "bridge", project),
               "/p:Configuration=Release", "/p:Platform=Win32", "/v:minimal", "/nologo"],
              cwd=p.REPO)


def fetch_re_tools():
    fetch_tools.fetch_all()


def pull_lfs_objects():
    """ADR 0053: this repository's LFS objects live on the private art repository's LAN-only server. Point
    this checkout's git at the art repository credential in the Windows Credential Manager, then pull the
    objects a clone made without them (GIT_LFS_SKIP_SMUDGE=1) is missing. It only warns: without them the
    world art is pointer files. A checkout without the helper (the public mirror) skips it."""
    if not os.path.isfile(LFS_CREDENTIAL):
        return
    p.run([sys.executable, "-B", "-m", "tools.lfs_credential", "install"], cwd=p.REPO, check=False)
    if p.run(["git", "lfs", "pull"], cwd=p.REPO, check=False) != 0:
        p.warn("LFS objects not pulled -- the world art is pointer files until they are. On the LAN, add the "
               "art repository credential (docs/setup.md) and run `git lfs pull`.")


def configure_art_lab_credential():
    """Point the art-lab checkout beside this one, when there is one, at the same art repository credential, so
    pushing an art-lab branch (and its LFS objects) never waits on a Git Credential Manager prompt that an
    agent session cannot answer. The public mirror has neither the helper nor the sibling lookup, so it
    returns before importing that."""
    if not os.path.isfile(LFS_CREDENTIAL):
        return
    from sibling_checkout import ART_LAB, sibling_checkout  # noqa: PLC0415 -- private, absent from the mirror
    art_lab = sibling_checkout(ART_LAB)
    if not os.path.exists(os.path.join(art_lab, ".git")):
        return
    p.run([sys.executable, "-B", "-m", "tools.lfs_credential", "install", str(art_lab)], cwd=p.REPO, check=False)


def fetch_music_bank():
    """ADR 0048: the music recordings live in the private art repository's LFS store, fetched
    by the hashes in the tracked manifest. It needs that repository's credential, so it never
    fails the run: without one the product builds and runs, only without music. A checkout
    without the fetch tool (the public mirror) skips it."""
    if not os.path.isfile(FETCH_MUSIC_BANK):
        return
    rc = p.run([sys.executable, "-m", "tools.music.fetch_bank"], cwd=p.REPO, check=False)
    if rc != 0:
        p.warn("music bank not fetched -- the game runs without music until it is. Add the art "
               "repository credential (docs/setup.md) and run `py -m tools.music.fetch_bank`.")


def fetch_item_icons():
    """ADR 0051: the Remastered item icon textures live in the same art-lab LFS store, fetched by the
    hashes in the tracked provenance.json. Like the music bank it only warns: without them the
    inventory shows the retail icons. A checkout without the fetch tool (the public mirror) skips it."""
    if not os.path.isfile(FETCH_ITEM_ICONS):
        return
    rc = p.run([sys.executable, "-m", "tools.interface_art.fetch_item_icons"], cwd=p.REPO, check=False)
    if rc != 0:
        p.warn("item icon textures not fetched -- the inventory shows retail icons until they are. Add "
               "the art repository credential (docs/setup.md) and run `py -m tools.interface_art.fetch_item_icons`.")


def fetch_item_payloads():
    """ADR 0052: the Remastered item payloads live in the same art-lab LFS store, fetched by the hashes in
    the tracked Items/manifest.json. Like the icons it only warns: without them items draw their retail
    meshes. A checkout without the fetch tool (the public mirror) skips it."""
    if not os.path.isfile(FETCH_ITEM_PAYLOADS):
        return
    rc = p.run([sys.executable, "-m", "tools.items.fetch_payloads"], cwd=p.REPO, check=False)
    if rc != 0:
        p.warn("item payloads not fetched -- items draw their retail meshes until they are. Add the art "
               "repository credential (docs/setup.md) and run `py -m tools.items.fetch_payloads`.")


def fetch_worn_payloads():
    """ADR 0056: the promoted worn garments and pieces are fetched the same way, by the hashes in the tracked
    Worn/manifest.json. It only warns: without them worn clothing draws Restored."""
    if not os.path.isfile(FETCH_WORN_PAYLOADS):
        return
    rc = p.run([sys.executable, "-m", "tools.garments.fetch_payloads"], cwd=p.REPO, check=False)
    if rc != 0:
        p.warn("worn payloads not fetched -- worn clothing draws Restored until they are. Add the art "
               "repository credential (docs/setup.md) and run `py -m tools.garments.fetch_payloads`.")


def fetch_ace_world():
    """The ACE world database dump from the latest ACE-World-16PY-Patches release, and the weenie index over
    it (tools/ace_world.py): the weenie lookups and the icon ranking read it. It only warns: without it
    everything builds and runs except those lookups."""
    if not os.path.isfile(ACE_WORLD):
        return
    if p.run([sys.executable, "-B", "-m", "tools.ace_world", "fetch"], cwd=p.REPO, check=False) != 0:
        p.warn("ACE world database not fetched -- weenie lookups fail until it is. Run "
               "`py -m tools.ace_world fetch` when GitHub is reachable.")


def nightly_task_name(repo=p.REPO):
    """The scheduled task name for the checkout at `repo`, e.g. 'Mattekar nightly (C_dev_mattekar
    1a2b3c4d)'. Task Scheduler treats a backslash as a folder separator, so the path is flattened
    for reading, and a hash of the whole path keeps two paths that flatten alike apart."""
    path = os.path.normcase(os.path.abspath(repo))
    flat = "".join(c if c.isalnum() or c in "-." else " " for c in os.path.abspath(repo))
    digest = hashlib.sha256(path.encode("utf-8")).hexdigest()[:8]
    return f"{LEGACY_NIGHTLY_TASK} ({'_'.join(flat.split())} {digest})"


def nightly_time(text):
    """argparse type for --nightly-at: a 24-hour HH:MM that schtasks /st accepts."""
    hours, sep, minutes = text.partition(":")
    if not (sep and hours.isdigit() and minutes.isdigit() and len(minutes) == 2
            and int(hours) < 24 and int(minutes) < 60):
        raise argparse.ArgumentTypeError(f"{text!r} is not a 24-hour HH:MM time")
    return f"{int(hours):02d}:{minutes}"


def task_runs_script(task_xml, script):
    """True when a schtasks /query /xml document has an Exec action naming `script` as its command
    or one of its arguments (compared as a normalized, case-insensitive path, the way Windows
    resolves it). An unparsable document runs nothing we know of, so it is never retired."""
    try:
        root = ElementTree.fromstring(task_xml)
    except ElementTree.ParseError:
        return False
    # Task Scheduler paths are Windows paths wherever this runs (the harness also runs on Linux).
    wanted = ntpath.normcase(ntpath.normpath(script))
    for exec_action in root.iter():
        if exec_action.tag.rpartition("}")[2] != "Exec":
            continue
        line = " ".join(child.text or "" for child in exec_action
                        if child.tag.rpartition("}")[2] in ("Command", "Arguments"))
        for quoted, bare in re.findall(r'"([^"]*)"|(\S+)', line):
            if ntpath.normcase(ntpath.normpath(quoted or bare)) == wanted:
                return True
    return False


def retire_legacy_nightly():
    """Delete the old shared-name task when it runs THIS checkout's refresh; one that runs another
    checkout's is left for that checkout's next setup to retire."""
    query = subprocess.run(["schtasks", "/query", "/tn", LEGACY_NIGHTLY_TASK, "/xml"],
                           capture_output=True, text=True, check=False)
    if query.returncode != 0 or not task_runs_script(query.stdout, SETUP_REFRESH):
        return
    if p.run(["schtasks", "/delete", "/f", "/tn", LEGACY_NIGHTLY_TASK], check=False) == 0:
        p.log(f"retired the old '{LEGACY_NIGHTLY_TASK}' task (replaced by this checkout's own)")
    else:
        p.warn(f"could not delete the old '{LEGACY_NIGHTLY_TASK}' task, which also runs this "
               "checkout's refresh; delete it by hand (schtasks /delete /tn \"Mattekar nightly\").")


def register_nightly(start_at=DEFAULT_NIGHTLY_AT):
    """Register this checkout's asset-refresh task via schtasks (interactive, no stored
    password). Idempotent (/f overwrites this checkout's own task, never another's)."""
    if os.name != "nt":
        p.warn("not Windows; skipping nightly task registration.")
        return
    user = os.environ.get("USERNAME", "")
    domain = os.environ.get("USERDOMAIN", "")
    ru = f"{domain}\\{user}" if domain else user
    task = nightly_task_name()
    # --nightly-log tees the full console stream to ue/Saved/Logs/nightly_launcher.log so
    # an early crash (before setup_and_refresh's own summary log) still leaves a breadcrumb
    # -- the behavior the removed nightly.cmd provided.
    tr = f'"{sys.executable}" "{SETUP_REFRESH}" --nightly-log'
    rc = p.run(["schtasks", "/create", "/f", "/tn", task, "/sc", "daily",
                "/st", start_at, "/ru", ru, "/it", "/tr", tr], check=False)
    if rc != 0:
        p.warn(f"could not register the nightly task (schtasks rc {rc}) -- often an elevation/"
               "domain-account issue. Run setup.bat from a normal session, or register it by hand "
               "(see docs/setup.md).")
        return
    p.log(f"nightly task '{task}' registered for {start_at}")
    retire_legacy_nightly()


def verify_mcp():
    if not os.path.isfile(MCP_SERVER):
        return
    rc = p.run([sys.executable, MCP_SERVER, "--selftest"], check=False)
    if rc != 0:
        p.warn(f"mcp selftest failed (rc {rc}) -- the `mcp` package may be missing/broken; "
               "the MCP debug server (mcp/ac_mcp_server.py) will not run.")


# --- orchestrator --------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description="Bootstrap a fresh Mattekar clone (ADR 0009).")
    ap.add_argument("--with-re", action="store_true",
                    help="also install frida + RE toolchain (Ghidra/cvdump/x64dbg/JDK)")
    ap.add_argument("--skip-engine", action="store_true",
                    help="skip the (long) UE engine build")
    ap.add_argument("--config", default=build_engine.EDITOR_CONFIG,
                    help="editor build config (default Development)")
    ap.add_argument("--no-nightly", action="store_true",
                    help="do not register the nightly scheduled task")
    ap.add_argument("--nightly-at", type=nightly_time, default=DEFAULT_NIGHTLY_AT, metavar="HH:MM",
                    help=f"when this checkout's nightly runs (default {DEFAULT_NIGHTLY_AT}); stagger a "
                         "second checkout so the two refreshes do not build at once")
    ap.add_argument("--check", action="store_true",
                    help="report the base prerequisites and exit (no provisioning)")
    ap.add_argument("--nvidia-zip", default=None, metavar="ZIP",
                    help="your own download of the NVIDIA DLSS/Streamline UE plugin package "
                         "(ADR 0042; licence-gated, so setup cannot fetch it). Also found via "
                         "MATTEKAR_NVIDIA_DLSS_ZIP or %%USERPROFILE%%\\Downloads.")
    args = ap.parse_args()

    if args.check:
        sys.exit(0 if report_prereqs() else 1)

    p.log(f"bootstrap start (repo={p.REPO}, with_re={args.with_re}, "
          f"skip_engine={args.skip_engine})")
    env = preflight()
    install_python_deps(args.with_re)
    install_git_hooks()
    cache_dats()
    if args.with_re:
        fetch_re_tools()
    provision_third_party_plugins(args.nvidia_zip)
    pull_lfs_objects()
    configure_art_lab_credential()
    fetch_music_bank()
    fetch_item_icons()
    fetch_item_payloads()
    fetch_worn_payloads()
    fetch_ace_world()
    build_engine_step(args.config, args.skip_engine)
    build_components(env["msbuild"])
    if not args.no_nightly:
        register_nightly(args.nightly_at)
    verify_mcp()
    # Honest rollup: several steps warn-and-continue (bridge skipped, DAT missing, nightly
    # denied, mcp selftest). Do NOT print a bare "OK" over them -- surface what was skipped.
    warns = p.warnings()
    if warns:
        p.log(f"BOOTSTRAP finished with {len(warns)} warning(s) -- review; some steps were skipped:")
        for w in warns:
            p.log("  - " + w)
    else:
        p.log("BOOTSTRAP OK -- fresh clone fully provisioned.")
    p.log("Run the stack with `py re/tools/frida/ac_login.py --bridge` "
          "(native login; no frida needed).")


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as e:
        p.die(str(e), code=1)
