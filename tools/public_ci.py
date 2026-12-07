"""The public repository's CI checks, runnable in any checkout of the public tree.

    python tools/public_ci.py

.github/workflows/public-ci.yml runs this on ubuntu-latest. Everything here is portable:
byte-level gates, the Python suites, the synthetic-fixture replays and a syntax check of
the Frida probes. The Win32 bridge, the UE Win64 target and setup are not covered; they
need MSVC, the engine fork and retail DATs, so maintainers build them privately.

Every step is required: a missing path, or a suite that discovers no tests, fails. The
node steps need `node` on PATH. Outside CI (no CI environment variable) they are skipped
with a note when it is absent; under CI a missing node fails.
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
FIXTURE = "tools/harness/fixtures/synthetic-original-view.json"

# (start dir, runner module, extra args). The harness is ~1,800 tests: its parallel runner keeps
# the same discovery and verdict at a fraction of the serial wall time, which matters because
# private CI and sync.py run this whole gate too.
SUITES = [
    ("tools/harness", "tools.harness.parallel", ["-t", "."]),
    ("tests/envcells", "unittest", []),
    ("tests/runtime_content", "unittest", []),
    ("tests/terrain", "unittest", []),
]
SCRIPTS = [
    ["tools/check_ascii.py"],
    ["tools/check_vendored_binaries.py"],
    ["tools/test_check_vendored_binaries.py"],
    ["tools/test_commit_charge.py"],
    ["tools/harness/replay_fixture.py", FIXTURE, "--require-in-world", "--min-frames", "2",
     "--combat-target", "--require-channels", "--require-mirror-transitions",
     "--require-activation"],
    ["tools/harness/lighting_probe.py", "--fixture", FIXTURE,
     "--baseline", "tools/harness/fixtures/lighting-baseline.json"],
]
SKIPPED_OUT_ENV = "MATTEKAR_HARNESS_SKIPPED_OUT"
PROBES = "re/tools/frida"
NODE_TESTS = "tools/harness"  # *_policy_test.js: verdict policies shared with the probes


def _run(label, cmd, env):
    """Run one step, echo its output, and return (ok, tests_ran or None)."""
    print(f"[public-ci] {label}", flush=True)
    proc = subprocess.run(cmd, cwd=REPO, env=env, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")
    out = proc.stdout + proc.stderr
    sys.stdout.write(out)
    ran = re.findall(r"^Ran (\d+) tests? in ", out, re.M)
    return proc.returncode == 0, (int(ran[-1]) if ran else None)


def _node_steps():
    probes = sorted((REPO / PROBES).glob("*.js"))
    tests = sorted((REPO / NODE_TESTS).glob("*_policy_test.js"))
    if not probes or not tests:
        return [("node", None, f"{PROBES}/*.js or {NODE_TESTS}/*_policy_test.js (missing)")]
    node = shutil.which("node")
    if not node:
        if os.environ.get("CI"):
            return [("node", None, "node (not on PATH)")]
        print(f"[public-ci] SKIP node checks: node is not on PATH "
              f"({len(probes)} probes, {len(tests)} policy tests)")
        return []
    steps = [(f"node --check {p.relative_to(REPO).as_posix()}", [node, "--check", str(p)], None)
             for p in probes]
    steps += [(f"node {t.relative_to(REPO).as_posix()}", [node, str(t)], None) for t in tests]
    return steps


def main():
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    failed = []
    for script in SCRIPTS:
        if not (REPO / script[0]).is_file():
            failed.append(f"{script[0]} (missing)")
            continue
        ok, _ran = _run(" ".join(script), [sys.executable, "-B", *script], env)
        if not ok:
            failed.append(script[0])
    for start, runner, extra in SUITES:
        if not (REPO / start).is_dir():
            failed.append(f"{start} (missing)")
            continue
        verb = ["discover"] if runner == "unittest" else []
        cmd = [sys.executable, "-B", "-m", runner, *verb, "-s", start, *extra, "-p", "test_*.py"]
        # The private CI's export gate asks which harness tests skip here: a module it leaves
        # to this run must not (tools/public_export/gate_covered.py --check-skips).
        if runner == "tools.harness.parallel" and os.environ.get(SKIPPED_OUT_ENV):
            cmd += ["--skipped-out", os.environ[SKIPPED_OUT_ENV]]
        ok, ran = _run(" ".join(cmd[3:]), cmd, env)
        if not ok:
            failed.append(start)
        elif not ran:
            failed.append(f"{start} (no tests discovered)")
    for label, cmd, error in _node_steps():
        if error:
            failed.append(error)
            continue
        ok, _ran = _run(label, cmd, env)
        if not ok:
            failed.append(label)
    print("[public-ci] FAILED: " + ", ".join(failed) if failed
          else "[public-ci] all checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
