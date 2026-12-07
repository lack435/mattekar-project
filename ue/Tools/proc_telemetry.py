"""Process and process-tree telemetry for the content pipeline.

Shared by export, static/GFX import, and cook orchestration.

PROCESS TREES, and a correction worth recording. `sample_process_memory` measures
exactly one process handle. The cook is `cmd /c RunUAT.bat` -> AutomationTool ->
UnrealEditor-Cmd -> UnrealPak, so sampling the direct child measures a batch-file
wrapper that does no work and says nothing about the 13 minutes underneath it.

An earlier version of this file asserted that a Windows job object -- the obvious
mechanism -- could not be used, on the evidence that `subprocess.Popen` gives no
way to assign the child to a job before it runs, and that assigning immediately
after `Popen` is already too late (measured: the job reported TotalProcesses=1,
capturing the wrapper and missing the grandchild). The measurement was right; the
CONCLUSION was too broad. The answer is not to use `Popen`. `CreateProcessW` with
`PROC_THREAD_ATTRIBUTE_JOB_LIST` puts the process in the job atomically at
creation, with no window to race, and job membership is inherited by every
descendant.

Measured on this tree: TotalProcesses 2 for `cmd` plus its grandchild, CPU
accumulating to 1.91s and RETAINED after both exited, I/O counters populated, and
PeakJobMemoryUsed reporting 314.8 MiB against a 300 MiB grandchild allocation --
all without setting any limit on the job.

That matters beyond tidiness. The poll-based design it replaces closed each
descendant's handle after every sample, so a child that was observed, did more
work, and exited between polls lost its final counters: the totals were a lower
bound rather than a conservative sum. For a tool whose whole purpose is accurate
measurement, that is disqualifying. The job counts terminated processes by
construction, so there is no handle lifetime to manage and no (pid, creation-time)
identity to get wrong.

The one thing the job does not give is CURRENT working set -- its peak fields are
COMMIT CHARGE, which is why they are named tree_peak_commit_bytes rather than
private bytes. Live working set still comes from a per-poll walk, but of the job's
own process-id list rather than a toolhelp snapshot, so membership is exact, and a
failed enumeration reports itself instead of summing to a confident zero.

The commit peak is a high-water mark the kernel maintains CONTINUOUSLY, so it
captures a spike a sampler would miss entirely. Measured: a child allocated 400 MiB
and exited between two deliberately slow polls, so the live walk saw [2, 20, 0] MiB
and never observed it, while the job reported 415.4 MiB.

Completion is "the root has exited AND no member is still running", not just the
root exiting -- a launcher can return while its work continues, which is UAT's
exact shape. Note that WaitForSingleObject on a job handle does NOT mean this: a
job signals when its time limit expires, not when it empties.

SYSTEM COUNTERS. `sample_system` reports physical-memory availability, so a phase
starved by memory pressure is distinguishable from one that is simply busy.
System-wide DISK counters were specified in plan section 3.1 and are deliberately
NOT implemented: Windows exposes them only through PDH or a DeviceIoControl on the
physical drive, and the job's own I/O counters already answer the question that
actually drives decisions here -- how much I/O THIS phase performs. The plan has
been corrected rather than left claiming a capability this does not have.

Stdlib-only (ctypes) on purpose: the bundle ships an embeddable CPython with no
site-packages, so psutil is not available to the wizard's pipeline. Windows-only,
matching the pipeline; the sampling entry points degrade to `None` rather than
raising on other platforms, so tests and any non-Windows use stay quiet. The one
exception is `run_monitored(tree=True)`, which raises NotImplementedError off
Windows: job objects have no equivalent, and silently measuring nothing would be
worse than saying so.

Lives in ue/Tools/ rather than tools/ for a distribution reason, matching
manifest_io.py: `make_product_bundle.py` copies `ue/` wholesale (excluding only
Intermediate/Saved/DerivedDataCache/PDBs/AcAssets) but copies `tools/` through an
explicit allowlist (`BUNDLED_TOOL_FILES`). A shared module placed in `tools/` is therefore
silently absent from a shipped bundle -- the same class of drift the 2026-08-03
distribution audit found. Orchestrator scripts under `tools/` reach in here via a
sys.path insert.
"""

import ctypes
import os
import subprocess
import threading
import time

POLL_SECONDS = 1.0

_IS_WINDOWS = os.name == "nt"

if _IS_WINDOWS:
    import msvcrt

# OpenProcess access rights. QUERY_LIMITED_INFORMATION is the Vista+ right that a
# same-user caller reliably gets against elevated-ish children; VM_READ is what
# GetProcessMemoryInfo additionally needs.
_PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
_PROCESS_VM_READ = 0x0010

class _ProcessMemoryCountersEx(ctypes.Structure):
    _fields_ = [
        ("cb", ctypes.c_ulong),
        ("PageFaultCount", ctypes.c_ulong),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
        ("PrivateUsage", ctypes.c_size_t),
    ]


class _FileTime(ctypes.Structure):
    _fields_ = [
        ("low", ctypes.c_ulong),
        ("high", ctypes.c_ulong),
    ]


class _IoCounters(ctypes.Structure):
    _fields_ = [
        ("read_operations", ctypes.c_ulonglong),
        ("write_operations", ctypes.c_ulonglong),
        ("other_operations", ctypes.c_ulonglong),
        ("read_bytes", ctypes.c_ulonglong),
        ("write_bytes", ctypes.c_ulonglong),
        ("other_bytes", ctypes.c_ulonglong),
    ]


class _MemoryStatusEx(ctypes.Structure):
    _fields_ = [
        ("dwLength", ctypes.c_ulong),
        ("dwMemoryLoad", ctypes.c_ulong),
        ("ullTotalPhys", ctypes.c_ulonglong),
        ("ullAvailPhys", ctypes.c_ulonglong),
        ("ullTotalPageFile", ctypes.c_ulonglong),
        ("ullAvailPageFile", ctypes.c_ulonglong),
        ("ullTotalVirtual", ctypes.c_ulonglong),
        ("ullAvailVirtual", ctypes.c_ulonglong),
        ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
    ]


def _file_time_seconds(value):
    return ((int(value.high) << 32) | int(value.low)) / 10_000_000.0


def _sample_handle(handle):
    """Memory, CPU, I/O, and handle counters for one already-open process handle."""
    counters = _ProcessMemoryCountersEx()
    counters.cb = ctypes.sizeof(counters)
    try:
        get_memory = ctypes.windll.psapi.GetProcessMemoryInfo
        get_memory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong]
        get_memory.restype = ctypes.c_int
        ok = get_memory(ctypes.c_void_p(handle), ctypes.byref(counters), counters.cb)
    except (AttributeError, OSError, TypeError, ValueError):
        return None
    if not ok:
        return None
    sample = {
        "working_set": int(counters.WorkingSetSize),
        "peak_working_set": int(counters.PeakWorkingSetSize),
        "private": int(counters.PrivateUsage),
        "peak_pagefile": int(counters.PeakPagefileUsage),
        "page_faults": int(counters.PageFaultCount),
    }
    try:
        kernel_time = _FileTime()
        user_time = _FileTime()
        creation_time = _FileTime()
        exit_time = _FileTime()
        get_times = ctypes.windll.kernel32.GetProcessTimes
        get_times.argtypes = [ctypes.c_void_p] + [ctypes.c_void_p] * 4
        get_times.restype = ctypes.c_int
        if get_times(ctypes.c_void_p(handle), ctypes.byref(creation_time),
                     ctypes.byref(exit_time), ctypes.byref(kernel_time),
                     ctypes.byref(user_time)):
            sample["kernel_cpu_seconds"] = _file_time_seconds(kernel_time)
            sample["user_cpu_seconds"] = _file_time_seconds(user_time)

        io = _IoCounters()
        get_io = ctypes.windll.kernel32.GetProcessIoCounters
        get_io.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        get_io.restype = ctypes.c_int
        if get_io(ctypes.c_void_p(handle), ctypes.byref(io)):
            sample.update({name: int(getattr(io, name)) for name, _kind in io._fields_})

        handles = ctypes.c_ulong()
        get_handles = ctypes.windll.kernel32.GetProcessHandleCount
        get_handles.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        get_handles.restype = ctypes.c_int
        if get_handles(ctypes.c_void_p(handle), ctypes.byref(handles)):
            sample["handles"] = int(handles.value)
    except (AttributeError, OSError, TypeError, ValueError):
        pass
    return sample


