"""Legacy static/Gfx glTF import helper for existing exported assets.

Runs the static and Gfx cold importers incrementally. Skeletal import is retired
from this aggregate helper: its catalog producer no longer exists. Production
content refresh uses tools/rendition/cookless_content_pack_v1.py --editor-reconcile;
see docs/skeletal-import.md for the runtime animation corpus.

Usage: py ue/Tools/import_all.py [--config Development|DebugGame]
AC_IMPORT_* settings are forwarded to both remaining importers. Each step runs even
if the other fails, and a nonzero exit reports any failure.
"""
import os
import sys
import time
import subprocess
from datetime import datetime, timezone

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
TOOLS = os.path.join(REPO, "ue", "Tools")

_log_lines = []


def log(msg):
    line = f"[import_all] {msg}"
    print(line, flush=True)
    _log_lines.append(line)


def run_step(label, cmd):
    """Run one import step, timing it and streaming its output; return its exit code (0 = ok)."""
    log(f"=== {label} ===")
    log(f"    $ {' '.join(cmd)}")
    t0 = time.time()
    rc = subprocess.run(cmd).returncode      # blocking -> the two imports never run concurrently
    dt = time.time() - t0
    log(f"--- {label}: {'OK' if rc == 0 else f'FAILED (exit {rc})'} in {dt:.0f}s ---")
    return rc


def main():
    config = "Development"
    argv = sys.argv[1:]
    i = 0
    while i < len(argv):
        if argv[i] == "--config" and i + 1 < len(argv) and not argv[i + 1].startswith("-"):
            i += 1
            config = argv[i]      # consume the value only if it isn't itself a flag
        i += 1

    py = sys.executable or "py"
    started = datetime.now(timezone.utc)
    log(f"start {started.isoformat()}  (config={config}, import-only, incremental)")

    steps = [
        ("static import",   [py, os.path.join(TOOLS, "import_assets_cold.py"), "--config", config]),
        # Armor pieces (ADR 0005): per-gfx static meshes + palette maps + setup_parts.json. Runs
        # AFTER static import (its shared-material pipeline needs /Game/AcAssets/Shared/Materials).
        # Reads out/gfx (import_gfx.py's default AC_IMPORT_SRC), refreshed by a datpipe
        # export-gfx-all / export-part-defaults run (see import_all's header: exports are separate).
        ("gfx import",      [py, os.path.join(TOOLS, "import_gfx_cold.py"), "--config", config]),
    ]
    failures = [name for name, cmd in steps if run_step(name, cmd) != 0]

    dt = (datetime.now(timezone.utc) - started).total_seconds()
    log(f"DONE with FAILURES in {dt:.0f}s: {', '.join(failures)}" if failures
        else f"DONE ok in {dt:.0f}s")

    # Per-run summary log (each importer's detailed output lands in ue/Saved/Logs/AC.log).
    try:
        logs_dir = os.path.join(REPO, "ue", "Saved", "Logs")
        os.makedirs(logs_dir, exist_ok=True)
        with open(os.path.join(logs_dir, f"import_all_{started.strftime('%Y%m%d_%H%M%S')}.log"), "w") as fh:
            fh.write("\n".join(_log_lines) + "\n")
    except OSError as e:
        log(f"(could not write summary log: {e})")

    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
