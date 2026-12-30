"""Player DAT and Base preflight checks for the cookless processor."""

import json
import ntpath
import os
import re
import subprocess
import sys
from pathlib import Path

from tools.rendition import production_pack_v1 as production


# The wizard opts in over the environment so it can also launch older processors.
DAT_PROMPT_ENV = "MATTEKAR_SETUP_DAT_PROMPT"
AC_INSTALL_GUIDE = "https://emulator.ac/how-to-play/"
# Bounds a stuck read only: a busy network drive can take minutes, and the export reads the whole
# DATs afterwards without a limit (#10290). Setup's own reads allow the same (MapSourceIdentityProcess).
DAT_READ_TIMEOUT_SECONDS = 30 * 60
_UPROJECT_ARGUMENT = re.compile(r'"([^"]*mattekar\.uproject)"|(\S*mattekar\.uproject)')


LANDBLOCK_CHECK_FAILED = -1  # Setup goes on, but the next run checks again


class DatReadTimeout(OSError):
    """The DATs could not be read in time; the message is for the player."""

    def __init__(self):
        super().__init__("Your Asheron's Call files could not be read in time. Check that their drive is "
                         "connected and not busy, then try again.")


def _has_readable_cell_directory(stream):
    # Mirror the root-node read in datpipe/Dat/DatContainer.cs. The rest of the
    # directory is left to datpipe, and sparse landblock coverage is valid.
    stream.seek(0x140)
    header = stream.read(0x24)
    payload_size = int.from_bytes(header[4:8], "little", signed=True) - 4
    if len(header) != 0x24 or int.from_bytes(header[:4], "little") != 0x5442 or payload_size <= 0:
        return False

    offset = int.from_bytes(header[0x20:0x24], "little")
    entry_count_offset = 62 * 4
    node_size = entry_count_offset + 4 + 61 * 24
    node = bytearray()
    visited = set()
    while len(node) < node_size:
        if not 0 < offset < 0x80000000 or offset in visited:
            return False
        visited.add(offset)
        stream.seek(offset)
        read_size = 4 + min(payload_size, node_size - len(node))
        block = stream.read(read_size)
        if len(block) != read_size:
            return False
        offset = int.from_bytes(block[:4], "little")
        node.extend(block[4:])
    entry_count = int.from_bytes(node[entry_count_offset:entry_count_offset + 4], "little")
    return entry_count <= 61


def _dat_validation_error(message):
    print(f"[ACPACK] dat_error {message}", flush=True)


def check_player_dats(dat, datpipe, required_dats):
    """Return the count of missing exterior landblocks, None for a confirmed unusable DAT, or
    LANDBLOCK_CHECK_FAILED when there is no answer."""
    if not datpipe.is_file():
        return LANDBLOCK_CHECK_FAILED
    try:
        probe = subprocess.run(
            [str(datpipe), "--dat", dat, "check-setup-dats"],
            capture_output=True, text=True, timeout=DAT_READ_TIMEOUT_SECONDS,
        )
        result = json.loads(probe.stdout)
        if probe.returncode == 2 and result.get("invalid_file") in required_dats:
            name = result["invalid_file"]
            print(f"[cookless] DAT validation for {name}: {result['detail']}", flush=True)
            _dat_validation_error(f"Setup cannot use {name}. Reinstall Asheron's Call from "
                                  f"{AC_INSTALL_GUIDE} and run Setup again.")
            return None
        if probe.returncode != 0:
            raise ValueError(probe.stderr.strip() or f"datpipe exited {probe.returncode}")
        missing = result["missing"]
        expected = result["expected"]
        if type(missing) is not int or type(expected) is not int or not 0 <= missing < expected:
            raise ValueError("invalid landblock census")
        examples = ", ".join(result["examples"])
        print(f"[cookless] client_cell_1.dat has {expected - missing:,}/{expected:,} outdoor landblocks; "
              f"{missing:,} missing" + (f" (examples: {examples})" if examples else ""), flush=True)
        return missing
    except (AttributeError, KeyError, OSError, TypeError, ValueError, subprocess.TimeoutExpired) as exc:
        print(f"[cookless] could not count outdoor landblocks: {exc}", flush=True)
        return LANDBLOCK_CHECK_FAILED