def sample_process_memory(process):
    """Return child memory, CPU, I/O, and handle counters on Windows when available.

    Kept on `subprocess.Popen._handle` (rather than reopening by pid) because the
    handle stays queryable after `wait()` on Windows, which is what lets the caller
    catch a short final peak between the last poll and process exit.
    """
    if not _IS_WINDOWS or not hasattr(process, "_handle"):
        return None
    return _sample_handle(int(process._handle))


def sample_system():
    """System-wide memory pressure, so a starved phase is distinguishable from a busy one."""
    if not _IS_WINDOWS:
        return None
    status = _MemoryStatusEx()
    status.dwLength = ctypes.sizeof(status)
    try:
        ok = ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    except (AttributeError, OSError, TypeError, ValueError):
        return None
    if not ok:
        return None
    return {
        "system_memory_load_percent": int(status.dwMemoryLoad),
        "system_total_physical_bytes": int(status.ullTotalPhys),
        "system_available_physical_bytes": int(status.ullAvailPhys),
    }


# --- job-object process-tree accounting -------------------------------------------
# Win10+/Server2016+ (the attribute's documented floor, not the job object's).
# PROC_THREAD_ATTRIBUTE_JOB_LIST is what makes this raceless: the
# process is IN the job before its first instruction runs, and descendants inherit
# membership at creation.
_PROC_THREAD_ATTRIBUTE_JOB_LIST = 0x0002000D
_PROC_THREAD_ATTRIBUTE_HANDLE_LIST = 0x00020002
_STARTF_USESTDHANDLES = 0x00000100
_STD_INPUT_HANDLE = -10
_HANDLE_FLAG_INHERIT = 0x00000001
_EXTENDED_STARTUPINFO_PRESENT = 0x00080000
_CREATE_UNICODE_ENVIRONMENT = 0x00000400
_JOB_BASIC_AND_IO_ACCOUNTING = 8
_JOB_EXTENDED_LIMIT_INFORMATION = 9
_JOB_BASIC_PROCESS_ID_LIST = 3
# When the last handle to the job closes -- our process holds the only one -- kill
# every member. This is the guarantee that a crashed, interrupted, or hard-killed
# run cannot orphan an 86-process cook, independent of whether the explicit
# terminate() succeeds. It caps nothing; the accounting counters are unaffected.
_JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000
_WAIT_OBJECT_0 = 0x00000000
_WAIT_FAILED = 0xFFFFFFFF
# Consecutive job-query failures before completion is assumed rather than observed.
_MAX_QUERY_FAILURES = 5
# Distinct non-success codes guard against false success:
# a run whose outcome could not be established must not read as success.
_EXIT_CODE_UNREADABLE = 5
_EXIT_CODE_TREE_INCOMPLETE = 6
_INFINITE = 0xFFFFFFFF


class _StartupInfoW(ctypes.Structure):
    _fields_ = [("cb", ctypes.c_ulong), ("lpReserved", ctypes.c_wchar_p),
                ("lpDesktop", ctypes.c_wchar_p), ("lpTitle", ctypes.c_wchar_p),
                ("dwX", ctypes.c_ulong), ("dwY", ctypes.c_ulong),
                ("dwXSize", ctypes.c_ulong), ("dwYSize", ctypes.c_ulong),
                ("dwXCountChars", ctypes.c_ulong), ("dwYCountChars", ctypes.c_ulong),
                ("dwFillAttribute", ctypes.c_ulong), ("dwFlags", ctypes.c_ulong),
                ("wShowWindow", ctypes.c_ushort), ("cbReserved2", ctypes.c_ushort),
                ("lpReserved2", ctypes.POINTER(ctypes.c_byte)),
                ("hStdInput", ctypes.c_void_p), ("hStdOutput", ctypes.c_void_p),
                ("hStdError", ctypes.c_void_p)]


class _StartupInfoExW(ctypes.Structure):
    _fields_ = [("StartupInfo", _StartupInfoW), ("lpAttributeList", ctypes.c_void_p)]


class _ProcessInformation(ctypes.Structure):
    _fields_ = [("hProcess", ctypes.c_void_p), ("hThread", ctypes.c_void_p),
                ("dwProcessId", ctypes.c_ulong), ("dwThreadId", ctypes.c_ulong)]


class _JobBasicAccounting(ctypes.Structure):
    _fields_ = [("TotalUserTime", ctypes.c_longlong),
                ("TotalKernelTime", ctypes.c_longlong),
                ("ThisPeriodTotalUserTime", ctypes.c_longlong),
                ("ThisPeriodTotalKernelTime", ctypes.c_longlong),
                ("TotalPageFaultCount", ctypes.c_ulong),
                ("TotalProcesses", ctypes.c_ulong),
                ("ActiveProcesses", ctypes.c_ulong),
                ("TotalTerminatedProcesses", ctypes.c_ulong)]


class _JobBasicAndIoAccounting(ctypes.Structure):
    _fields_ = [("BasicInfo", _JobBasicAccounting), ("IoInfo", _IoCounters)]


class _JobBasicLimit(ctypes.Structure):
    _fields_ = [("PerProcessUserTimeLimit", ctypes.c_longlong),
                ("PerJobUserTimeLimit", ctypes.c_longlong),
                ("LimitFlags", ctypes.c_ulong),
                ("MinimumWorkingSetSize", ctypes.c_size_t),
                ("MaximumWorkingSetSize", ctypes.c_size_t),
                ("ActiveProcessLimit", ctypes.c_ulong),
                ("Affinity", ctypes.POINTER(ctypes.c_ulong)),
                ("PriorityClass", ctypes.c_ulong),
                ("SchedulingClass", ctypes.c_ulong)]


class _JobExtendedLimit(ctypes.Structure):
    _fields_ = [("BasicLimitInformation", _JobBasicLimit), ("IoInfo", _IoCounters),
                ("ProcessMemoryLimit", ctypes.c_size_t),
                ("JobMemoryLimit", ctypes.c_size_t),
                ("PeakProcessMemoryUsed", ctypes.c_size_t),
                ("PeakJobMemoryUsed", ctypes.c_size_t)]


def _kernel32():
    """kernel32 with EXPLICIT signatures.

    ctypes defaults a foreign function's return to C int, which truncates a HANDLE
    on 64-bit -- producing a plausible wrong value rather than an error, which is
    the worst kind of failure to debug. Every handle-returning call used here is
    declared.
    """
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateJobObjectW.restype = ctypes.c_void_p
    k32.CreateJobObjectW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
    k32.QueryInformationJobObject.restype = ctypes.c_int
    k32.QueryInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int,
                                              ctypes.c_void_p, ctypes.c_ulong,
                                              ctypes.c_void_p]
    k32.InitializeProcThreadAttributeList.restype = ctypes.c_int
    k32.UpdateProcThreadAttribute.restype = ctypes.c_int
    k32.CreateProcessW.restype = ctypes.c_int
    k32.OpenProcess.restype = ctypes.c_void_p
    k32.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
    k32.CloseHandle.argtypes = [ctypes.c_void_p]
    k32.WaitForSingleObject.restype = ctypes.c_ulong
    k32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    k32.GetExitCodeProcess.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    k32.CreatePipe.restype = ctypes.c_int
    k32.CreatePipe.argtypes = [ctypes.POINTER(ctypes.c_void_p),
                               ctypes.POINTER(ctypes.c_void_p),
                               ctypes.c_void_p, ctypes.c_ulong]
    k32.SetHandleInformation.restype = ctypes.c_int
    k32.SetHandleInformation.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                                        ctypes.c_ulong]
    k32.GetStdHandle.restype = ctypes.c_void_p
    k32.GetStdHandle.argtypes = [ctypes.c_int]
    k32.IsProcessInJob.restype = ctypes.c_int
    k32.IsProcessInJob.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                   ctypes.POINTER(ctypes.c_int)]
    k32.TerminateJobObject.restype = ctypes.c_int
    k32.TerminateJobObject.argtypes = [ctypes.c_void_p, ctypes.c_uint]
    k32.SetInformationJobObject.restype = ctypes.c_int
    k32.SetInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int,
                                            ctypes.c_void_p, ctypes.c_ulong]
    return k32


