#!/usr/bin/env python3
"""MSBuild-based build and CI-parity check runners for the stack tools.

Split out of stack_tools.py: locating MSBuild/vcvarsall, the compile-only bridge
build, the IPC-contract + channel-policy compile, and the offline harness / lint /
whitespace check runners. All offline (no live client needed). The OS-level
dependencies -- the subprocess runner, process enumeration, and the shared
paths/timeouts -- are imported downhill from stack_process.
"""
import glob
import json
import os
import subprocess
import sys
import time

_STACK_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _STACK_TOOLS_DIR not in sys.path:
    sys.path.insert(0, _STACK_TOOLS_DIR)

from stack_process import ROOT, BRIDGE_VCXPROJ, BUILD_TIMEOUT, _run, client_pids


VSWHERE = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                       "Microsoft Visual Studio", "Installer", "vswhere.exe")
_msbuild_cache = [None]
_vcvarsall_cache = [None]


def _timeout_error(timeout=BUILD_TIMEOUT):
    return (f"did not finish within {timeout:g}s and was stopped: not a failure of the step itself; "
            "the machine may be busy (an editor build, a bake), so run it again when it is idle")


def _step_result(rc, out, tail, timeout=BUILD_TIMEOUT):
    """One step's {ok, returncode, output_tail}. A step _run stopped at its timeout (returncode None) also
    carries timed_out and an error saying so (#4831), so it never reads as a step that ran and failed."""
    result = {"ok": rc == 0, "returncode": rc, "output_tail": out[-tail:]}
    if rc is None:
        result["timed_out"] = True
        result["error"] = _timeout_error(timeout)
    return result


def _note_timeouts(result, steps):
    """Name the steps that timed out at the top of a multi-step result, so a partial run is told
    apart from a failing one without reading each step."""
    timed_out = [name for name, step in steps.items() if step.get("timed_out")]
    if timed_out:
        result["timed_out"] = timed_out
        result["error"] = f"{', '.join(timed_out)} {steps[timed_out[0]]['error']}"
    return result


