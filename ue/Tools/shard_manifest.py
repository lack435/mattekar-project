"""Pure JSON helpers for sparse static-import shard state."""

import json
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)
import manifest_io
from manifest_io import write_json_atomic


def _write(path, value):
    # Atomic: run_pass checkpoints shard state after every chunk, so a killed
    # worker must leave a whole file. The readers below already fail loud on an
    # unreadable shard, which a truncated write is.
    write_json_atomic(path, value, indent=1, encoding="utf-8")


def merge_write_map(path, updates):
    """Merge sparse updates into one worker's shard across passes sharing a map name."""
    merged = {}
    if not manifest_io.file_is_absent(path):
        try:
            with open(path, encoding="utf-8") as f:
                existing = json.load(f)
        except (OSError, ValueError, TypeError) as e:
            raise RuntimeError(f"cannot read existing shard map {path}: {e}") from e
        if not isinstance(existing, dict):
            raise RuntimeError(f"existing shard map is not a JSON object: {path}")
        merged = existing
    merged.update(updates)
    _write(path, merged)


def merge_write_tombstones(path, keys):
    """Persist removals and retain earlier passes in this worker."""
    merged = set()
    if not manifest_io.file_is_absent(path):
        try:
            with open(path, encoding="utf-8") as f:
                existing = json.load(f)
        except (OSError, ValueError, TypeError) as e:
            raise RuntimeError(f"cannot read existing shard tombstones {path}: {e}") from e
        if not isinstance(existing, list):
            raise RuntimeError(f"existing shard tombstones are not a JSON list: {path}")
        merged.update(str(key) for key in existing)
    merged.update(str(key) for key in keys)
    _write(path, sorted(merged))