def _hundred_ns_seconds(value):
    return int(value) / 10_000_000.0


def _environment_block(env):
    """Build a CreateProcessW Unicode environment block, or None to inherit.

    Windows requires the strings SORTED case-insensitively in Unicode order --
    `subprocess` does this too, and an unsorted block is accepted by some consumers
    and quietly mishandled by others. Names and values are validated rather than
    concatenated blindly: an embedded NUL would silently truncate the block and
    every variable after it would vanish.
    """
    if env is None:
        return None
    items = []
    for name, value in env.items():
        name, value = str(name), str(value)
        if "\0" in name or "\0" in value:
            raise ValueError(f"environment variable {name!r} contains a NUL")
        if "=" in name[1:]:
            # A LEADING '=' is legal -- Windows' hidden per-drive entries (=C:) use
            # that form. Anywhere else it would split name from value.
            raise ValueError(f"environment variable name {name!r} contains '='")
        items.append((name, value))
    items.sort(key=lambda item: item[0].upper())
    joined = "".join(f"{name}={value}\0" for name, value in items) + "\0"
    return ctypes.create_unicode_buffer(joined)


class JobTree:
    """Launch a command inside a fresh job object and account for the whole tree.

    Everything the poll-based predecessor had to reconstruct -- the CPU of processes
    that already exited, peak memory across the tree, how many processes there ever
    were -- the kernel maintains here, terminated members included. So there is no
    handle lifetime to manage and no (pid, creation-time) identity to get wrong,
    which were the two ways the previous design lost work it had already observed.

    What the job does NOT maintain is current working set: its peak fields are
    commit charge. That alone comes from a per-poll walk, of the job's own
    process-id list rather than a toolhelp snapshot, so membership is exact.
    """

    def __init__(self, command, env=None, cwd=None, capture_output=False):
        self.k32 = _kernel32()
        self.capture_output = capture_output
        self.stdout = None
        self._stdin_file = None
        self.job = None
        self.process = None
        self.pid = None
        self.returncode = None
        self.completion_observed = None
        self._enumeration_failures = 0
        self._wait_failures = 0
        self._wait_failed = False
        self._timed_wait_failures = 0
        self._attr_buffer = None
        self._start(command, env, cwd)

    def _start(self, command, env, cwd):
        # Everything allocated here is released on ANY failure. Construction happens
        # before the caller's try/finally can reach it, so a raise partway through
        # used to strand the job handle and sometimes the attribute list.
        k32 = self.k32
        attrs = None
        write_end = None
        stdin_handle = None
        try:
            self.job = k32.CreateJobObjectW(None, None)
            if not self.job:
                raise OSError(ctypes.get_last_error(), "CreateJobObjectW failed")

            # Set kill-on-close BEFORE any child joins the job, so there is no window
            # in which a member could outlive the handle. terminate() is the prompt
            # path on an interrupt; this is the guarantee behind it.
            limit = _JobExtendedLimit()
            limit.BasicLimitInformation.LimitFlags = (
                _JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE)
            if not k32.SetInformationJobObject(
                    self.job, _JOB_EXTENDED_LIMIT_INFORMATION,
                    ctypes.byref(limit), ctypes.sizeof(limit)):
                raise OSError(ctypes.get_last_error(),
                              "SetInformationJobObject(KILL_ON_JOB_CLOSE) failed")

            # Two attributes when capturing: the job list, and an explicit handle
            # list. The handle list is what lets the child inherit ONLY the handles
            # we name -- STARTF_USESTDHANDLES requires bInheritHandles=True, and
            # without the list that would hand over every inheritable handle this
            # process holds. When capturing we name exactly two: the pipe's write
            # end, and a fresh NUL handle for the child's stdin.
            if self.capture_output:
                write_end = self._open_capture_pipe()
                stdin_handle = self._open_child_stdin()
            attribute_count = 2 if write_end is not None else 1
            size = ctypes.c_size_t(0)
            k32.InitializeProcThreadAttributeList(
                None, attribute_count, 0, ctypes.byref(size))
            self._attr_buffer = (ctypes.c_byte * size.value)()
            candidate = ctypes.cast(self._attr_buffer, ctypes.c_void_p)
            if not k32.InitializeProcThreadAttributeList(
                    candidate, attribute_count, 0, ctypes.byref(size)):
                raise OSError(ctypes.get_last_error(),
                              "InitializeProcThreadAttributeList failed")
            attrs = candidate
            handles = (ctypes.c_void_p * 1)(self.job)
            if not k32.UpdateProcThreadAttribute(
                    attrs, 0, ctypes.c_size_t(_PROC_THREAD_ATTRIBUTE_JOB_LIST),
                    handles, ctypes.sizeof(handles), None, None):
                raise OSError(ctypes.get_last_error(),
                              "UpdateProcThreadAttribute failed")
            if write_end is not None:
                # Every std handle we hand the child MUST be in this list, or
                # STARTF_USESTDHANDLES points the child at handle values it never
                # inherited. That is the bug the stdin line below fixes: the old
                # code passed the parent's own stdin handle, which is meaningless
                # in the child.
                inherited = (ctypes.c_void_p * 2)(write_end, stdin_handle)
                if not k32.UpdateProcThreadAttribute(
                        attrs, 0, ctypes.c_size_t(_PROC_THREAD_ATTRIBUTE_HANDLE_LIST),
                        inherited, ctypes.sizeof(inherited), None, None):
                    raise OSError(ctypes.get_last_error(),
                                  "UpdateProcThreadAttribute(HANDLE_LIST) failed")

            startup = _StartupInfoExW()
            startup.StartupInfo.cb = ctypes.sizeof(_StartupInfoExW)
            startup.lpAttributeList = attrs
            if write_end is not None:
                # A NUL stdin, not the parent's: it is a valid inherited handle
                # (so a child that reads stdin sees clean EOF instead of an invalid
                # handle), and it avoids the contended-stdin hang a shared pipe once
                # caused when a stdio child inherited its parent's blocked stdin.
                startup.StartupInfo.dwFlags = _STARTF_USESTDHANDLES
                startup.StartupInfo.hStdOutput = write_end
                startup.StartupInfo.hStdError = write_end
                startup.StartupInfo.hStdInput = stdin_handle
            info = _ProcessInformation()
            line = (command if isinstance(command, str)
                    else subprocess.list2cmdline(command))
            block, flags = _environment_block(env), _EXTENDED_STARTUPINFO_PRESENT
            if block is not None:
                flags |= _CREATE_UNICODE_ENVIRONMENT
            # Inheritance is True only when capturing, and then the handle list above
            # narrows it to the pipe alone. Without capture it stays False: the child
            # gets its console by attaching to this one, not by inheritance, so
            # inheriting everything would leak files and sockets for nothing.
            ok = k32.CreateProcessW(None, ctypes.create_unicode_buffer(line), None,
                                    None, write_end is not None, flags, block, cwd,
                                    ctypes.byref(startup), ctypes.byref(info))
            if not ok:
                raise OSError(ctypes.get_last_error(),
                              "CreateProcessW failed for %r" % (line,))
            k32.CloseHandle(info.hThread)
            self.process = info.hProcess
            self.pid = int(info.dwProcessId)
        except BaseException:
            if self.job:
                k32.CloseHandle(self.job)
                self.job = None
            # The read end has no owner yet on this path (the caller never got a
            # JobTree back), so close it here or it leaks for the process lifetime.
            if self.stdout is not None:
                try:
                    self.stdout.close()
                except OSError:
                    pass
                self.stdout = None
            raise
        finally:
            if attrs is not None:
                k32.DeleteProcThreadAttributeList(attrs)
            # The PARENT's copies of the inheritable handles must go once the child
            # holds its own, or the pipe never reports EOF: the child exiting would
            # still leave a writer open and the reader would block forever. The NUL
            # stdin is a CRT file object, so closing it drops the parent's handle.
            if write_end is not None:
                k32.CloseHandle(ctypes.c_void_p(write_end))
            if self._stdin_file is not None:
                try:
                    self._stdin_file.close()
                except OSError:
                    pass
                self._stdin_file = None

    def _open_capture_pipe(self):
        """Create the stdout pipe and return the child's (inheritable) write end.

        Only the WRITE end is marked inheritable, and the handle list in _start
        narrows the child's inheritance to exactly it. The read end is wrapped in a
        Python file object so callers stream it exactly as they streamed Popen's.
        Every Win32 call is checked, and both raw handles are closed on any failure
        before the read end is handed to the CRT.
        """
        read_end = ctypes.c_void_p()
        write_end = ctypes.c_void_p()
        if not self.k32.CreatePipe(ctypes.byref(read_end), ctypes.byref(write_end),
                                   None, 0):
            raise OSError(ctypes.get_last_error(), "CreatePipe failed")
        try:
            # The read end must NOT reach the child, or the pipe never reports EOF
            # when the child exits: a writer would still be open.
            if not self.k32.SetHandleInformation(read_end, _HANDLE_FLAG_INHERIT, 0):
                raise OSError(ctypes.get_last_error(),
                              "SetHandleInformation(read end) failed")
            if not self.k32.SetHandleInformation(write_end, _HANDLE_FLAG_INHERIT,
                                                 _HANDLE_FLAG_INHERIT):
                raise OSError(ctypes.get_last_error(),
                              "SetHandleInformation(write end) failed")
            # open_osfhandle takes ownership of the read end: after this line the fd
            # owns it, and closing the fd closes the handle. Do it last so the raw
            # close in the except below cannot double-close a CRT-owned handle.
            descriptor = msvcrt.open_osfhandle(read_end.value, os.O_RDONLY)
        except BaseException:
            self.k32.CloseHandle(read_end)
            self.k32.CloseHandle(write_end)
            raise
        try:
            self.stdout = os.fdopen(descriptor, "r", encoding="utf-8",
                                    errors="replace", newline="")
        except BaseException:
            os.close(descriptor)  # owns the read end now; this releases it
            self.k32.CloseHandle(write_end)
            raise
        return write_end.value

    def _open_child_stdin(self):
        """A valid, inheritable, empty stdin for the child: the NUL device.

        STARTF_USESTDHANDLES means we must give the child a real stdin handle. The
        parent's own console-input handle is not in the inherit list, so it would
        be a dangling value in the child; NUL is both valid and quiet. The CRT file
        object is held on self so _start's finally closes the parent's copy once the
        child owns its inherited duplicate.
        """
        fh = open(os.devnull, "rb")
        self._stdin_file = fh
        handle = msvcrt.get_osfhandle(fh.fileno())
        if not self.k32.SetHandleInformation(ctypes.c_void_p(handle),
                                             _HANDLE_FLAG_INHERIT,
                                             _HANDLE_FLAG_INHERIT):
            raise OSError(ctypes.get_last_error(),
                          "SetHandleInformation(child stdin) failed")
        # An int, like _open_capture_pipe's write_end, so the inherit-list array and
        # the STARTUPINFO handle fields are populated uniformly.
        return handle

    def _query(self, info_class, structure):
        value = structure()
        returned = ctypes.c_ulong()
        if not self.k32.QueryInformationJobObject(
                self.job, info_class, ctypes.byref(value), ctypes.sizeof(value),
                ctypes.byref(returned)):
            return None
        return value

    def member_pids(self):
        """The job's CURRENT members, exact by construction, or None if unknown.

        Returns None rather than an empty list when enumeration cannot be completed.
        The distinction matters: an empty list is a real answer ("the job has no live
        members"), while a failed query returning [] would be summed into a
        working_set of 0 -- a confident, wrong number in a memory measurement.

        The buffer grows from the kernel's own reported count, so a truncated read is
        never accepted as the whole membership.
        """
        capacity = 64
        for _attempt in range(8):
            class _IdList(ctypes.Structure):
                _fields_ = [("NumberOfAssignedProcesses", ctypes.c_ulong),
                            ("NumberOfProcessIdsInList", ctypes.c_ulong),
                            ("ProcessIdList", ctypes.c_size_t * capacity)]

            value = self._query(_JOB_BASIC_PROCESS_ID_LIST, _IdList)
            if value is None:
                # The documented failure for a too-small buffer. Grow from what the
                # kernel says it needs rather than a fixed ladder.
                capacity *= 4
                continue
            assigned = int(value.NumberOfAssignedProcesses)
            listed = int(value.NumberOfProcessIdsInList)
            if listed < assigned:
                capacity = max(capacity * 2, assigned + 16)
                continue
            return [int(value.ProcessIdList[i]) for i in range(min(listed, capacity))]
        return None

    def sample(self):
        """Cumulative job accounting plus the live members' working set."""
        sample = {}
        accounting = self._query(_JOB_BASIC_AND_IO_ACCOUNTING, _JobBasicAndIoAccounting)
        # The cumulative counters ARE the measurement. A sample that could not read
        # them is not a quieter sample, it is an absent one, and a transient failure
        # on the FINAL sample would otherwise return success while underreporting
        # every total.
        sample["tree_accounting_observed"] = accounting is not None
        if accounting is not None:
            basic, counters = accounting.BasicInfo, accounting.IoInfo
            sample.update({
                "tree_cpu_seconds": round(
                    _hundred_ns_seconds(basic.TotalUserTime)
                    + _hundred_ns_seconds(basic.TotalKernelTime), 3),
                "tree_user_cpu_seconds": _hundred_ns_seconds(basic.TotalUserTime),
                "tree_kernel_cpu_seconds": _hundred_ns_seconds(basic.TotalKernelTime),
                "tree_page_faults": int(basic.TotalPageFaultCount),
                "tree_processes_seen": int(basic.TotalProcesses),
                "tree_process_count": int(basic.ActiveProcesses),
                # _IoCounters mirrors Win32 IO_COUNTERS field-for-field in order, but
                # was declared with snake_case names during the original extraction.
                "tree_read_bytes": int(counters.read_bytes),
                "tree_write_bytes": int(counters.write_bytes),
                "tree_other_bytes": int(counters.other_bytes),
                "tree_read_operations": int(counters.read_operations),
                "tree_write_operations": int(counters.write_operations),
                "tree_other_operations": int(counters.other_operations),
            })
        extended = self._query(_JOB_EXTENDED_LIMIT_INFORMATION, _JobExtendedLimit)
        # Guarded like the basic query: peak_commit_bytes is a headline figure, and a
        # failure on the FINAL sample would silently fall back to an earlier, lower
        # reading while the run still reported success.
        sample["tree_commit_observed"] = extended is not None
        if extended is not None:
            # COMMIT CHARGE, not private working set -- Win32 calls it "memory used".
            # Named accordingly rather than as private bytes, which it is not.
            #
            # It is a high-water mark the kernel maintains CONTINUOUSLY, which is the
            # property that matters here and is worth recording how it was checked:
            # a child allocated 400 MiB and exited between two deliberately slow
            # polls, so the live walk saw [2, 20, 0] MiB and never observed the
            # spike, while the job reported 415.4 MiB. A poll-based sampler cannot
            # do that.
            sample["tree_peak_commit_bytes"] = int(extended.PeakJobMemoryUsed)
            sample["tree_peak_process_commit_bytes"] = int(
                extended.PeakProcessMemoryUsed)

        # The job tracks commit high-water marks, not working set. Sample the live
        # members for working-set and private-byte totals used in worker sizing.
        members = self.member_pids()
        if members is None:
            # Enumeration failed. Reporting 0 here would be a plausible-looking lie
            # in a memory measurement, so the keys are omitted and the caller sees
            # the gap instead of a confident zero.
            sample["tree_members_enumerated"] = False
        else:
            totals = {"working_set": 0, "peak_working_set": 0, "private": 0,
                      "peak_pagefile": 0}
            unsampled = 0
            for pid in members:
                handle = self.k32.OpenProcess(
                    _PROCESS_QUERY_LIMITED_INFORMATION | _PROCESS_VM_READ, False, pid)
                if not handle:
                    # An earlier version read ERROR_INVALID_PARAMETER as proof the
                    # pid had exited and kept the total "complete". That is not what
                    # the API guarantees -- it is documented for pid 0, not as a
                    # general vanished-process signal -- so any member we cannot open
                    # now makes the sample unobserved rather than silently short.
                    unsampled += 1
                    continue
                try:
                    # PID REUSE: the pid came from a list that is already a moment
                    # old, so the process now behind it may be a different one
                    # entirely. Without this check its memory would be added to the
                    # tree total and the sample marked fully observed.
                    in_job = ctypes.c_int(0)
                    verified = bool(self.k32.IsProcessInJob(
                        handle, self.job, ctypes.byref(in_job))) and bool(in_job.value)
                    member = _sample_handle(handle) if verified else None
                finally:
                    self.k32.CloseHandle(handle)
                if member:
                    for key in totals:
                        totals[key] += member.get(key, 0)
                else:
                    unsampled += 1
            # Emitted under the GENERIC key names on purpose. run_monitored's peak
            # tracking and AggregateTelemetry's overlap arithmetic both read
            # working_set/peak_working_set/private/peak_pagefile, so a tree sample
            # that carried only tree_* keys made both report zero memory -- while the
            # samples themselves held the right numbers.
            if unsampled:
                # A PARTIAL failure is not an observation. Publishing a short total
                # under the generic keys would let it through every consumer as a
                # real, lower number -- worse than an obvious gap, because nothing
                # downstream can tell it was short.
                sample["tree_members_enumerated"] = False
                sample["tree_members_unsampled"] = unsampled
            else:
                sample.update(totals)
                sample["tree_members_enumerated"] = True
        system = sample_system()
        if system:
            sample.update(system)
        return sample or None

    def poll(self):
        """The ROOT process's exit code once it has exited, else None.

        Exit is decided by WAITING on the handle, not by comparing the exit code to
        STILL_ACTIVE (259). 259 is a value a process can legitimately exit WITH, and
        treating it as "still running" makes completion never arrive -- Microsoft
        warns about exactly this. The wait answers the question unambiguously; the
        exit code is then only read, never interpreted.
        """
        if self.returncode is None and self.process:
            wait = self.k32.WaitForSingleObject(self.process, 0)
            if wait == _WAIT_OBJECT_0:
                self._wait_failures = 0
                code = ctypes.c_ulong()
                if self.k32.GetExitCodeProcess(self.process, ctypes.byref(code)):
                    self.returncode = int(code.value)
                else:
                    # Signaled, so it HAS exited; the code is simply unreadable.
                    self.returncode = _EXIT_CODE_UNREADABLE
            elif wait == _WAIT_FAILED:
                self.note_wait_failure()
            else:
                self._wait_failures = 0
        return self.returncode

    def note_wait_failure(self, timed=False):
        """Count a failed wait from EITHER wait path and go sticky at the bound.

        A failed wait returns immediately, so treating it as "still running" spins.
        An earlier version counted only the zero-timeout path and, on reaching the
        bound, set a synthetic return code -- which `tree_finished` then read as
        "the root exited", so a subsequent successful ActiveProcesses==0 could
        OVERWRITE completion_observed back to True, and a non-zero count looped
        forever. The failure is sticky now, and checked first.
        """
        if timed:
            self._timed_wait_failures += 1
        else:
            self._wait_failures += 1
        if (self._wait_failures >= _MAX_QUERY_FAILURES
                or self._timed_wait_failures >= _MAX_QUERY_FAILURES):
            self._wait_failed = True
            self.completion_observed = False
            if self.returncode is None:
                self.returncode = _EXIT_CODE_UNREADABLE

    def active_members(self):
        accounting = self._query(_JOB_BASIC_AND_IO_ACCOUNTING, _JobBasicAndIoAccounting)
        if accounting is None:
            return None
        return int(accounting.BasicInfo.ActiveProcesses)

    def wait_for_tree(self, poll_seconds):
        """Block up to `poll_seconds`, whether or not the root has already exited.

        Waiting on the root handle is only a sleep while the root is RUNNING. Once it
        exits the handle stays signaled, so the wait returns instantly and the caller
        spins -- burning a core and flooding the sample series precisely during the
        window this design exists to cover, where descendants outlive the launcher.
        """
        if self.poll() is None and not self._wait_failed:
            if self.k32.WaitForSingleObject(
                    self.process, int(poll_seconds * 1000)) == _WAIT_FAILED:
                # Counted, not just slept through: a wait failing HERE is the same
                # condition as one failing in poll(), and only counting one path let
                # the bound never be reached.
                self.note_wait_failure(timed=True)
                time.sleep(poll_seconds)
        else:
            time.sleep(poll_seconds)

    def tree_finished(self):
        """True once the root has exited AND no job member is still running.

        The root exiting is NOT the tree finishing: a launcher can return while the
        work it started continues, and treating that as completion stops monitoring
        mid-phase and closes the job while members are alive. UAT is exactly that
        shape.

        Note this is deliberately not `WaitForSingleObject` on the job handle: a job
        becomes signaled when its TIME LIMIT expires, not when it empties. The
        API-level way to block until a job empties is an IO completion port and
        JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO, which is more machinery than a sampler
        polling once a second needs -- it is already awake to ask.
        """
        # Checked FIRST and sticky: once waiting has failed past the bound, no later
        # query result may promote the run back to "observed complete".
        if self._wait_failed:
            self.completion_observed = False
            return True
        if self.poll() is None:
            return False
        active = self.active_members()
        if active is None:
            # The job can no longer be interrogated. Treating that as "not finished"
            # would loop forever, so give it a bounded number of tries and then stop,
            # recording that completion was assumed rather than observed.
            self._enumeration_failures += 1
            if self._enumeration_failures >= _MAX_QUERY_FAILURES:
                self.completion_observed = False
                return True
            return False
        self._enumeration_failures = 0
        if active == 0:
            self.completion_observed = True
            return True
        return False

    def wait(self, timeout=None):
        """Wait up to `timeout` for the ROOT; completion is decided by tree_finished."""
        millis = _INFINITE if timeout is None else int(timeout * 1000)
        self.k32.WaitForSingleObject(self.process, millis)
        return self.poll()

    def terminate(self):
        """Kill every process in the job. Used on an exceptional exit so an
        interrupted run does not orphan the tree it launched."""
        if self.job:
            try:
                self.k32.TerminateJobObject(self.job, 1)
            except (AttributeError, OSError, ValueError):
                pass

    def close(self):
        # The read end owns a file descriptor; leaving it open leaks one per
        # measured child. Callers that stream job.stdout must finish draining before
        # close() -- run_monitored joins its reader thread first for exactly this.
        if self.stdout is not None:
            try:
                self.stdout.close()
            except OSError:
                pass
            self.stdout = None
        for handle in (self.process, self.job):
            if handle:
                try:
                    self.k32.CloseHandle(handle)
                except (AttributeError, OSError, TypeError, ValueError):
                    pass
        self.process = self.job = None