def _find_msbuild():
    if _msbuild_cache[0] and os.path.exists(_msbuild_cache[0]):
        return _msbuild_cache[0]
    if not os.path.exists(VSWHERE):
        raise FileNotFoundError(f"vswhere not found at {VSWHERE}")
    r = subprocess.run([VSWHERE, "-latest", "-requires", "Microsoft.Component.MSBuild",
                        "-find", r"MSBuild\**\Bin\MSBuild.exe"],
                       stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
    path = (r.stdout or "").strip().splitlines()
    if not path or not os.path.exists(path[0]):
        raise FileNotFoundError(f"vswhere found no MSBuild: {r.stdout!r} {r.stderr!r}")
    _msbuild_cache[0] = path[0]
    return path[0]


def _find_vcvarsall():
    if _vcvarsall_cache[0] and os.path.exists(_vcvarsall_cache[0]):
        return _vcvarsall_cache[0]
    if not os.path.exists(VSWHERE):
        raise FileNotFoundError(f"vswhere not found at {VSWHERE}")
    r = subprocess.run([VSWHERE, "-latest", "-products", "*", "-requires",
                        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                        "-find", r"VC\Auxiliary\Build\vcvarsall.bat"],
                       stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
    path = (r.stdout or "").strip().splitlines()
    if not path or not os.path.exists(path[0]):
        raise FileNotFoundError(f"vswhere found no vcvarsall.bat: {r.stdout!r} {r.stderr!r}")
    _vcvarsall_cache[0] = path[0]
    return path[0]


def _build_bridge(platform="Win32", configuration="Release"):
    """Compile-only build of acbridge.vcxproj -- NO eject/inject and no live client
    needed. The compile-only analog of rebuild_bridge: catches bridge build errors
    offline (mirrors what CI does) before pushing. MSBuild is located via vswhere
    (cached). If a client IS running, its injected acbridge.dll is locked, so the LINK
    can fail (LNK1168) even when the code compiles cleanly -- that case is reported
    distinctly so a lock isn't mistaken for a code error."""
    if platform not in ("Win32", "x64"):
        return {"ok": False, "error": "platform must be 'Win32' or 'x64'"}
    if configuration not in ("Release", "Debug"):
        return {"ok": False, "error": "configuration must be 'Release' or 'Debug'"}
    try:
        msbuild = _find_msbuild()
    except (FileNotFoundError, subprocess.TimeoutExpired) as e:
        return {"ok": False, "error": f"cannot locate MSBuild: {e}"}
    try:
        client_up = bool(client_pids())
    except OSError:
        client_up = None
    rc, out = _run([msbuild, BRIDGE_VCXPROJ, f"/p:Configuration={configuration}",
                    f"/p:Platform={platform}", "/nologo", "/v:m"], BUILD_TIMEOUT)
    result = {"configuration": configuration, "platform": platform, **_step_result(rc, out, 1600)}
    if rc is None:
        result["error"] = f"the acbridge build {_timeout_error()}"
    elif rc != 0:
        # LNK1168 = "cannot open <dll> for writing": the running client holds the injected
        # DLL. Match only that definitive linker error, not a generic "in use" phrase that
        # could be an unrelated pdb/obj lock.
        if client_up and "lnk1168" in out.lower():
            result["link_blocked_by_client"] = True
            result["error"] = ("the object code built but the LINK could not overwrite "
                               "acbridge.dll -- the running client has the injected DLL locked. "
                               "Close it (restart_client) or use rebuild_bridge (which ejects "
                               "first). Any compile errors above are authoritative.")
        else:
            result["error"] = "acbridge build failed (see output_tail)"
    return result


# ---- CI-parity checks (compile the contract/channel tests; run the offline harness) ----
CONTRACT_SRC = os.path.join(ROOT, "shared", "tests", "contract_assert.cpp")
CHANNEL_TEST_GLOB = os.path.join(ROOT, "bridge", "tests", "*_channel_test.cpp")
POLICY_TEST_GLOB = os.path.join(ROOT, "bridge", "tests", "*_policy_test.cpp")
SHARED_INC = os.path.join(ROOT, "shared", "include")
BRIDGE_INC = os.path.join(ROOT, "bridge", "src")
UE_PUBLIC_INC = os.path.join(
    ROOT, "ue", "Plugins", "AcBridge", "Source", "AcBridge", "Public")


def compile_contract_logic(arch="both"):
    """Compile the IPC-contract static_assert checks + the channel-policy tests exactly
    as the CI 'contract' job does (vcvarsall + cl /std:c++17 /EHsc /W4 /WX), for x86,
    x64, or both -- 'both' proves the shared-memory ABI is byte-identical across the
    32/64-bit process boundary. Runs the channel-policy test exes (they assert).
    Offline: no client/bridge needed. Compiles into a temp dir so the repo stays clean."""
    import shutil
    import tempfile
    reqs = ["x86", "x64"] if arch == "both" else [arch]
    reqs = [a for a in reqs if a in ("x86", "x64")]
    if not reqs:
        return {"ok": False, "error": "arch must be 'x86', 'x64', or 'both'"}
    try:
        vcvarsall = _find_vcvarsall()
    except (FileNotFoundError, subprocess.TimeoutExpired) as e:
        return {"ok": False, "error": f"cannot locate vcvarsall.bat: {e}"}
    cl = ("cl /std:c++17 /EHsc /W4 /WX /nologo /I \"{shared}\" /I \"{bridge}\" "
          "/I \"{ue_public}\" \"{src}\" "
          "/Fe:{exe}")
    results = {}
    overall = True
    channel_tests = sorted(
        glob.glob(CHANNEL_TEST_GLOB) + glob.glob(POLICY_TEST_GLOB))
    if not channel_tests:
        return {"ok": False, "error": "no bridge channel-policy tests found"}
    for a in reqs:
        outdir = tempfile.mkdtemp(prefix=f"ac_contract_{a}_")
        try:
            # Run via a temp .bat, not `cmd /c "long && chain"`: subprocess backslash-
            # escapes the embedded quotes around the vcvarsall path, which cmd does not
            # understand ('"...vcvarsall.bat"' is not recognized). Batch parsing quotes
            # correctly. `|| exit /b 1` propagates the first failing step's code.
            bat = os.path.join(outdir, "build.bat")
            lines = ["@echo off",
                     f'call "{vcvarsall}" {a} || exit /b 1',
                     f'cd /d "{outdir}" || exit /b 1',  # vcvarsall changes cwd; go back so /Fe + exe runs resolve
                       cl.format(shared=SHARED_INC, bridge=BRIDGE_INC,
                                 ue_public=UE_PUBLIC_INC, src=CONTRACT_SRC,
                                 exe=f"contract_{a}.exe") + " || exit /b 1"]
            for index, source in enumerate(channel_tests):
                exe = f"channel_{index}_{a}.exe"
                lines.append(cl.format(
                    shared=SHARED_INC, bridge=BRIDGE_INC,
                    ue_public=UE_PUBLIC_INC, src=source, exe=exe)
                    + " || exit /b 1")
                # .\ is required when NoDefaultCurrentDirectoryInExePath is set.
                lines.append(f".\\{exe} || exit /b 1")
            with open(bat, "w", encoding="utf-8") as fh:
                fh.write("\r\n".join(lines) + "\r\n")
            rc, out = _run(["cmd", "/c", bat], BUILD_TIMEOUT, cwd=outdir)
            results[a] = _step_result(rc, out, 1000)
            overall = overall and rc == 0
        finally:
            shutil.rmtree(outdir, ignore_errors=True)
    return _note_timeouts({"ok": overall, "arches": results,
                           "note": "mirrors CI 'contract' job: static_assert ABI + channel-policy tests at /W4 /WX"},
                          results)


def run_harness_logic():
    """Run the offline Python checks exactly as CI's Linux job does: unittest discovery over
    tools/harness, the public-export tests and private-material guard (over the working tree,
    so uncommitted work counts), the synthetic-fixture replay (replay_fixture.py with the CI
    flags), and the lighting-calibration probe. Fully offline -- no client, bridge, or UE. Read the step arguments from the current checkout on every call,
    even when an MCP registration retains this function across a checkout update.
    Returns per-step pass/fail so a failure is pinpointed."""
    steps_path = os.path.join(ROOT, "stack", "harness_steps.json")
    try:
        with open(steps_path, encoding="utf-8") as source:
            current_steps = json.load(source)
        if not isinstance(current_steps, list) or not current_steps:
            raise ValueError("expected a non-empty list of harness steps")
        for name, args in current_steps:
            if (not isinstance(name, str) or not name or not isinstance(args, list)
                    or not args or not all(isinstance(arg, str) for arg in args)):
                raise ValueError("each harness step needs a name and an argument list")
    except (OSError, TypeError, ValueError) as exc:
        return {"ok": False, "steps": {},
                "error": f"cannot read current harness steps from {steps_path}: {exc}"}
    steps = {}
    overall = True
    for name, args in current_steps:
        rc, out = _run([sys.executable, *args], BUILD_TIMEOUT, cwd=ROOT)
        steps[name] = _step_result(rc, out, 1000)
        overall = overall and rc == 0
    return _note_timeouts({"ok": overall, "steps": steps,
                           "note": "mirrors CI's offline Python checks; the steps are "
                                   "stack/harness_steps.json"}, steps)


CHECK_STEPS = [
    ("ascii", [sys.executable, "-B", "tools/check_ascii.py"]),
    ("diff_check", ["git", "diff", "--check"]),
    ("diff_check_staged", ["git", "diff", "--cached", "--check"]),
]


def _git_checkout(path):
    """(common git dir, top level) of the checkout containing `path`, or None if not one."""
    try:
        r = subprocess.run(["git", "-C", path, "rev-parse", "--path-format=absolute",
                            "--git-common-dir", "--show-toplevel"],
                           stdin=subprocess.DEVNULL, capture_output=True, text=True,
                           timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return None
    lines = (r.stdout or "").strip().splitlines()
    if r.returncode != 0 or len(lines) != 2:
        return None
    return tuple(os.path.realpath(line) for line in lines)


ART_LAB_COMPANION = "art-lab"
_TOOLS_DIR = os.path.join(ROOT, "tools")
# This checkout's ASCII checker, by absolute path: a companion has no copy of its own.
_ASCII_CHECKER = os.path.join(_TOOLS_DIR, "check_ascii.py")


def _art_lab_path(home):
    """Where the art-lab checkout is for the product checkout `home` (tools/sibling_checkout.py:
    MATTEKAR_ART_LAB, else beside the main checkout)."""
    if _TOOLS_DIR not in sys.path:
        sys.path.insert(0, _TOOLS_DIR)
    from sibling_checkout import ART_LAB, sibling_checkout
    return str(sibling_checkout(ART_LAB, checkout=home))


def _same_repository(first, second):
    return first is not None and second is not None and (
        os.path.normcase(first[0]) == os.path.normcase(second[0]))


def resolve_lint_target(repo_root=None, companion=None, home=None):
    """(top level, companion) of the checkout a lint step runs in. By default `home` (the
    checkout this server runs from); `repo_root` may name that repository or one of its git
    worktrees (#2035: an agent in a worktree lints its own tree). The art-lab companion
    (#4827) is named with companion="art-lab", or by passing the art-lab checkout or one of
    its worktrees as repo_root; companion is then "art-lab", else None. Anything else raises
    ValueError, so the tool can never be pointed at an arbitrary directory."""
    home = home or ROOT
    if companion is not None and companion != ART_LAB_COMPANION:
        raise ValueError(f"unknown companion {companion!r}; the only one is "
                         f"{ART_LAB_COMPANION!r}")
    if repo_root is not None and not str(repo_root).strip():
        # An explicit empty path must not quietly lint the server's checkout instead.
        raise ValueError("repo_root is empty; omit it to lint this checkout")
    if repo_root is None and companion is None:
        return home, None
    art_lab_path = _art_lab_path(home)
    art_lab = _git_checkout(art_lab_path)
    if repo_root is None:
        if art_lab is None:
            raise ValueError(f"no art-lab git checkout at {art_lab_path} (set MATTEKAR_ART_LAB "
                             "to its path, or pass repo_root)")
        return art_lab[1], ART_LAB_COMPANION
    theirs = _git_checkout(os.path.abspath(repo_root))
    if companion is None and _same_repository(theirs, _git_checkout(home)):
        return theirs[1], None
    if _same_repository(theirs, art_lab):
        return theirs[1], ART_LAB_COMPANION
    if companion is not None:
        raise ValueError(f"repo_root {repo_root!r} is not the art-lab checkout at "
                         f"{art_lab_path} or one of its git worktrees")
    raise ValueError(f"repo_root {repo_root!r} is not this repository, the art-lab companion "
                     "or one of their git worktrees")


# The gates that apply to a companion checkout: the ASCII checker (this checkout's, run with
# the companion as its working directory) and git whitespace. The source-hygiene guard
# ratchets this repository's own tree and baseline, so it is skipped there.
_COMPANION_STEPS = ("ascii", "diff_check", "diff_check_staged")


def _companion_steps(steps_spec):
    steps, skipped = [], []
    for name, argv, tail in steps_spec:
        if name not in _COMPANION_STEPS:
            skipped.append(name)
            continue
        if name == "ascii":
            argv = [sys.executable, "-B", _ASCII_CHECKER]
        steps.append((name, argv, tail))
    return steps, skipped


def _run_steps(steps_spec, repo_root, default_tail, companion=None):
    started = time.perf_counter()
    try:
        root, companion = resolve_lint_target(repo_root, companion)
    except ValueError as exc:
        return None, {"ok": False, "error": str(exc)}
    skipped = []
    if companion:
        steps_spec, skipped = _companion_steps(steps_spec)
    steps = {}
    overall = True
    for name, argv, tail in steps_spec:
        tail = tail or default_tail
        step_started = time.perf_counter()
        rc, out = _run(argv, BUILD_TIMEOUT, cwd=root, output_limit=max(2000, tail))
        steps[name] = {**_step_result(rc, out, tail),
                       "elapsed_seconds": round(time.perf_counter() - step_started, 3)}
        overall = overall and rc == 0
    result = {"ok": overall, "repo_root": root, "steps": steps,
              "elapsed_seconds": round(time.perf_counter() - started, 3)}
    if companion:
        result["companion"] = companion
    if skipped:
        result["skipped_steps"] = skipped
    return root, _note_timeouts(result, steps)


def run_checks_logic(repo_root=None, companion=None):
    """Run the repo lint gates exactly as CI / the pre-commit hook do: the ASCII-only
    checker over the working tree plus git whitespace checks on unstaged AND staged
    changes, in this checkout, (repo_root) one of its git worktrees, or the art-lab
    companion (companion="art-lab", or its path as repo_root). Fully offline.
    Returns per-step pass/fail with output tails."""
    root, result = _run_steps([(name, argv, None) for name, argv in CHECK_STEPS],
                              repo_root, 1000, companion)
    if root is not None:
        result["note"] = ("mirrors the CI ASCII job + git whitespace checks (working tree "
                          "and staged)")
    return result


# The fast post-edit lint bundle: the run_checks gates PLUS the source-hygiene guard (file
# size / unity file-scope using-namespace / multi-UCLASS-per-header / function-length ratchet,
# the pipeline's atomic-JSON-writer rule, unconditional NativeTick widget pushes, and vendor
# upscaler Build.cs links).
# Kept separate
# from the ~minutes-long full harness so an agent can run it after every C++ change. The
# guard's per-step tail is larger so a batch of violations is not truncated.
LINT_STEPS = [
    ("ascii", [sys.executable, "-B", "tools/check_ascii.py"], 1000),
    ("diff_check", ["git", "diff", "--check"], 1000),
    ("diff_check_staged", ["git", "diff", "--cached", "--check"], 1000),
    ("source_hygiene",
     [sys.executable, "-B", "-m", "unittest", "tools.harness.test_source_hygiene_guard"],
     4000),
    # What the public mirror would publish from the working tree (CI's "Scan exported files for
    # private material"): a link into a doc it does not export, a private host or path.
    ("public_export_guard",
     [sys.executable, "-B", "tools/public_export/guard.py", "--working-tree"], 2000),
]


def verify_lint_logic(repo_root=None, companion=None):
    """Run the fast offline lint bundle an agent should use after editing files: the ASCII
    and git-whitespace gates plus the source-hygiene guard (rejects new oversized files in
    C++ -- the UE plugin and the x86 bridge -- Python, and C#; file-scope `using namespace` and
    multi-UCLASS headers in the UE plugin; .cpp, Python or C# functions over 400 lines; JSON writes in pipeline code that bypass the shared atomic
    writer; unconditional NativeTick widget pushes; and Build.cs links to the vendor upscaler
    plugins), and the public-export guard (what the public mirror would publish from the working
    tree: no link into a doc it does not export, no private host or path), in this checkout or
    (repo_root) one of its git worktrees. For the art-lab companion (companion="art-lab", or its
    path as repo_root) only the ASCII and whitespace gates run; the guards are this repository's
    own and are reported in skipped_steps.
    Seconds, not the minutes the full harness takes. Returns per-step pass/fail with tails."""
    root, result = _run_steps(LINT_STEPS, repo_root, 1000, companion)
    if result.get("companion"):
        result["note"] = ("companion lint: ASCII + git whitespace (working tree and staged); "
                          "the source-hygiene and public-export guards are this repository's own and are "
                          "skipped")
    elif root is not None:
        result["note"] = ("post-edit lint: ASCII + git whitespace (working tree and staged) "
                          "+ the source-hygiene guard (file size / unity using-namespace / "
                          "multi-UCLASS / function length / atomic JSON writer) + the "
                          "public-export guard")
    return result
