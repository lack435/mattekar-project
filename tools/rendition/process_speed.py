"""Keep long CPU-bound processes off Windows' background throttling (#7304): the first-install
processor, the biome tier bakes and their workers, and detached release steps. Setup's quiet work
after a play session sets LOW_PRIORITY_VARIABLE instead: its processes stay below other programs.

Windows 11 treats a windowless background process as low-importance work (EcoQoS): on a hybrid
Intel CPU it runs on the efficiency cores at low clocks. A datpipe export took 5x longer that way
on an i7-12700K, and the first install blew its 5 minute budget. A process opts out with
SetProcessInformation(ProcessPowerThrottling); the opt-out is not inherited, so the processor
applies it to itself and to every process it starts. Standard library only: this runs on the
player's machine with the bundled embeddable Python.
"""
from __future__ import annotations

from contextlib import suppress
import os
import shutil
import subprocess
import tempfile
import threading

from tools import commit_charge

# Setup's quiet background work sets this to 1; every process the processor starts inherits it.
LOW_PRIORITY_VARIABLE = "MATTEKAR_LOW_PRIORITY"
_PROCESS_IO_PRIORITY = 33  # PROCESSINFOCLASS ProcessIoPriority
_IO_PRIORITY_LOW = 1
_BELOW_NORMAL_PRIORITY_CLASS = 0x4000
_PROCESS_POWER_THROTTLING = 4  # PROCESS_INFORMATION_CLASS ProcessPowerThrottling
_PROCESS_SET_INFORMATION = 0x0200
_PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
_THROTTLE_EXECUTION_SPEED = 0x1
_NORMAL_PRIORITY_CLASS = 0x20
_BELOW_NORMAL_PRIORITY_CLASSES = (0x40, 0x4000)  # idle, below normal
_PRIORITY_NAMES = {0x40: "idle", 0x4000: "below normal", _NORMAL_PRIORITY_CLASS: "normal",
                   0x8000: "above normal", 0x80: "high", 0x100: "realtime"}


def _kernel32():
    import ctypes
    from ctypes import wintypes

    class PowerThrottlingState(ctypes.Structure):
        _fields_ = [("Version", wintypes.ULONG), ("ControlMask", wintypes.ULONG),
                    ("StateMask", wintypes.ULONG)]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.GetCurrentProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.GetPriorityClass.argtypes = [wintypes.HANDLE]
    kernel32.GetPriorityClass.restype = wintypes.DWORD
    kernel32.SetPriorityClass.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.SetPriorityClass.restype = wintypes.BOOL
    kernel32.GetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.POINTER(ctypes.c_size_t),
                                                ctypes.POINTER(ctypes.c_size_t)]
    kernel32.GetProcessAffinityMask.restype = wintypes.BOOL
    for name in ("GetProcessInformation", "SetProcessInformation"):
        function = getattr(kernel32, name)
        function.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        function.restype = wintypes.BOOL
    return ctypes, kernel32, PowerThrottlingState