def summarize_samples(samples, elapsed_seconds, sample_interval=POLL_SECONDS):
    """Deltas across a whole sampled run: CPU seconds, average cores, I/O, handles."""
    if not samples:
        return {}
    first = samples[0]
    last = samples[-1]
    summary = {"sample_count": len(samples), "sample_interval_seconds": sample_interval}
    cpu_keys = ("kernel_cpu_seconds", "user_cpu_seconds")
    if all(key in first and key in last for key in cpu_keys):
        # Single-process counters are absolute readings, so the run total is a delta.
        cpu_seconds = sum(last[key] - first[key] for key in cpu_keys)
        summary["cpu_seconds"] = round(cpu_seconds, 3)
        summary["average_cpu_cores"] = (round(cpu_seconds / elapsed_seconds, 3)
                                        if elapsed_seconds > 0 else None)
    for key in ("read_bytes", "write_bytes", "other_bytes", "read_operations",
                "write_operations", "other_operations", "page_faults"):
        if key in first and key in last:
            summary[key] = max(0, last[key] - first[key])

    # The job's tree_* counters already accumulate over every process it ever held,
    # so the run total is the final reading -- a delta would subtract the work the
    # tree had already done by the first poll. max() rather than last[] because a
    # final sample taken after exit can see fewer live processes, never fewer totals.
    tree_totals = ("tree_cpu_seconds", "tree_read_bytes", "tree_write_bytes",
                   "tree_other_bytes", "tree_read_operations", "tree_write_operations",
                   "tree_other_operations", "tree_page_faults", "tree_processes_seen",
                   # The job's own peaks, which cover terminated members. Omitting
                   # these left the summary reporting no tree memory at all while the
                   # samples carried it correctly.
                   "tree_peak_commit_bytes", "tree_peak_process_commit_bytes")
    for key in tree_totals:
        values = [sample[key] for sample in samples if key in sample]
        if values:
            summary[key] = max(values)
    if "tree_cpu_seconds" in summary and elapsed_seconds > 0:
        summary["tree_average_cpu_cores"] = round(
            summary["tree_cpu_seconds"] / elapsed_seconds, 3)

    handles = [sample["handles"] for sample in samples if "handles" in sample]
    if handles:
        summary["peak_handles"] = max(handles)
        summary["final_handles"] = handles[-1]
    for peak_key, sample_key in (("peak_tree_working_set_bytes", "working_set"),
                                 ("peak_tree_private_bytes", "private"),
                                 ("peak_tree_process_count", "tree_process_count")):
        values = [sample[sample_key] for sample in samples if sample_key in sample]
        if values:
            summary[peak_key] = max(values)
    return summary