def _confirm_incomplete_dats(missing):
    print(f"[ACPACK] dat_warning {missing}", flush=True)
    if os.environ.get(DAT_PROMPT_ENV) == "1":
        confirmed = sys.stdin.readline().strip() == "continue"
        print(f"[cookless] incomplete DAT warning: {'continued' if confirmed else 'cancelled'}", flush=True)
        return confirmed
    print(f"[cookless] Your Asheron's Call files look incomplete ({missing:,} parts of the world are missing). "
          f"Ground may be missing in those areas. For the best result, reinstall Asheron's Call from "
          f"{AC_INSTALL_GUIDE} and run Setup again.", flush=True)
    return True


def validate(dat, stage, required_dats):
    missing = [d for d in required_dats if not (Path(dat) / d).is_file()]
    if missing:
        _dat_validation_error(f"The Asheron's Call folder is missing {', '.join(missing)}. "
                              f"Choose another folder or reinstall from {AC_INSTALL_GUIDE}.")
        return False
    cell = Path(dat) / "client_cell_1.dat"
    try:
        with cell.open("rb") as stream:
            readable_directory = _has_readable_cell_directory(stream)
    except OSError:
        _dat_validation_error(f"Cannot read {cell}. Check that Setup can access this file and try again.")
        return False
    if not readable_directory:
        _dat_validation_error(f"{cell} has a missing or damaged world DAT header or root directory. "
                              f"Reinstall Asheron's Call from {AC_INSTALL_GUIDE} and run Setup again.")
        return False
    stage = Path(stage)
    if not stage.is_dir():
        print(f"[cookless] staged build root missing: {stage}")
        return False
    # The authored Base container is developer-cooked-once and must already be staged where prepare() will
    # read it (content_root/Paks). Validate the SAME stage main() installs into, not a default,
    # and require the COMPLETE trio publish_base_identity reads (BASE_CONTAINER_FILES: .pak/.utoc/
    # .ucas) so an incomplete stage fails here rather than after the export leg's minutes.
    paks = stage / "Mattekar" / "Content" / "Paks"
    absent = [name for name in production.BASE_CONTAINER_FILES if not (paks / name).is_file()]
    if absent:
        print(f"[cookless] Base container not fully staged under {paks} -- missing "
              f"{', '.join(absent)} (developer-cooked-once; stage the whole trio first).")
        return False
    return True


def command_line_opens_project(command_line: str, uproject: str) -> bool:
    """Does a process command line open `uproject`? Paths compare case-insensitively with either
    slash, the way Windows resolves them, so an editor of ANOTHER checkout on the machine does not
    count. A Mattekar.uproject named without an absolute path (a relative launch from some working
    directory) cannot be told apart, so it counts: holding off one night is cheap, a half checkout
    is not."""
    wanted = ntpath.normcase(ntpath.normpath(uproject))
    for match in _UPROJECT_ARGUMENT.finditer((command_line or "").lower()):
        named = match.group(1) or match.group(2)
        if named.startswith("-project="):
            named = named[len("-project="):]
        named = named.replace("/", "\\")
        if not ntpath.isabs(named) or ntpath.normcase(ntpath.normpath(named)) == wanted:
            return True
    return False


def editor_holds_project(uproject: str, *, strict: bool = False) -> bool:
    """Best-effort: is an editor holding THIS checkout's Mattekar.uproject open?"""
    query = ("$ErrorActionPreference = 'Stop'; Get-CimInstance Win32_Process -Filter \"name like 'UnrealEditor%'\" | ")
    command_lines = ("ForEach-Object { if (-not $_.CommandLine) { throw 'Editor command line unavailable' }; "
                     "$_.CommandLine }" if strict else "Select-Object -ExpandProperty CommandLine")
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command", query + command_lines],
                             capture_output=True, text=True, timeout=25, check=True).stdout
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        if strict:
            raise
        print(f"[cookless] WARNING: could not check for a running editor ({exc}); proceeding.")
        return False
    return any(command_line_opens_project(line, uproject) for line in (out or "").splitlines())
