"""Let the content export read the player's DATs while Asheron's Call has them open.

acclient.exe opens every DAT for reading and writing and lets other programs read it
(FILE_SHARE_READ; retail DiskDev_Open_File, 0x677D80). ACE's DatLoader, which datpipe builds on,
opens the DATs read-only with .NET's default FileShare.Read -- "no writers" -- and Windows refuses
that while the client holds its write handle, so the export failed whenever a client ran. When any
DAT is held that way, the export reads a private copy instead: copied with sharing that tolerates
the client's handle, retried if a DAT changed while it was copied, and removed afterwards. When
nothing holds them (the usual case) the export reads the folder itself and nothing is copied.
"""
from __future__ import annotations

import contextlib
import shutil
import sys
from pathlib import Path

SNAPSHOT_DIRECTORY = "dat-snapshot"
COPY_ATTEMPTS = 3
# Room left on the drive after the copy, so the export that follows still has space to write.
FREE_SPACE_MARGIN_BYTES = 1 << 30

_GENERIC_READ = 0x80000000
_FILE_SHARE_READ = 0x00000001
_OPEN_EXISTING = 3
_SHARING_VIOLATION = 32
_LOCK_VIOLATION = 33


def held_for_writing(dat: Path, names) -> list[str]:
    """The DATs in dat that cannot be opened the way ACE's DatLoader opens them (read-only,
    FileShare.Read) because another program holds them for writing. A missing or otherwise
    unreadable file is not reported here: the export names it."""
    if sys.platform != "win32":
        return []
    import _winapi

    held = []
    for name in names:
        path = Path(dat) / name
        if not path.is_file():
            continue
        try:
            handle = _winapi.CreateFile(str(path), _GENERIC_READ, _FILE_SHARE_READ, _winapi.NULL,
                                        _OPEN_EXISTING, 0, _winapi.NULL)
        except OSError as exc:
            if getattr(exc, "winerror", None) in (_SHARING_VIOLATION, _LOCK_VIOLATION):
                held.append(name)
            continue
        _winapi.CloseHandle(handle)
    return held


def _stamp(path: Path) -> tuple[int, int]:
    status = path.stat()
    return status.st_size, status.st_mtime_ns


def _copy(source: Path, target: Path) -> None:
    # Python opens with FILE_SHARE_READ | FILE_SHARE_WRITE, which the client's write handle allows.
    with open(source, "rb") as reader, open(target, "wb") as writer:
        shutil.copyfileobj(reader, writer, 8 << 20)


def _take(dat: Path, names: list[str], snapshot: Path) -> None:
    shutil.rmtree(snapshot, ignore_errors=True)
    snapshot.mkdir(parents=True)
    needed = sum((dat / name).stat().st_size for name in names)
    free = shutil.disk_usage(snapshot).free
    if free < needed + FREE_SPACE_MARGIN_BYTES:
        raise OSError(
            f"Asheron's Call has its game files open, and reading them while it runs needs a "
            f"{needed / 2**30:.1f} GiB copy; {snapshot.anchor or snapshot} has {free / 2**30:.1f} GiB "
            f"free. Close Asheron's Call or free some space, then try again.")
    for _attempt in range(COPY_ATTEMPTS):
        before = {name: _stamp(dat / name) for name in names}
        for name in names:
            _copy(dat / name, snapshot / name)
        if all(_stamp(dat / name) == before[name] for name in names):
            return
    raise OSError(f"the game files in {dat} kept changing while they were copied "
                  f"({COPY_ATTEMPTS} attempts); close Asheron's Call, then try again")


@contextlib.contextmanager
def readable_dats(dat, names, work_dir):
    """The folder the export should read the DATs from: dat itself when nothing holds one for
    writing, else a private copy under work_dir, removed when the block ends."""
    dat = Path(dat)
    held = held_for_writing(dat, names)
    if not held:
        yield dat
        return
    present = [name for name in names if (dat / name).is_file()]
    snapshot = Path(work_dir) / SNAPSHOT_DIRECTORY
    print(f"[cookless] {', '.join(held)} held open by another program (a running Asheron's Call); "
          f"reading a copy in {snapshot}", flush=True)
    try:
        _take(dat, present, snapshot)
        yield snapshot
    finally:
        shutil.rmtree(snapshot, ignore_errors=True)