def summarize_interval(samples, process_started_unix_seconds, interval,
                       sample_interval=POLL_SECONDS):
    """Attribute sampled process counters to one importer wall-clock interval.

    Boundaries are nearest-sample, so each carries up to one sampling interval of
    error. The returned `sampling_confidence` says whether the window was long
    enough for the attribution to mean anything, rather than leaving the reader to
    infer it from the numbers.
    """
    if not samples or not isinstance(interval, list) or len(interval) != 2:
        return None
    start_elapsed = interval[0] - process_started_unix_seconds
    end_elapsed = interval[1] - process_started_unix_seconds
    first = min(samples, key=lambda sample: abs(sample["elapsed_seconds"] - start_elapsed))
    last = min(samples, key=lambda sample: abs(sample["elapsed_seconds"] - end_elapsed))
    elapsed = max(0.0, last["elapsed_seconds"] - first["elapsed_seconds"])
    summary = {
        "requested_interval_seconds": round(max(0.0, interval[1] - interval[0]), 3),
        "sampled_interval_seconds": round(elapsed, 3),
    }
    duration_error = abs(elapsed - summary["requested_interval_seconds"])
    summary["duration_error_seconds"] = round(duration_error, 3)
    if elapsed == 0.0 and summary["requested_interval_seconds"] > 0.0:
        summary["sampling_confidence"] = "insufficient"
    elif (summary["requested_interval_seconds"] < sample_interval or
          duration_error >= sample_interval):
        summary["sampling_confidence"] = "low"
    else:
        summary["sampling_confidence"] = "nominal"
    cpu_keys = ("kernel_cpu_seconds", "user_cpu_seconds")
    if all(key in first and key in last for key in cpu_keys):
        cpu_seconds = max(0.0, sum(last[key] - first[key] for key in cpu_keys))
        summary["cpu_seconds"] = round(cpu_seconds, 3)
        summary["average_cpu_cores"] = round(cpu_seconds / elapsed, 3) if elapsed else None
    for key in ("read_bytes", "write_bytes", "other_bytes", "read_operations",
                "write_operations", "other_operations", "page_faults"):
        if key in first and key in last:
            summary[key] = max(0, last[key] - first[key])
    if "handles" in first and "handles" in last:
        summary["handles_start"] = first["handles"]
        summary["handles_end"] = last["handles"]
    # Tree counters are cumulative, so an INTERVAL is their delta -- the opposite of
    # the whole-run case, where the total is the final reading. Without these a
    # tree-enabled phase report would silently omit the child work the tree
    # accounting exists to capture, which is most of it for the cook.
    for key in ("tree_cpu_seconds", "tree_read_bytes", "tree_write_bytes",
                "tree_other_bytes", "tree_read_operations", "tree_write_operations",
                "tree_other_operations", "tree_page_faults", "tree_processes_seen"):
        if key in first and key in last:
            summary[key] = max(0, last[key] - first[key])
    if "tree_cpu_seconds" in summary:
        summary["tree_cpu_seconds"] = round(summary["tree_cpu_seconds"], 3)
        summary["tree_average_cpu_cores"] = (
            round(summary["tree_cpu_seconds"] / elapsed, 3) if elapsed else None)
    return summary


