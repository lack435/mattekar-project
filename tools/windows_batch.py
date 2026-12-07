"""Construct fail-closed Windows batch invocations without shell injection."""

from __future__ import annotations

import os
from pathlib import Path
from typing import Mapping, Sequence


def _quoted(token: os.PathLike[str] | str) -> str:
    value = str(token)
    # UE's batch launchers re-expand their arguments internally (RunUAT uses
    # `set ARGUMENT=%1`; Build.bat uses `call ... %*` with delayed expansion).
    # Quoting at this outer boundary therefore cannot make cmd syntax safe.
    # Parentheses remain allowed because UAT's -ddc values require them and UE
    # keeps the original argument quoted through the relevant reparses.
    if any(character in value for character in ('"', '%', '!', '&', '|', '<',
                                                  '>', '^', '\0', '\r', '\n')):
        raise ValueError(
            "batch paths and arguments must not contain cmd expansion or "
            "control characters")
    # Quote every accepted token so spaces and parentheses survive as one
    # argument. Unsafe metacharacters have already been rejected above.
    return f'"{value}"'


def command(batch: os.PathLike[str] | str, args: Sequence[str],
            environment: Mapping[str, str] | None = None) -> str:
    """Return a cmd.exe command that executes one batch file and nothing else."""
    batch_path = Path(batch)
    if not batch_path.is_file():
        raise FileNotFoundError(f"batch file not found at {batch_path}")
    source = os.environ if environment is None else environment
    comspec = source.get("COMSPEC", "cmd.exe")
    inner = " ".join(_quoted(token) for token in (batch_path, *args))
    # Pass an exact CreateProcess command line. A Python argv list would run
    # list2cmdline, which escapes the quotes for CommandLineToArgvW rather than
    # cmd.exe and makes them literal. The outer quote pair is cmd /s /c's
    # documented wrapper around the already-quoted batch command.
    return f'{_quoted(comspec)} /d /v:off /s /c "{inner}"'