class _Process:
    """A query-and-set handle to `pid` (this process when None), closed on exit; falsy when
    the process cannot be opened."""

    def __init__(self, pid: int | None):
        self.ctypes, self.kernel32, self.state_type = _kernel32()
        self.owned = pid is not None
        self.handle = (self.kernel32.OpenProcess(
            _PROCESS_SET_INFORMATION | _PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
            if self.owned else self.kernel32.GetCurrentProcess())

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        if self.owned and self.handle:
            self.kernel32.CloseHandle(self.handle)


def run_at_full_speed(pid: int | None = None, *, raise_priority: bool = True) -> bool:
    """Opt a process (this one when `pid` is None) out of execution-speed throttling, and with
    `raise_priority` raise it to normal priority when it runs below it (a scheduled task starts
    below normal; a higher class is kept).

    Under LOW_PRIORITY_VARIABLE the process runs below normal priority, with low disk priority.
    It still opts out of the throttling, so it finishes in good time on an idle machine.

    Best effort: returns False, keeping the default, on another OS, on a Windows build without
    the class, or when the process cannot be opened (it already exited)."""
    if os.name != "nt":
        return False
    with _Process(pid) as process:
        if not process.handle:
            return False
        if os.environ.get(LOW_PRIORITY_VARIABLE) == "1":
            process.kernel32.SetPriorityClass(process.handle, _BELOW_NORMAL_PRIORITY_CLASS)
            priority = process.ctypes.c_ulong(_IO_PRIORITY_LOW)
            process.ctypes.WinDLL("ntdll").NtSetInformationProcess(
                process.ctypes.c_void_p(process.handle), _PROCESS_IO_PRIORITY,
                process.ctypes.byref(priority), process.ctypes.sizeof(priority))
        elif raise_priority and process.kernel32.GetPriorityClass(process.handle) in _BELOW_NORMAL_PRIORITY_CLASSES:
            process.kernel32.SetPriorityClass(process.handle, _NORMAL_PRIORITY_CLASS)
        # Control execution speed, with its state off: the process is never speed-throttled.
        state = process.state_type(1, _THROTTLE_EXECUTION_SPEED, 0)
        return bool(process.kernel32.SetProcessInformation(
            process.handle, _PROCESS_POWER_THROTTLING, process.ctypes.byref(state),
            process.ctypes.sizeof(state)))


def process_table() -> dict[int, tuple[int, str]]:
    """Every running process: pid -> (parent pid, image name), from a Toolhelp snapshot."""
    import ctypes
    from ctypes import wintypes

    class ProcessEntry(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                    ("th32ProcessID", wintypes.DWORD), ("th32DefaultHeapID", ctypes.c_size_t),
                    ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", wintypes.LONG),
                    ("dwFlags", wintypes.DWORD), ("szExeFile", wintypes.WCHAR * 260)]

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessEntry)]
    kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessEntry)]
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    snapshot = kernel32.CreateToolhelp32Snapshot(0x2, 0)  # TH32CS_SNAPPROCESS
    if snapshot in (None, ctypes.c_void_p(-1).value):
        return {}
    table = {}
    try:
        entry = ProcessEntry()
        entry.dwSize = ctypes.sizeof(entry)
        more = kernel32.Process32FirstW(snapshot, ctypes.byref(entry))
        while more:
            table[entry.th32ProcessID] = (entry.th32ParentProcessID, entry.szExeFile)
            more = kernel32.Process32NextW(snapshot, ctypes.byref(entry))
    finally:
        kernel32.CloseHandle(snapshot)
    return table


def _created(pid: int) -> int | None:
    """A process's creation time (100 ns ticks), its identity with the pid; None once gone."""
    import ctypes
    from ctypes import wintypes
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel32.OpenProcess(_PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return None
    try:
        times = [wintypes.FILETIME() for _ in range(4)]
        if not kernel32.GetProcessTimes(handle, *(ctypes.byref(item) for item in times)):
            return None
        return (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime
    finally:
        kernel32.CloseHandle(handle)


def descendants_private_bytes() -> int:
    """The private memory that every process below this one holds now; one that cannot be read counts as none."""
    if os.name != "nt":
        return 0
    import ctypes
    from ctypes import wintypes

    class MemoryCounters(ctypes.Structure):  # PROCESS_MEMORY_COUNTERS_EX
        _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD),
                    *((name, ctypes.c_size_t) for name in (
                        "PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage", "QuotaPagedPoolUsage",
                        "QuotaPeakNonPagedPoolUsage", "QuotaNonPagedPoolUsage", "PagefileUsage",
                        "PeakPagefileUsage", "PrivateUsage"))]

    children: dict[int, list[int]] = {}
    for pid, (parent, _image) in process_table().items():
        children.setdefault(parent, []).append(pid)
    total = 0
    pending = [(os.getpid(), _created(os.getpid()) or 0)]
    seen = {os.getpid()}
    while pending:
        parent, parent_created = pending.pop()
        for pid in children.get(parent, ()):
            created = _created(pid) if pid not in seen else None
            if created is None or created < parent_created:  # gone, or a reused pid
                continue
            seen.add(pid)
            pending.append((pid, created))
            with _Process(pid) as process:
                counters = MemoryCounters()
                counters.cb = ctypes.sizeof(counters)
                query = process.kernel32.K32GetProcessMemoryInfo
                query.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
                query.restype = wintypes.BOOL
                if process.handle and query(process.handle, ctypes.byref(counters), counters.cb):
                    total += counters.PrivateUsage
    return total


