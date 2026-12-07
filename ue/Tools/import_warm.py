"""Warm-editor import: ship import_assets.py to an ALREADY-OPEN MattekarEditor via UE Python
remote execution, so the iterate loop skips the ~90s editor startup (and growing cold
asset-registry scan) that the `-run=pythonscript` commandlet pays on every run.

Run with the SYSTEM python (outside the editor), same AC_IMPORT_* env as the commandlet
path -- those vars are forwarded into the editor process and read by import_assets.py:

  set AC_IMPORT_IDS=0x02000001,0x02000003
  py ue/Tools/import_warm.py

Prereqs: an MattekarEditor running with Python remote execution enabled. The editor auto-starts
it; the setting is baked into ue/Config/DefaultEngine.ini
([/Script/PythonScriptPlugin.PythonScriptPluginSettings] bRemoteExecution=True). Launch
an editor (e.g. the unreal-mcp launch_editor tool, or UnrealEditor.exe
ue/Mattekar.uproject) once and leave it open; then re-run this as often as you like.

This targets the FAST incremental loop (re-export with the same DATs touches only changed
ids thanks to the content-hash skip, so the editor returns in seconds). A full COLD import
of all 5,935 setups is still fine via the commandlet (see docs/asset-pipeline.md); either works.

An editor that was already open BEFORE this setting landed won't be discoverable -- restart
it once so it picks up bRemoteExecution. If the editor wedges mid-import this blocks (the
command socket has no timeout): Ctrl-C the client and check ue/Saved/Logs/AC.log.

Exit code: 0 import ok, 1 import raised in the editor, 2 no editor / no connection.
"""
import os
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RE_PY = os.path.join(REPO, "engine", "Engine", "Plugins", "Experimental",
                     "PythonScriptPlugin", "Content", "Python")
IMPORT_SCRIPT = os.path.join(REPO, "ue", "Tools", "import_assets.py")
PROJECT_NAME = "Mattekar"   # FApp::GetProjectName() for ue/Mattekar.uproject; matches the pong's project_name

sys.path.insert(0, RE_PY)
import remote_execution as re  # noqa: E402  (engine module, only importable after sys.path tweak)


def find_ac_node(session, timeout=15.0):
    """Return the discovered remote node whose project_name is Mattekar (so we never drive another
    project's editor that happens to be open), waiting up to `timeout`s for discovery. Returns
    (node | None, all_nodes_seen) so the caller can report what was found on a miss."""
    deadline = time.time() + timeout
    seen = []
    while time.time() < deadline:
        seen = session.remote_nodes
        for n in seen:
            if n.get("project_name") == PROJECT_NAME:
                return n, seen
        time.sleep(0.5)
    return None, seen


def build_bootstrap():
    """A literal MODE_EXEC_FILE script: replant this client's AC_IMPORT_*/AC_INSPECT_* env into
    the editor's process (it has its own env -- the commandlet got these from the shell, the warm
    editor did not), then exec import_assets.py. repr() quoting keeps Windows backslashes literal."""
    # Clear any AC_IMPORT_*/AC_INSPECT_* the editor's os.environ kept from a PRIOR warm run before
    # re-seeding: the editor process is long-lived and reused, so a stale id filter from run #1 would
    # otherwise silently apply to a run #2 that omitted it. Clearing first makes the editor's env
    # exactly match this shell's -- the same fresh-process semantics the commandlet gets for free.
    lines = [
        "import os",
        "for _k in [k for k in list(os.environ) if k.startswith(('AC_IMPORT', 'AC_INSPECT'))]:",
        "    del os.environ[_k]",
    ]
    for k in sorted(os.environ):
        if k.startswith("AC_IMPORT") or k.startswith("AC_INSPECT"):
            # repr() yields a valid Python string literal with quotes/newlines/backslashes escaped, so
            # no env value can break out of the literal or inject code (keys are AC_* only regardless).
            lines.append(f"os.environ[{k!r}] = {os.environ[k]!r}")
    # Define __file__ so import_assets.py runs exactly as when launched as a file (it derives the
    # default AC_IMPORT_SRC from os.path.dirname(__file__)); exec of a string would otherwise leave
    # __file__ undefined. compile() with the real path also makes tracebacks cite import_assets.py.
    lines.append(f"__file__ = {IMPORT_SCRIPT!r}")
    lines.append(f"exec(compile(open({IMPORT_SCRIPT!r}, encoding='utf-8').read(), "
                 f"{IMPORT_SCRIPT!r}, 'exec'))")
    return "\n".join(lines)


def main():
    if not os.path.exists(IMPORT_SCRIPT):
        print(f"[import_warm] import_assets.py not found at {IMPORT_SCRIPT}")
        return 2
    session = re.RemoteExecution()
    session.start()
    try:
        node, seen = find_ac_node(session)
        if not node:
            print(f"[import_warm] no running MattekarEditor (project_name={PROJECT_NAME!r}) found via "
                  f"Python remote execution.")
            if seen:
                print(f"[import_warm] other editors seen: "
                      f"{[(n.get('project_name'), n.get('machine')) for n in seen]}")
            print("[import_warm] launch an MattekarEditor first (it auto-starts remote exec), or use the "
                  "commandlet path in docs/asset-pipeline.md for a cold import.")
            return 2
        print(f"[import_warm] target: project={node.get('project_name')} "
              f"root={node.get('project_root')} node={node['node_id']}")
        session.open_command_connection(node["node_id"])
        cmd = build_bootstrap()
        print(f"[import_warm] sending import; blocking until the editor finishes "
              f"(progress -> ue/Saved/Logs/AC.log) ...")
        t0 = time.time()
        # Blocking, no socket timeout (the command channel is blocking) -- safe for multi-minute runs.
        result = session.run_command(cmd, unattended=True, exec_mode=re.MODE_EXEC_FILE)
        dt = time.time() - t0
        ok = bool(result.get("success"))
        print(f"[import_warm] editor {'finished OK' if ok else 'FAILED'} in {dt:.1f}s")
        for entry in (result.get("output") or []):
            line = (entry.get("output") or "").rstrip() if isinstance(entry, dict) else str(entry)
            etype = entry.get("type") if isinstance(entry, dict) else ""
            if "[import_assets]" in line or etype in ("Warning", "Error"):
                print(f"   [{etype}] {line}" if etype != "Info" else f"   {line}")
        if not ok:
            print(f"[import_warm] error: {result.get('result')}")
            return 1
        return 0
    finally:
        session.stop()


if __name__ == "__main__":
    sys.exit(main())