class AggregateTelemetry:
    """Track sampled and conservative memory across independently monitored worker processes."""

    def __init__(self):
        self.started = time.monotonic()
        self.lock = threading.Lock()
        self.latest = {}
        self.samples = []
        self.peak_working_set = 0
        self.peak_private = 0
        self.peak_sampled_working_set = 0
        self.peak_sampled_private = 0
        # Samples dropped because they carried no usable memory reading. Surfaced in
        # summary() so a gap is visible rather than absorbed as zero.
        self.unmeasured_samples = 0

    def update(self, worker_index, sample):
        with self.lock:
            if sample is None:
                self.latest.pop(worker_index, None)
            elif "working_set" not in sample or "private" not in sample:
                # A sample that could not measure memory (a tree whose member
                # enumeration failed) must not be folded in as zero -- .get(..., 0)
                # would quietly drag the aggregate down and understate a peak that
                # this class exists to bound. Drop it and record that a gap exists.
                self.unmeasured_samples += 1
                return
            else:
                self.latest[worker_index] = sample
            sampled_working_set = sum(
                item.get("working_set", 0) for item in self.latest.values())
            sampled_private = sum(item.get("private", 0) for item in self.latest.values())
            # Per-process OS peaks can occur at different instants, so these sums are
            # conservative rather than synchronized. They cannot miss a between-poll spike.
            working_set = sum(
                item.get("peak_working_set", item.get("working_set", 0))
                for item in self.latest.values())
            private = sum(
                max(item.get("private", 0), item.get("peak_pagefile", 0))
                for item in self.latest.values())
            self.peak_working_set = max(self.peak_working_set, working_set)
            self.peak_private = max(self.peak_private, private)
            self.peak_sampled_working_set = max(
                self.peak_sampled_working_set, sampled_working_set)
            self.peak_sampled_private = max(self.peak_sampled_private, sampled_private)
            self.samples.append({
                "elapsed_seconds": round(time.monotonic() - self.started, 3),
                "active_workers": len(self.latest),
                "working_set_bytes": working_set,
                "private_bytes": private,
                "sampled_working_set_bytes": sampled_working_set,
                "sampled_private_bytes": sampled_private,
            })

    def summary(self):
        with self.lock:
            return {
                "peak_working_set_bytes": self.peak_working_set,
                "peak_private_bytes": self.peak_private,
                "peak_sampled_working_set_bytes": self.peak_sampled_working_set,
                "peak_sampled_private_bytes": self.peak_sampled_private,
                "sample_count": len(self.samples),
                "unmeasured_sample_count": self.unmeasured_samples,
                "samples": list(self.samples),
            }


class TelemetryUnavailable(RuntimeError):
    """The tree launcher could not START the child.

    Raised only before any child process exists (a job-object or CreateProcessW
    failure), so a caller may safely fall back to a plain runner without risking a
    double launch of a command that already ran.
    """


