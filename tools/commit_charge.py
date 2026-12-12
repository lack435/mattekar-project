"""Warn when Windows commit charge is high enough to throttle a UBT build.

UE 5.8 builds run under Unreal Build Accelerator (ParallelExecutor was removed;
see ue/Saved/UnrealBuildTool/BuildConfiguration.xml). Both UBT's init-time
parallelism cap (Utils.GetMaxActionsToExecuteInParallel, via
GC.GetGCMemoryInfo) and UBA's runtime memory gate key on system memory
*load* -- which on Windows tracks commit charge, not physical-free. A process
leaking committed memory (usually a svchost service: the DNS Client and the AppX
Deployment Service have both been seen) can drive commit near its limit while tens of GB of physical RAM stay free, and
the build then serializes to about one cl.exe with the CPU idle.

bDisableWaitOnMem=true removes UBA's runtime wait, but the init cap still reads
commit, and a badly leaking box can starve everything. So this preflight prints
a warning (it never blocks the build) when committed memory is at or above a
threshold, and points at a read-only process check that names the services each
top process hosts, so the cause gets fixed rather than blamed on "the build
being slow". It never restarts anything itself.

Windows-only in effect; on other platforms every entry point is a no-op.
"""

from __future__ import annotations

import ctypes
import sys
from typing import NamedTuple

DEFAULT_THRESHOLD = 0.85
_GIB = 1024.0 * 1024.0 * 1024.0
# #3911: one svchost hosts several services, so the check names them rather than
# the warning guessing which one leaks. A PowerShell pipeline, printed to paste.
REMEDY = ("Get-Process | Sort-Object PrivateMemorySize64 -Descending "
          "| Select-Object -First 5 Name, Id, "
          "@{n='CommitGB';e={[math]::Round($_.PrivateMemorySize64/1GB,1)}}, "
          "@{n='Services';e={(Get-CimInstance Win32_Service "
          "-Filter ('ProcessId=' + $_.Id)).Name -join ', '}}")


class CommitStatus(NamedTuple):
    """Committed vs. commit-limit bytes, and their ratio."""

    committed_bytes: int
    limit_bytes: int

    @property
    def fraction(self) -> float:
        if self.limit_bytes <= 0:
            return 0.0
        return self.committed_bytes / self.limit_bytes


class AvailableMemory(NamedTuple):
    """Available physical RAM and remaining system commit, in bytes."""

    physical_bytes: int
    commit_bytes: int


class _MemoryStatusEx(ctypes.Structure):
    # MEMORYSTATUSEX, <sysinfoapi.h>. TotalPageFile/AvailPageFile are the
    # system commit limit and the amount still committable, i.e. Task Manager's
    # "Committed" pair.
    _fields_ = [
        ("dwLength", ctypes.c_uint32),
        ("dwMemoryLoad", ctypes.c_uint32),
        ("ullTotalPhys", ctypes.c_uint64),
        ("ullAvailPhys", ctypes.c_uint64),
        ("ullTotalPageFile", ctypes.c_uint64),
        ("ullAvailPageFile", ctypes.c_uint64),
        ("ullTotalVirtual", ctypes.c_uint64),
        ("ullAvailVirtual", ctypes.c_uint64),
        ("ullAvailExtendedVirtual", ctypes.c_uint64),
    ]


def _memory_status() -> _MemoryStatusEx | None:
    if not sys.platform.startswith("win"):
        return None
    status = _MemoryStatusEx()
    status.dwLength = ctypes.sizeof(_MemoryStatusEx)
    try:
        ok = ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    except (OSError, AttributeError):
        return None
    return status if ok and status.ullTotalPageFile else None


def available_memory() -> AvailableMemory | None:
    """Return Windows memory headroom, or None off Windows / on failure."""
    status = _memory_status()
    return AvailableMemory(status.ullAvailPhys, status.ullAvailPageFile) if status is not None else None


def available_worker_memory() -> int:
    """Memory available both physically and within Windows' commit limit, or zero if unknown."""
    memory = available_memory()
    return min(memory) if memory is not None else 0


def commit_status() -> CommitStatus | None:
    """Return the current commit charge, or None off Windows / on failure."""
    status = _memory_status()
    if status is None:
        return None
    committed = status.ullTotalPageFile - status.ullAvailPageFile
    return CommitStatus(int(committed), int(status.ullTotalPageFile))


def format_warning(status: CommitStatus, threshold: float) -> str | None:
    """A one-and-a-bit line warning if over threshold, else None."""
    if status.fraction < threshold:
        return None
    return (f"[commit] WARNING: committed memory at "
            f"{status.fraction * 100:.0f}% "
            f"({status.committed_bytes / _GIB:.0f} of "
            f"{status.limit_bytes / _GIB:.0f} GiB) -- above "
            f"{threshold * 100:.0f}%. UBT parallelism follows commit charge, "
            f"so a build may run near-serial with the CPU idle. Find the "
            f"committer (for a svchost, Services names what it hosts) and "
            f"restart it. In PowerShell:\n[commit]   {REMEDY}")


def warn(threshold: float = DEFAULT_THRESHOLD) -> CommitStatus | None:
    """Print a warning to stderr when commit is high. Never raises; never blocks.

    Returns the status it read (or None when unavailable) so callers can log.
    """
    try:
        status = commit_status()
    except Exception:  # a preflight must never break a build
        return None
    if status is None:
        return None
    message = format_warning(status, threshold)
    if message:
        print(message, file=sys.stderr, flush=True)
    return status


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    threshold = DEFAULT_THRESHOLD
    if args:
        try:
            threshold = float(args[0])
        except ValueError:
            print("usage: py tools/commit_charge.py [threshold_fraction]",
                  file=sys.stderr)
            return 2
    status = commit_status()
    if status is None:
        print("[commit] commit charge unavailable on this platform")
        return 0
    print(f"[commit] committed {status.committed_bytes / _GIB:.1f} of "
          f"{status.limit_bytes / _GIB:.1f} GiB "
          f"({status.fraction * 100:.0f}%)")
    message = format_warning(status, threshold)
    if message:
        print(message, file=sys.stderr, flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
