"""Keep the first-install processor's processes off Windows' background throttling (#7304).

Windows 11 treats a windowless background process as low-importance work (EcoQoS): on a hybrid
Intel CPU it runs on the efficiency cores at low clocks. A datpipe export took 5x longer that way
on an i7-12700K, and the first install blew its 5 minute budget. A process opts out with
SetProcessInformation(ProcessPowerThrottling); the opt-out is not inherited, so the processor
applies it to itself and to every process it starts. Standard library only: this runs on the
player's machine with the bundled embeddable Python.
"""
from __future__ import annotations

import os
import subprocess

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


def run_process(command, cwd) -> int:
    """Run `command` to completion at full speed and return its exit code."""
    with subprocess.Popen(command, cwd=cwd) as process:
        run_at_full_speed(process.pid)
        return process.wait()
