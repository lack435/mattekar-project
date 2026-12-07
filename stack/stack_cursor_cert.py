#!/usr/bin/env python3
"""ADR 0024 cursor-conformance certification runner for the stack tools (offline only).

Split out of stack_tools.py: grades cursor-cert scenarios via the checked-in CLI over
the offline 'list'/'replay' modes (the live 'pie'/'package'/'disabled' modes launch a
client and are refused here, since a subprocess-kill timeout could orphan it and lock
the account). The subprocess runner and shared paths/timeouts are imported downhill
from stack_process.
"""
import json
import os
import sys
import threading
import time

_STACK_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _STACK_TOOLS_DIR not in sys.path:
    sys.path.insert(0, _STACK_TOOLS_DIR)

from stack_process import ROOT, BUILD_TIMEOUT, _run


# ADR 0024 C1c-2: cursor-conformance certification via the checked-in CLI. Artifacts are kept
# under a gitignored, bounded, run-local directory (ADR 0024 sec.8 retention).
CURSOR_CERT_ARTIFACTS = os.path.join(ROOT, "test-results", "cursor-cert")
_CURSOR_CERT_TTL_SECONDS = 24 * 3600
_CURSOR_CERT_MAX_RUNS = 50
# The MCP tool is OFFLINE-ONLY. 'list' and 'replay' need no client. The live surfaces
# 'pie'/'package'/'disabled' LAUNCH a client, and a
# fixed subprocess-kill timeout could orphan it (locking the account server-side), so they
# are refused here -- run the checked-in CLI directly for a live/disabled certification.
_CURSOR_CERT_MCP_MODES = ("list", "replay")
_CURSOR_CERT_CLI_ONLY_MODES = ("pie", "package", "disabled")
_CURSOR_CERT_BOUNDARY_LEVELS = ("client", "bridge", "ue", "win32", "ownership")
_CURSOR_CERT_RESULT_SCHEMA = "mattekar.cursor-cert.result.v1"
_CURSOR_CERT_SCENARIOS_SCHEMA = "mattekar.cursor-cert.scenarios.v1"
# Serialize prune+create so concurrent MCP calls (anyio worker threads) cannot race the
# retention cap; the run dir itself is allocated atomically with mkdtemp. `_cursor_cert_active`
# holds the run dirs of IN-FLIGHT calls so the prune never deletes another live run's artifacts.
_cursor_cert_lock = threading.Lock()
_cursor_cert_active: set = set()


def _import_cursor_cert_runner():
    """Import the harness CLI module to reach its pure `build_certify_argv`. Mirrors the
    DISCIPLINE of cursor_cert_runner._import_mcp_module (insert a repo-relative dir + a FLAT
    import, to dodge the installed 'mcp' SDK name-clash) -- but for tools/harness, so this MCP
    process (a flat script) can share the one argv builder rather than duplicate the flags."""
    import importlib
    for entry in (ROOT, os.path.join(ROOT, "tools", "harness")):
        if entry not in sys.path:
            sys.path.insert(0, entry)
    return importlib.import_module("cursor_cert_runner")


def _prune_cursor_cert_artifacts():
    """Bounded retention over PAST runs only (never the current one, created afterward): drop
    run dirs older than the TTL, then cap the count oldest-first."""
    import shutil
    base = CURSOR_CERT_ARTIFACTS
    try:
        candidates = [os.path.join(base, d) for d in os.listdir(base)]
    except OSError:
        return
    # Never touch a run that is still in flight (another concurrent call owns it).
    active = {os.path.normcase(os.path.abspath(d)) for d in _cursor_cert_active}
    run_dirs = [d for d in candidates if os.path.isdir(d)
                and os.path.normcase(os.path.abspath(d)) not in active]

    def _mtime(path):
        try:
            return os.path.getmtime(path)
        except OSError:
            return 0.0
    run_dirs.sort(key=_mtime)
    cutoff = time.time() - _CURSOR_CERT_TTL_SECONDS
    survivors = []
    for d in run_dirs:
        if _mtime(d) < cutoff:
            shutil.rmtree(d, ignore_errors=True)
        else:
            survivors.append(d)
    while len(survivors) > _CURSOR_CERT_MAX_RUNS:
        shutil.rmtree(survivors.pop(0), ignore_errors=True)


