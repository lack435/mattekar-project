"""Keep the first-install processor's processes off Windows' background throttling (#7304).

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

from tools import commit_charge

_PROCESS_POWER_THROTTLING = 4  # PROCESS_INFORMATION_CLASS ProcessPowerThrottling
_PROCESS_SET_INFORMATION = 0x0200
_THROTTLE_EXECUTION_SPEED = 0x1


def run_at_full_speed(pid: int | None = None) -> bool:
    """Opt a process (this one when `pid` is None) out of execution-speed throttling.

    Best effort: returns False, keeping the default, on another OS, on a Windows build without
    the class, or when the process cannot be opened (it already exited)."""
    if os.name != "nt":
        return False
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
    kernel32.SetProcessInformation.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p,
                                               wintypes.DWORD]
    kernel32.SetProcessInformation.restype = wintypes.BOOL
    # Control execution speed, with its state off: the process is never speed-throttled.
    state = PowerThrottlingState(1, _THROTTLE_EXECUTION_SPEED, 0)
    handle = (kernel32.GetCurrentProcess() if pid is None
              else kernel32.OpenProcess(_PROCESS_SET_INFORMATION, False, pid))
    if not handle:
        return False
    try:
        return bool(kernel32.SetProcessInformation(handle, _PROCESS_POWER_THROTTLING,
                                                   ctypes.byref(state), ctypes.sizeof(state)))
    finally:
        if pid is not None:
            kernel32.CloseHandle(handle)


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