def _capture_reader(job, on_output):
    """Drain the capture pipe to EOF, no matter what the callback does.

    The callback tees output and can raise -- a BrokenPipeError writing to our own
    stdout, an encoding error, anything. If the reader thread then died, the child
    would fill the finite pipe and wedge, and the sampling loop would wait forever.
    So on ANY callback failure we fall back to draining and discarding: a wedged
    cook is far worse than a lost output tail. With no callback we drain from the
    start (capture_output was requested only to measure, not to read).
    """
    try:
        if on_output is not None:
            on_output(job)
        else:
            for _line in job.stdout:
                pass
    except BaseException:
        try:
            for _line in job.stdout:
                pass
        except BaseException:
            pass


# A suggested grace for `run_monitored(tree_idle_grace_seconds=...)`. It is OPT-IN
# (the default is None = wait for every member, the original behavior) because idle
# completion is only safe for a launch whose root exiting means the work is done --
# a plain editor commandlet, whose leftover ~40 dotnet/conhost helpers idle until a
# ~15-minute self-timeout. It is NOT safe to default it on for the cook: after UAT's
# root exits, the cook editor + UnrealPak may keep working through I/O or DDC waits
# that can look idle, and a false completion would close() the job and KILL a live
# cook. So callers enable it per-phase (see make_content_pack) and the cook opts out.
TREE_IDLE_GRACE_SECONDS = 60.0
# Thresholds for "activity" over the idle window. CPU is cumulative seconds; ~40
# idle helpers accrue < 0.1s over a minute (measured), while even a lightly-working
# tree clears 0.5s easily. I/O is read+write+other bytes; idle helpers do essentially
# none, a working cook does megabytes.
_TREE_IDLE_CPU_EPSILON = 0.5
_TREE_IDLE_IO_EPSILON = 4 * 1024 * 1024


def _tree_activity_signature(sample):
    """(cumulative cpu seconds, io bytes, processes-ever-seen) for a tree sample --
    all monotonic, so a jump in any of them is real activity."""
    return (sample.get("tree_cpu_seconds", 0.0),
            sample.get("tree_read_bytes", 0) + sample.get("tree_write_bytes", 0)
            + sample.get("tree_other_bytes", 0),
            sample.get("tree_processes_seen", 0))


def _tree_idle_update(fresh, last_sig, last_mono, now):
    """Fold one fresh sample into the idle-completion timer.

    Returns (last_sig, last_mono, idle_basis). `idle_basis` is True only when the
    tree was OBSERVED idle this poll -- valid accounting AND no activity since the
    last active point -- so the caller may only complete after a CONTIGUOUS grace
    window of such polls. An invalid/absent sample is NOT idleness: an unobserved
    interval could hide real work, so it RE-ARMS the timer (last_mono = now) and
    denies completion, forcing the grace to re-accrue over observed-idle samples.
    """
    if not fresh or not fresh.get("tree_accounting_observed"):
        return last_sig, now, False
    sig = _tree_activity_signature(fresh)
    if (last_sig is None
            or sig[0] > last_sig[0] + _TREE_IDLE_CPU_EPSILON
            or sig[1] > last_sig[1] + _TREE_IDLE_IO_EPSILON
            or sig[2] > last_sig[2]):
        return sig, now, False          # activity: reset the timer
    return last_sig, last_mono, True     # observed idle: timer keeps running


