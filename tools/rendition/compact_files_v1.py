"""Windows' own file compression for the large placement and water files of a prepared game data folder (#10448).

The files keep their name, bytes, size and time, so no reader, hash or cache record changes; only the space on the
drive does. Optional: where Windows cannot do it (another file system, Wine), a file stays as it is."""

from __future__ import annotations

import ctypes
import os
import shutil
import subprocess
import time
from pathlib import Path

from tools.rendition import activation_v1 as activation

# Read a few small pieces at a time, or once in the background. The archives already pack each record.
COMPACT_FILES = (
    "landblock_envcells.bin",
    "landblock_scenery.bin",
    "payload/environment/water/water_masks.acwm",
)
TEMPORARY_SUFFIX = ".compact"
# XPRESS8K halves these files. LZX saves 70 MB more a folder, but reads take about half as long again.
_ALGORITHM = "xpress8k"
_WORTH_IT = 0.9


def bytes_on_disk(path: Path) -> int:
    """The space the file's data takes on the drive."""
    if os.name != "nt":
        return Path(path).stat().st_size
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetCompressedFileSizeW.argtypes = [ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_uint32)]
    kernel.GetCompressedFileSizeW.restype = ctypes.c_uint32
    high = ctypes.c_uint32(0)
    ctypes.set_last_error(0)
    low = kernel.GetCompressedFileSizeW(str(path), ctypes.byref(high))
    if low == 0xFFFFFFFF and (error := ctypes.get_last_error()):
        raise ctypes.WinError(error)
    return high.value << 32 | low


def _is_ntfs(folder: Path) -> bool:
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    volume = ctypes.create_unicode_buffer(1024)
    name = ctypes.create_unicode_buffer(64)
    return bool(kernel.GetVolumePathNameW(ctypes.c_wchar_p(str(folder)), volume, len(volume))
                and kernel.GetVolumeInformationW(volume, None, 0, None, None, None, name, len(name))
                and name.value == "NTFS")


def _compact(path: Path) -> bool:
    """Swap the file for a compressed copy of itself. A copy, because an installed file is sealed against
    writing, which Windows needs to compress it, and an installed version may name the same file."""
    temporary = path.with_name(path.name + TEMPORARY_SUFFIX)
    try:
        # A run stopped after sealing its copy left one that nothing can write over.
        activation.remove_name(temporary, missing_ok=True)
        shutil.copy2(path, temporary)
        with temporary.open("r+b") as file:
            os.fsync(file.fileno())
        tool = Path(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "compact.exe")
        # From inside the folder: the tool does not take the long form of a path.
        subprocess.run([str(tool), "/c", "/a", "/i", f"/exe:{_ALGORITHM}", temporary.name], check=True,
                       cwd=str(path.parent).removeprefix("\\\\?\\"),
                       stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       creationflags=subprocess.CREATE_NO_WINDOW, timeout=300)
        if bytes_on_disk(temporary) > path.stat().st_size * _WORTH_IT:
            return False
        # Sealed here: the activation opens an unsealed file for writing, and that alone undoes the compression.
        activation._seal(temporary)
        activation.replace_name(temporary, path)
        return True
    finally:
        activation.remove_name(temporary, missing_ok=True)


def compact_files(loose_root: Path) -> int:
    """Compress what is not compressed yet; returns how many files were. Never raises for a file it cannot do."""
    loose_root = Path(loose_root)
    started = time.monotonic()
    done = before = after = 0
    if os.name != "nt" or not _is_ntfs(loose_root):
        return 0
    for name in COMPACT_FILES:
        path = loose_root / name
        try:
            size = path.stat().st_size
            if size == 0 or bytes_on_disk(path) <= size * _WORTH_IT or not _compact(path):
                continue
            done, before, after = done + 1, before + size, after + bytes_on_disk(path)
        except FileNotFoundError:
            continue
        except (OSError, subprocess.SubprocessError) as error:
            print(f"[cookless] {name} stays uncompressed: {type(error).__name__}: {error}", flush=True)
    if done:
        print(f"[cookless] compressed {done} file(s): {before / 1e6:.0f} -> {after / 1e6:.0f} MB on the drive in "
              f"{time.monotonic() - started:.1f}s", flush=True)
    return done