class FullSpeedTree:
    """While entered, opt every descendant of `root_pid` (this process when None) out of
    speed throttling as it appears, polling every `interval` seconds.

    The opt-out is per process and not inherited, and Windows has no job-wide setting for it, so
    a cook's ShaderCompileWorkers, UnrealPak, UBT and compilers, datpipe and the game launches a
    release step starts would otherwise run on a hybrid CPU's efficiency cores (#7960). A process
    whose parent exited stays tracked by its pid. `log(line)` hears each new image name once."""

    def __init__(self, root_pid: int | None = None, *, interval: float = 2.0, log=None):
        self.root = root_pid if root_pid is not None else os.getpid()
        self.interval = interval
        self.log = log
        self.root_created = _created(self.root) if os.name == "nt" else None
        self.tracked: dict[int, int] = {}  # pid -> creation time
        self.images: set[str] = set()
        self._stop = threading.Event()
        self._thread = None

    def sweep(self) -> int:
        """One pass: opt out every descendant not seen before; returns how many it opted out.
        A process counts as a child only when it started after its parent, and a tracked pid
        only while its creation time is unchanged, so a reused pid adopts nothing."""
        if self.root_created is None or _created(self.root) != self.root_created:
            return 0
        table = process_table()
        self.tracked = {pid: created for pid, created in self.tracked.items()
                        if pid in table and _created(pid) == created}
        children: dict[int, list[int]] = {}
        for pid, (parent, _image) in table.items():
            if pid != parent:
                children.setdefault(parent, []).append(pid)
        pending = [(self.root, self.root_created), *self.tracked.items()]
        found = 0
        while pending:
            parent, parent_created = pending.pop()
            for pid in children.get(parent, ()):
                if pid in self.tracked or pid == self.root:
                    continue
                created = _created(pid)
                if created is None or created < parent_created:
                    continue
                self.tracked[pid] = created
                pending.append((pid, created))
                # The opt-out only: a child's own priority class (a below-normal shader worker) stays.
                if run_at_full_speed(pid, raise_priority=False):
                    found += 1
                    image = table[pid][1]
                    if image.lower() not in self.images:
                        self.images.add(image.lower())
                        if self.log is not None:
                            self.log(f"full speed: {image} (pid {pid}) and later {image} processes")
        return found

    def _watch(self) -> None:
        while True:
            with suppress(OSError):
                self.sweep()
            if self._stop.wait(self.interval):
                return

    def __enter__(self):
        if os.name == "nt":
            self._thread = threading.Thread(target=self._watch, name="full-speed-tree", daemon=True)
            self._thread.start()
        return self

    def __exit__(self, *_exc):
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=10)


def describe_speed(pid: int | None = None) -> str:
    """How a process (this one when `pid` is None) is scheduled, for a log:
    'priority <class>, speed throttling <on|off|system default>, <n> of <m> CPUs'."""
    if os.name != "nt":
        return "priority and throttling not tracked on this OS"
    with _Process(pid) as process:
        if not process.handle:
            return "priority unknown (the process cannot be opened)"
        priority = process.kernel32.GetPriorityClass(process.handle)
        state = process.state_type(1, 0, 0)
        if not process.kernel32.GetProcessInformation(
                process.handle, _PROCESS_POWER_THROTTLING, process.ctypes.byref(state),
                process.ctypes.sizeof(state)):
            throttling = "unknown"
        elif not state.ControlMask & _THROTTLE_EXECUTION_SPEED:
            throttling = "system default"
        else:
            throttling = "on" if state.StateMask & _THROTTLE_EXECUTION_SPEED else "off"
        process_mask = process.ctypes.c_size_t(0)
        system_mask = process.ctypes.c_size_t(0)
        cpus = ""
        if process.kernel32.GetProcessAffinityMask(
                process.handle, process.ctypes.byref(process_mask), process.ctypes.byref(system_mask)):
            cpus = f", {bin(process_mask.value).count('1')} of {os.cpu_count()} CPUs"
        return f"priority {_PRIORITY_NAMES.get(priority, hex(priority))}, speed throttling {throttling}{cpus}"


def describe_export_resources(cache_dir) -> str:
    def free_space(path):
        try:
            return f"{shutil.disk_usage(path).free / (1 << 30):.2f} GiB"
        except OSError:
            return "unavailable"

    memory = commit_charge.available_memory()
    ram = f"{memory.physical_bytes / (1 << 30):.2f} GiB" if memory else "unavailable"
    commit = f"{memory.commit_bytes / (1 << 30):.2f} GiB" if memory else "unavailable"
    try:
        # Match the Windows child process's temp path even when Python falls back to a writable drive.
        temp = (os.environ.get("TMP") or os.environ.get("TEMP")) if os.name == "nt" else None
        temp_free = free_space(temp or tempfile.gettempdir())
    except OSError:
        temp_free = "unavailable"
    return (f"available RAM {ram}, commit headroom {commit}, "
            f"cache drive free {free_space(cache_dir)}, temp drive free {temp_free}")


def run_process(command, cwd, *, timeout=None) -> int:
    """Run `command` to completion at full speed and return its exit code."""
    with subprocess.Popen(command, cwd=cwd) as process:
        run_at_full_speed(process.pid)
        try:
            return process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            if os.name == "nt":
                # A child can leave descendants holding the processor's log pipes open.
                with suppress(OSError, subprocess.TimeoutExpired):
                    subprocess.run(
                        ["taskkill", "/PID", str(process.pid), "/T", "/F"],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                        creationflags=subprocess.CREATE_NO_WINDOW, timeout=10)
            process.kill()
            raise