def run_monitored(command, env=None, poll_seconds=POLL_SECONDS, sample_callback=None,
                  cwd=None, tree=False, capture_output=False, on_output=None,
                  tree_idle_grace_seconds=None):
    """Run one inherited-console child and collect process telemetry until it exits.

    `tree=True` additionally accounts for descendants -- required for anything that
    launches real work through a wrapper (UAT, RunUAT.bat, datpipe via dotnet),
    where the direct child is not where the time goes. Completion for a tree is the
    job emptying; if `tree_idle_grace_seconds` is set, ALSO the root having exited
    and the tree then doing no CPU, no I/O, and spawning no process for that long
    (an orphaned idle helper pool). Opt-in and unsafe for the cook -- see
    TREE_IDLE_GRACE_SECONDS.
    """
    if tree and poll_seconds <= 0:
        # Otherwise every wait returns instantly and the loop becomes a tight spin
        # that floods the sample series -- the same failure the post-root-exit path
        # had, arriving through the argument instead.
        #
        # Only enforced for tree runs. The single-process path has always accepted 0
        # (Popen.wait(timeout=0) raises immediately and at least yields), and the
        # cohort tests use it to drive a mocked loop; tightening it there would break
        # a working contract for no benefit this change is responsible for.
        raise ValueError(f"poll_seconds must be positive for tree runs, "
                         f"got {poll_seconds!r}")
    if tree and not _IS_WINDOWS:
        # Say so rather than failing obscurely inside ctypes.WinDLL. Every other entry
        # point here degrades quietly on other platforms; this one genuinely cannot.
        raise NotImplementedError(
            "tree=True needs Windows job objects; this platform has none")
    started_unix_seconds = time.time()
    started = time.monotonic()
    # tree=True launches through JobTree (CreateProcessW + PROC_THREAD_ATTRIBUTE_JOB_LIST)
    # rather than Popen, because a job cannot be attached to a Popen child without a
    # race -- that is the whole reason this path exists. tree=False keeps Popen, which
    # is what the cohort launcher's per-worker sampling uses.
    if tree:
        try:
            job = JobTree(command, env=env, cwd=cwd, capture_output=capture_output)
        except OSError as exc:
            # No child launched, so it is safe for the caller to retry with a plain
            # runner. A distinct type is what lets it tell this apart from a
            # monitoring failure AFTER the child started (which must NOT be retried).
            raise TelemetryUnavailable(f"tree launcher failed: {exc}") from exc
    else:
        job = None
    reader = None
    reader_started = False
    process = None
    peaks = {"working_set": 0, "peak_working_set": 0, "private": 0, "peak_pagefile": 0}
    samples = []
    sampled = False
    missing_samples = 0  # scheduled polls that returned no reading (telemetry gaps)
    # Idle-completion tracking (tree runs): the last moment the tree showed activity,
    # and the cumulative (cpu, io_bytes, processes_seen) signature at that moment.
    idle_terminated = False
    last_activity_mono = started
    last_activity_sig = None

    def capture_sample():
        nonlocal sampled, missing_samples
        sample = job.sample() if tree else sample_process_memory(process)
        if not sample:
            # A scheduled poll that returned NO reading is a telemetry GAP, not a no-op: leaving it
            # silent let a memory-gated caller treat an incompletely-observed run as complete. Count
            # it AND notify the callback with a memory-less sentinel dict -- NOT None. None is the
            # aggregate's "worker gone" signal (it removes the worker from the simultaneous sum and
            # would UNDERCOUNT the peak); a dict lacking working_set/private hits AggregateTelemetry's
            # unmeasured path instead, which increments unmeasured_samples and leaves the worker in.
            missing_samples += 1
            if sample_callback:
                sample_callback({"unmeasured": True})
            return
        sampled = True
        samples.append({"elapsed_seconds": round(time.monotonic() - started, 3), **sample})
        if sample_callback:
            sample_callback(sample)
        for key in peaks:
            if key in sample:
                peaks[key] = max(peaks[key], sample[key])

    try:
        # Reader startup and the tree=False Popen are INSIDE the protected region:
        # once the job exists, any failure here (a thread-resource error, a Popen
        # error) must go through the except so the launched tree is terminated
        # rather than orphaned. The reader runs on its own thread because the
        # sampling loop must keep polling on schedule and a full pipe buffer would
        # otherwise block the child (see _capture_reader).
        if job is not None and capture_output:
            reader = threading.Thread(target=_capture_reader, args=(job, on_output),
                                      daemon=True)
            reader.start()
            reader_started = True
        if not tree:
            process = subprocess.Popen(command, env=env, cwd=cwd)
        while True:
            capture_sample()
            if tree:
                # The ROOT exiting is not the tree finishing. Keep sampling until no
                # job member is left, or a launcher that returns early (UAT's exact
                # shape) would end monitoring while its work continues.
                job.wait_for_tree(poll_seconds)
                if job.tree_finished():
                    return_code = job.returncode
                    break
                # ...but, if enabled, do not wait out an ORPHANED IDLE POOL. Decide on
                # a FRESH read taken AFTER the wait (a descendant that woke during the
                # wait must be seen first). _tree_idle_update folds it in: it re-arms
                # the timer on activity OR on an invalid/absent sample, so completion
                # needs a CONTIGUOUS grace window of OBSERVED-idle polls -- an
                # unobserved gap never counts as idle, and a persistently unreadable
                # tree still ends through tree_finished's fail-closed path.
                if tree_idle_grace_seconds is not None:
                    # Sample FIRST, then timestamp: `now` must be the moment the read
                    # COMPLETED, or a slow query would re-arm at its start and let a
                    # later idle sample satisfy the grace by up to the query latency.
                    fresh = job.sample()
                    now = time.monotonic()
                    last_activity_sig, last_activity_mono, idle = _tree_idle_update(
                        fresh, last_activity_sig, last_activity_mono, now)
                    if (idle and job.poll() is not None
                            and now - last_activity_mono >= tree_idle_grace_seconds):
                        # Reap the idle pool NOW so the capture pipe reaches EOF
                        # promptly (an orphan holding the inherited write end would
                        # otherwise make the reader join wait out its full timeout).
                        job.terminate()
                        return_code = job.returncode
                        idle_terminated = True
                        break
            else:
                try:
                    return_code = process.wait(timeout=poll_seconds)
                    break
                except subprocess.TimeoutExpired:
                    pass
        # Both handles stay queryable after exit on Windows. This final read catches a
        # short peak between the last poll and exit -- and for a job, the definitive
        # cumulative totals, which include every member that has already terminated.
        capture_sample()
    except BaseException:
        # Sampling failed, or the caller interrupted (Ctrl+C), BEFORE the tree
        # finished on its own. Kill the whole job rather than orphan an 86-process
        # cook that would go on holding the DDC/sandbox and corrupt the next run --
        # and killing it also closes every write end, so the reader below reaches
        # EOF at once instead of waiting out its timeout.
        if job is not None:
            job.terminate()
        raise
    finally:
        # Drain BEFORE closing anything: on a normal exit the tree has finished, so
        # every writer has exited and the pipe is at EOF; on the exceptional path the
        # terminate above forced the same. Either way the reader returns promptly.
        # Closing the read end first (job.close does) would truncate the tail it is
        # still reading, so join is ordered first. Only join a reader that ACTUALLY
        # started -- joining an unstarted thread raises -- and close the job in a
        # nested finally so a join that raises can never skip the handle release
        # (which is also the kill-on-close guarantee).
        try:
            if reader_started:
                reader.join(timeout=30)
        finally:
            if job is not None:
                job.close()
    if sample_callback:
        sample_callback(None)
    elapsed_seconds = round(time.monotonic() - started, 3)
    result = {
        "return_code": return_code,
        "elapsed_seconds": elapsed_seconds,
        "process_started_unix_seconds": started_unix_seconds,
        "samples": samples,
        "missing_samples": missing_samples,
    }
    if tree:
        # A tree's peaks are NOT built from the per-process accumulator above:
        # summing independent per-process LIFETIME peaks reports a figure that may
        # never have existed at any instant.
        #
        # Keep these distinct quantities under distinct names so worker-sizing
        # reports cannot mistake commit charge for private bytes:
        #
        #   observed_peak_working_set_bytes -- largest SIMULTANEOUS live sum actually
        #       sampled. A real observed peak, honestly bounded by the poll rate.
        #   peak_commit_bytes -- the kernel's continuously-maintained job commit
        #       high-water. Catches a between-poll spike, but it is COMMIT, not
        #       private, and must not be read as private.
        #
        # peak_private_bytes is deliberately absent for tree runs: nothing here
        # measures the tree's simultaneous private bytes, and a plausible-looking
        # wrong number in a worker-sizing report is worse than an obviously missing one.
        observed = [s for s in samples if s.get("tree_members_enumerated")]
        result["observed_peak_working_set_bytes"] = (
            max((s.get("working_set", 0) for s in observed), default=None)
            if observed else None)
        commits = [s["tree_peak_commit_bytes"] for s in samples
                   if "tree_peak_commit_bytes" in s]
        result["peak_commit_bytes"] = max(commits) if commits else None
        # The legacy keys stay PRESENT and explicitly None. Omitting them entirely
        # keeps the schema unstable and still lets a caller's
        # result.get("peak_private_bytes", 0) turn "unavailable" into zero; an
        # explicit None makes that same caller get None and fail on arithmetic
        # instead of quietly computing with a fabricated number.
        result["peak_working_set_bytes"] = None
        result["peak_private_bytes"] = None
        # True when the run ended because the tree went idle after the root exited
        # (an orphaned helper pool was reaped by close()) rather than the job
        # emptying on its own -- so a reader knows the elapsed reflects work + grace,
        # not a wait for every last process.
        result["observed_tree_idle_terminated"] = idle_terminated
        # Say plainly when member enumeration never succeeded, rather than letting a
        # None be read as "nothing used any memory".
        # THREE different statuses, because they fail differently and only one of
        # them invalidates the run:
        #
        #   tree_memory_observed  -- at least one member walk succeeded, so the
        #       observed peaks mean something.
        #   tree_memory_complete  -- EVERY walk succeeded. When false, the observed
        #       peaks are LOWER BOUNDS: an interval went unmeasured. Reporting only
        #       "observed" conflated these, so a run that dropped a sample looked
        #       exactly like one that had not.
        #   tree_accounting_observed / tree_commit_observed -- the job's cumulative
        #       counters and commit high-water were readable on the FINAL sample,
        #       which is where the authoritative totals come from.
        #
        # A dropped memory sample does NOT fail the run: members exiting mid-walk is
        # ordinary near the end of a phase, and the cumulative CPU/IO/commit totals
        # come from the job and are unaffected. A missing final accounting or commit
        # read DOES fail it -- those are the totals themselves.
        result["tree_memory_observed"] = bool(observed)
        result["tree_memory_complete"] = bool(samples) and len(observed) == len(samples)
        result["tree_memory_samples_dropped"] = len(samples) - len(observed)
        final = samples[-1] if samples else {}
        final_accounting = bool(final.get("tree_accounting_observed"))
        final_commit = bool(final.get("tree_commit_observed"))
        result["tree_accounting_observed"] = final_accounting
        result["tree_commit_observed"] = final_commit
        if not (final_accounting and final_commit) and job is not None:
            job.completion_observed = False
        if job is not None and job.completion_observed is False:
            # FAIL CLOSED. The job stopped answering, so descendants may still have
            # been running when monitoring gave up and the job was closed. Recording
            # a flag was not enough -- nothing obliged a caller to read it, and the
            # result otherwise looked like a clean success carrying the root's exit
            # code. A measurement whose completion was never observed must not read
            # as one that finished.
            result["tree_completion_observed"] = False
            result["process_return_code"] = return_code
            return_code = _EXIT_CODE_TREE_INCOMPLETE
            result["return_code"] = return_code
    else:
        result["peak_working_set_bytes"] = peaks["peak_working_set"] if sampled else None
        result["peak_private_bytes"] = (max(peaks["private"], peaks["peak_pagefile"])
                                        if sampled else None)
    result.update(summarize_samples(samples, elapsed_seconds, poll_seconds))
    if tree:
        # summarize_samples' generic peak names describe per-process arithmetic that
        # does not mean the same thing for a tree: peak_tree_working_set_bytes is the
        # max of summed LIVE working sets (already reported as
        # observed_peak_working_set_bytes) and peak_tree_private_bytes is a sampled
        # lower bound, not the tree's simultaneous private peak. Two names for one
        # number and one number under a misleading name; drop both rather than leave
        # a future caller to pick the wrong one.
        result.pop("peak_tree_working_set_bytes", None)
        observed_private = result.pop("peak_tree_private_bytes", None)
        result["observed_peak_private_bytes"] = observed_private
    return result