def cursor_certify_logic(mode="list", scenario=None, replay_path=None,
                         all_scenarios=False, boundary_level="ownership",
                         strict_token=False):
    """Grade cursor-conformance scenarios via the checked-in CLI (ADR 0024). OFFLINE ONLY.

    mode: 'list' (the scenario registry) or 'replay' (grade a recorded/synthetic journal fixture
    at replay_path -- needs no client/bridge/UE). The live surfaces
    'pie'/'package'/'disabled' launch a client and are refused here (a subprocess-kill timeout
    could orphan it and lock the account) -- run the CLI directly for those. Returns a bounded
    per-scenario summary + JSON/JUnit artifact paths (RETAINED under a gitignored run-local dir,
    pruned by TTL/count). Never handles a cert token -- the CLI mints its own."""
    if mode in _CURSOR_CERT_CLI_ONLY_MODES:
        return {"ok": False, "status": 2, "mode": mode,
                "error": (f"mode {mode!r} launches a client and is not available over MCP "
                          "(a subprocess-kill timeout could orphan it and lock the account); "
                          "run tools/harness/cursor_certify.py directly for a live run")}
    if mode not in _CURSOR_CERT_MCP_MODES:
        return {"ok": False, "status": 2, "mode": mode,
                "error": f"unknown mode {mode!r}; expected one of {_CURSOR_CERT_MCP_MODES}"}
    runner = _import_cursor_cert_runner()
    replay_paths = None
    if mode == "replay":
        if not replay_path:
            return {"ok": False, "status": 2, "mode": mode,
                    "error": "mode 'replay' requires replay_path"}
        # Containment via realpath (not lexical abspath): resolve symlinks / Windows reparse
        # points so a repo-local junction to an external fixture cannot smuggle in an
        # unreviewed PASS.
        resolved = os.path.realpath(replay_path)
        root_real = os.path.realpath(ROOT)
        try:
            under_repo = os.path.commonpath([resolved, root_real]) == root_real
        except ValueError:
            under_repo = False  # different drive
        if not under_repo:
            return {"ok": False, "status": 2, "mode": mode,
                    "error": f"replay_path must be under the repo: {replay_path}"}
        if not os.path.isfile(resolved):
            return {"ok": False, "status": 2, "mode": mode,
                    "error": f"replay_path not found: {replay_path}"}
        replay_paths = [resolved]

    # Serialize prune + atomic run-dir creation so concurrent worker threads cannot race the
    # retention cap or share a directory (mkdtemp allocates a unique dir atomically); mark the
    # dir ACTIVE while in flight so a concurrent prune won't delete it.
    import tempfile  # noqa: PLC0415
    with _cursor_cert_lock:
        _prune_cursor_cert_artifacts()
        os.makedirs(CURSOR_CERT_ARTIFACTS, exist_ok=True)
        run_dir = tempfile.mkdtemp(prefix=f"{int(time.time() * 1000)}-{os.getpid()}-",
                                   dir=CURSOR_CERT_ARTIFACTS)
        _cursor_cert_active.add(run_dir)
    try:
        json_bundle = os.path.join(run_dir, "cursor-cert.results.json")
        junit = os.path.join(run_dir, "cursor-cert.xml")
        emit = mode != "list"
        argv = runner.build_certify_argv(
            mode, scenario=scenario, replay_paths=replay_paths, all_scenarios=all_scenarios,
            boundary_level=boundary_level,
            results_json_path=(json_bundle if emit else None),
            junit_path=(junit if emit else None), strict_token=strict_token)
        # List mode is machine-readable JSON and must be retained in full. The
        # original 2 KiB diagnostic tail became truncating once the registry grew
        # beyond seven scenarios; execution/replay output stays bounded at 2 KiB.
        rc, out = _run(argv, BUILD_TIMEOUT, output_limit=16_000 if mode == "list" else 2_000)
        if rc is None:
            return {"ok": False, "status": 2, "mode": mode, "timed_out": True,
                    "error": f"cursor_certify timed out after {BUILD_TIMEOUT:g}s",
                    "output_tail": out[-1200:]}
        if mode == "list":
            # --list prints the registry JSON to stdout and writes NO bundle file.
            try:
                listing = json.loads(out)
            except ValueError:
                listing = None
            if not isinstance(listing, dict) or listing.get("schema") != _CURSOR_CERT_SCENARIOS_SCHEMA:
                return {"ok": False, "status": 2, "mode": mode,
                        "error": "list output was not the expected registry JSON schema",
                        "output_tail": out[-1200:]}
            scenarios = listing.get("scenarios")
            if not isinstance(scenarios, list) or not scenarios:
                return {"ok": False, "status": 2, "mode": mode,
                        "error": "list output has no scenarios",
                        "output_tail": out[-1200:]}
            # The listing must be EXACTLY the canonical registry (schema + every field of every
            # entry). Compare CANONICAL JSON STRINGS, not Python `==`: equality would coerce
            # True == 1 and 1.0 == 1, letting an entry with scenario_id=true/1.0 or
            # live_supported=1 pass as canonical. json.dumps renders true/1/1.0 distinctly, so a
            # malformed/ghost entry (max_boundary [], scenario_id 999, coerced types) fails.
            if (json.dumps(scenarios, sort_keys=True)
                    != json.dumps(runner.ccs.list_entries(), sort_keys=True)):
                return {"ok": False, "status": 2, "mode": mode,
                        "error": "list output does not match the canonical scenario registry",
                        "output_tail": out[-1200:]}
            return {"ok": rc == 0, "status": rc, "mode": mode, "scenarios": scenarios,
                    "output_tail": out[-1200:]}
        # replay / package: the result bundle is the source of truth. Do NOT report success
        # unless it is well-formed and CONSISTENT with the exit code.
        def _reject(reason):
            return {"ok": False, "status": 2, "mode": mode, "json_path": json_bundle,
                    "junit_path": junit, "error": reason, "output_tail": out[-1200:]}
        try:
            with open(json_bundle, encoding="ascii") as handle:
                bundle = json.load(handle)
        except (OSError, ValueError) as exc:
            return _reject(f"result bundle missing or malformed: {exc}")
        if not isinstance(bundle, dict):
            return _reject("result bundle is not a JSON object")
        if bundle.get("schema") != _CURSOR_CERT_RESULT_SCHEMA:
            return _reject(f"result bundle schema {bundle.get('schema')!r} is unexpected")
        # protocol_version must exactly match the ABI the CLI wrote -- STRICT int (reject bool
        # AND float: 1.0 == 1 and True == 1 would otherwise slip through).
        proto = bundle.get("protocol_version")
        if type(proto) is not int or proto != runner.cc.CERT_PROTOCOL_VERSION:
            return _reject("result bundle protocol_version is unexpected")
        passed = bundle.get("passed")
        scenarios = bundle.get("scenarios")
        if not isinstance(passed, bool):  # bool("false") == True -> must be a real bool
            return _reject("result bundle 'passed' is not a boolean")
        if not isinstance(scenarios, list) or not scenarios:
            return _reject("result bundle has no scenarios")
        valid_boundaries = set(runner.cc.BOUNDARY_NAME.values())
        pass_boundary = runner.cc.BOUNDARY_NAME[runner.cc.BOUNDARY_COUNT]  # "all"
        # This tool runs only list/replay/package (disabled is CLI-only), and those emit only
        # REGISTERED scenarios -- never the disabled gate (id 0). A record with any other id
        # means the bundle did not come from an offline MCP path.
        registered_ids = {e.scenario_id for e in runner.ccs.SCENARIOS.values()}
        for record in scenarios:
            if not isinstance(record, dict):
                return _reject("a scenario record is not an object")
            if type(record.get("scenario_id")) is not int:
                return _reject("a scenario record has a non-integer scenario_id")
            if record["scenario_id"] not in registered_ids:
                return _reject(f"a scenario record has an unregistered scenario_id "
                               f"{record['scenario_id']}")
            if not isinstance(record.get("name"), str):
                return _reject("a scenario record has a non-string name")
            if not isinstance(record.get("passed"), bool):
                return _reject("a scenario record has no boolean 'passed'")
            if not isinstance(record.get("reason"), str):
                return _reject("a scenario record has a non-string reason")
            if not isinstance(record.get("evidence"), dict):
                return _reject("a scenario record has a non-dict evidence")
            boundary = record.get("boundary")
            # str-guard first: an unhashable boundary (e.g. []) must fail closed, not raise.
            if not isinstance(boundary, str) or boundary not in valid_boundaries:
                return _reject("a scenario record has an unknown 'boundary'")
            # A PASS record must terminate on the 'all' sentinel; a fail must name a real
            # boundary. A passing record claiming 'integrity'/'client' is not trustworthy.
            if record["passed"] != (boundary == pass_boundary):
                return _reject("a scenario record's passed/boundary are inconsistent")
        # The top-level rollup must be CONSISTENT with the per-scenario results AND the exit
        # code -- a bundle claiming passed=true over a failing scenario is not trustworthy.
        computed = all(record["passed"] for record in scenarios)
        if not (passed == computed == (rc == 0)):
            return _reject(
                f"result rollup inconsistent: bundle passed={passed}, computed={computed}, "
                f"exit code {rc}")
        return {"ok": rc == 0, "status": rc, "mode": mode, "scenarios": scenarios,
                "json_path": json_bundle, "junit_path": junit, "output_tail": out[-1200:]}
    finally:
        # Discard UNDER the lock: _prune_cursor_cert_artifacts iterates _cursor_cert_active
        # under the same lock, so an unsynchronized discard could raise "set changed size
        # during iteration" and let the call escape instead of returning.
        with _cursor_cert_lock:
            _cursor_cert_active.discard(run_dir)
