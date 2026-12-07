"""Capture or restart this session's dwm.exe from an unelevated prompt when the desktop freezes (#4934).

Dumping, tracing or killing dwm.exe needs elevation, and Winlogon starts a fresh one at once after a
kill. When the freeze comes there is no display to answer a UAC prompt on. So this prepares the
elevation once: `install`, run from an elevated terminal, registers an on-demand scheduled task,
\\Mattekar\\DwmRecover. The task runs this script with the highest privileges, as you, in your
session. After that, `trigger` (or `schtasks /run /tn \\Mattekar\\DwmRecover`) starts it from any
unelevated prompt. That includes an agent session's terminal and `tools/freeze_monitor.py`'s
--capture and --recover-after.

    py tools/dwm_recover.py install                  # once, from an elevated terminal
    py tools/dwm_recover.py trigger --mode test      # proves the task can open dwm.exe; kills nothing
    py tools/dwm_recover.py trigger --mode dump      # dump dwm.exe's threads; kills nothing
    py tools/dwm_recover.py trigger --mode trace     # the dump, then 15 s of CPU stacks; kills nothing
    py tools/dwm_recover.py trigger                  # dump dwm.exe's threads, then restart it
    py tools/dwm_recover.py trigger --mode restart   # restart only
    py tools/dwm_recover.py status | uninstall

Prefer `dump` or `trace` while the cause is unknown. A restart takes the Direct3D device from every
application drawing at the time: on "dan" it ended a running Unreal editor ("GPU Crashed or D3D
Device Removed") while the AC clients carried on.

`trigger` writes the mode to ~/.mattekar/dwm-recover-request.txt (the task's only input, one of
the fixed modes) and waits for the task's lines in ~/.mattekar/logs/dwm-recover.log. The dump goes
beside that log: dwm.exe's thread stacks, what it waits on. So does the trace (dwm-trace-*.etl,
a stack for every CPU sample on the machine, recorded by Windows Performance Recorder): what a
dwm.exe that spins was running. Open it in Windows Performance Analyzer, or summarize it with xperf.

`install` copies this script and the Python runtime that ran it (interpreter, DLLs, standard
library; no site-packages) to %ProgramFiles%\\Mattekar, where only an administrator can change
them, and points the task at those copies, run with -I -S. So nothing the elevated task loads is
writable without elevation, even with a per-user Python. Re-run `install` after changing this file.

Windows only; stdlib only. The task never touches the AC client or the editor.
"""
from __future__ import annotations

import argparse
import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
from ctypes import wintypes
from pathlib import Path
from xml.sax.saxutils import escape

TASK_NAME = "\\Mattekar\\DwmRecover"
MODES = ("test", "dump", "trace", "restart", "dump-restart")
DEFAULT_MODE = "dump-restart"
STATE_DIR = Path.home() / ".mattekar"
REQUEST_PATH = STATE_DIR / "dwm-recover-request.txt"
LOG_PATH = STATE_DIR / "logs" / "dwm-recover.log"
RESTART_WAIT_S = 15.0
TRACE_S = 15.0
TRACE_WAIT_S = 90.0  # the trigger's wait for a trace run: the recording, then wpr merging it
STALE_REQUEST_S = 120.0  # the task's own time limit; a request this old was never taken

PROCESS_TERMINATE = 0x0001
PROCESS_DUP_HANDLE = 0x0040  # MiniDumpWithHandleData needs it
PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_READ = 0x0010
DUMP_ACCESS = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE


# --- the request: the task's only input -------------------------------------------------------------

class RequestPending(Exception):
    """Another trigger's request has not been taken by the task yet."""


def write_request(mode: str, run_id: str, path: Path | None = None) -> None:
    """Create the request, exclusively: a second trigger while one is pending would change the first
    one's mode under it. A request older than STALE_REQUEST_S (its task never ran) is replaced."""
    path = path or REQUEST_PATH
    if mode not in MODES:
        raise ValueError(f"unknown mode {mode!r}")
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        if time.time() - path.stat().st_mtime >= STALE_REQUEST_S:
            path.unlink()
    except FileNotFoundError:
        pass
    try:
        with open(path, "x", encoding="ascii") as out:
            out.write(f"{mode} {run_id}\n")
    except FileExistsError:
        raise RequestPending(f"another trigger's request is still pending ({path})") from None


def read_request(path: Path | None = None) -> tuple[str, str, str | None]:
    """(mode, run id, the file's text) of the request. No file (the task started by hand) is the
    default mode and no text; a file naming anything else is mode "invalid". The file stays until
    the run ends (finish_request), so a trigger during a triggered run is refused rather than
    changing its mode. A trigger during a run started by hand (no file to hold it off) is queued by
    the task's MultipleInstancesPolicy Queue, and that instance takes its own request after."""
    path = path or REQUEST_PATH
    try:
        text = path.read_text(encoding="ascii", errors="replace")
    except FileNotFoundError:
        return DEFAULT_MODE, "manual", None
    words = text.split()
    mode = words[0] if words else ""
    run_id = words[1] if len(words) > 1 and words[1].isalnum() else "?"
    return (mode if mode in MODES else "invalid"), run_id, text


def finish_request(text: str | None, path: Path | None = None) -> None:
    """Remove the request this run read, and only that one: a run started by hand (text None) or a
    file that has changed since is left alone."""
    path = path or REQUEST_PATH
    if text is None:
        return
    try:
        if path.read_text(encoding="ascii", errors="replace") == text:
            path.unlink()
    except OSError:
        pass


def task_xml(user_sid: str, python: str, script: str) -> str:
    """The task: no trigger (on demand only), as the user, interactive, highest privileges."""
    return f"""<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo>
    <Description>Mattekar #4934: dump, trace or restart this session's dwm.exe when the desktop freezes. Started on demand by tools/dwm_recover.py trigger.</Description>
  </RegistrationInfo>
  <Principals>
    <Principal id="Author">
      <UserId>{escape(user_sid)}</UserId>
      <LogonType>InteractiveToken</LogonType>
      <RunLevel>HighestAvailable</RunLevel>
    </Principal>
  </Principals>
  <Settings>
    <MultipleInstancesPolicy>Queue</MultipleInstancesPolicy>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <AllowHardTerminate>true</AllowHardTerminate>
    <StartWhenAvailable>false</StartWhenAvailable>
    <AllowStartOnDemand>true</AllowStartOnDemand>
    <Enabled>true</Enabled>
    <Hidden>false</Hidden>
    <ExecutionTimeLimit>PT2M</ExecutionTimeLimit>
    <Priority>4</Priority>
  </Settings>
  <Actions Context="Author">
    <Exec>
      <Command>{escape(python)}</Command>
      <Arguments>-I -S -B "{escape(script)}" run</Arguments>
    </Exec>
  </Actions>
</Task>
"""


# --- Win32 ------------------------------------------------------------------------------------------

class WTS_PROCESS_INFOW(ctypes.Structure):
    _fields_ = [("SessionId", wintypes.DWORD), ("ProcessId", wintypes.DWORD),
                ("pProcessName", wintypes.LPWSTR), ("pUserSid", ctypes.c_void_p)]


def _kernel32():
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel.ProcessIdToSessionId.argtypes = [wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
    return kernel


def processes() -> list[tuple[int, int, str]]:
    """(pid, session, lower-case exe name) of every process; needs no rights over them."""
    wts = ctypes.WinDLL("wtsapi32")
    wts.WTSEnumerateProcessesW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD,
                                           ctypes.POINTER(ctypes.POINTER(WTS_PROCESS_INFOW)),
                                           ctypes.POINTER(wintypes.DWORD)]
    wts.WTSFreeMemory.argtypes = [ctypes.c_void_p]
    info = ctypes.POINTER(WTS_PROCESS_INFOW)()
    count = wintypes.DWORD(0)
    if not wts.WTSEnumerateProcessesW(None, 0, 1, ctypes.byref(info), ctypes.byref(count)):
        return []
    try:
        return [(info[i].ProcessId, info[i].SessionId, (info[i].pProcessName or "").lower())
                for i in range(count.value)]
    finally:
        wts.WTSFreeMemory(info)


def this_session() -> int | None:
    session = wintypes.DWORD()
    if not _kernel32().ProcessIdToSessionId(os.getpid(), ctypes.byref(session)):
        return None
    return session.value


def session_dwm(listing: list[tuple[int, int, str]], session: int | None) -> int | None:
    """The session's dwm.exe (one runs per session)."""
    for pid, owner, name in listing:
        if name == "dwm.exe" and owner == session:
            return pid
    return None


def dump_process(pid: int, path: Path) -> str:
    """Write a minidump with thread stacks, handles and thread info; returns what happened."""
    kernel = _kernel32()
    handle = kernel.OpenProcess(DUMP_ACCESS, False, pid)
    if not handle:
        return f"could not open pid {pid} (error {ctypes.get_last_error()}; run elevated)"
    try:
        import msvcrt
        dbghelp = ctypes.WinDLL("dbghelp", use_last_error=True)
        dbghelp.MiniDumpWriteDump.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.HANDLE,
                                              wintypes.DWORD, ctypes.c_void_p, ctypes.c_void_p,
                                              ctypes.c_void_p]
        path.parent.mkdir(parents=True, exist_ok=True)
        flags = 0x4 | 0x20 | 0x100 | 0x1000  # handle data, unloaded modules, thread data, thread info
        with open(path, "wb") as out:
            ok = dbghelp.MiniDumpWriteDump(handle, pid, msvcrt.get_osfhandle(out.fileno()), flags,
                                           None, None, None)
        if not ok:
            return f"MiniDumpWriteDump failed (error {ctypes.get_last_error()})"
        return f"wrote {path} ({path.stat().st_size // 1024} KB)"
    finally:
        kernel.CloseHandle(handle)


def is_elevated() -> bool:
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except OSError:
        return False


class LUID(ctypes.Structure):
    _fields_ = [("LowPart", wintypes.DWORD), ("HighPart", wintypes.LONG)]


class TOKEN_PRIVILEGES(ctypes.Structure):
    _fields_ = [("PrivilegeCount", wintypes.DWORD), ("Luid", LUID), ("Attributes", wintypes.DWORD)]


def enable_debug_privilege() -> str:
    """Turn on SeDebugPrivilege in this process's token. dwm.exe runs as its own DWM-n account, and
    even an elevated administrator opens it only with this privilege enabled (an elevated token holds
    it disabled). Returns "enabled" or why not."""
    advapi = ctypes.WinDLL("advapi32", use_last_error=True)
    advapi.OpenProcessToken.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.POINTER(wintypes.HANDLE)]
    advapi.LookupPrivilegeValueW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, ctypes.POINTER(LUID)]
    advapi.AdjustTokenPrivileges.argtypes = [wintypes.HANDLE, wintypes.BOOL, ctypes.POINTER(TOKEN_PRIVILEGES),
                                             wintypes.DWORD, ctypes.c_void_p, ctypes.c_void_p]
    kernel = _kernel32()
    kernel.GetCurrentProcess.restype = wintypes.HANDLE
    token = wintypes.HANDLE()
    TOKEN_ADJUST_PRIVILEGES, TOKEN_QUERY, SE_PRIVILEGE_ENABLED = 0x20, 0x8, 0x2
    if not advapi.OpenProcessToken(kernel.GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
                                   ctypes.byref(token)):
        return f"OpenProcessToken failed (error {ctypes.get_last_error()})"
    try:
        privileges = TOKEN_PRIVILEGES(1, LUID(), SE_PRIVILEGE_ENABLED)
        if not advapi.LookupPrivilegeValueW(None, "SeDebugPrivilege", ctypes.byref(privileges.Luid)):
            return f"LookupPrivilegeValue failed (error {ctypes.get_last_error()})"
        if not advapi.AdjustTokenPrivileges(token, False, ctypes.byref(privileges), 0, None, None):
            return f"AdjustTokenPrivileges failed (error {ctypes.get_last_error()})"
        error = ctypes.get_last_error()
        return "enabled" if error == 0 else f"not held (error {error})"  # 1300: ERROR_NOT_ALL_ASSIGNED
    finally:
        kernel.CloseHandle(token)


def system_directory() -> Path:
    buffer = ctypes.create_unicode_buffer(260)
    ctypes.windll.kernel32.GetSystemDirectoryW(buffer, len(buffer))
    return Path(buffer.value)


# What the trace records: a stack for each CPU sample, and the process and image events that name
# them. Nothing else: wpr's own CPU and GPU profiles add every context switch and graphics-kernel
# event, which on "dan" (32 threads) made 8.4 GB in 15 s and took 90 s to write.
TRACE_PROFILE = """<?xml version="1.0" encoding="utf-8"?>
<WindowsPerformanceRecorder Version="1.0">
  <Profiles>
    <SystemCollector Id="MattekarKernel" Name="NT Kernel Logger">
      <BufferSize Value="1024"/>
      <Buffers Value="256"/>
    </SystemCollector>
    <SystemProvider Id="MattekarSampledCpu">
      <Keywords>
        <Keyword Value="ProcessThread"/>
        <Keyword Value="Loader"/>
        <Keyword Value="SampledProfile"/>
      </Keywords>
      <Stacks>
        <Stack Value="SampledProfile"/>
      </Stacks>
    </SystemProvider>
    <Profile Id="DwmCpu.Verbose.File" Name="DwmCpu" Description="Sampled CPU stacks only"
             LoggingMode="File" DetailLevel="Verbose">
      <Collectors>
        <SystemCollectorId Value="MattekarKernel">
          <SystemProviderId Value="MattekarSampledCpu"/>
        </SystemCollectorId>
      </Collectors>
    </Profile>
  </Profiles>
</WindowsPerformanceRecorder>
"""


def record_trace(path: Path, seconds: float = TRACE_S, run=subprocess.run, sleep=time.sleep,
                 profile: Path | None = None) -> str:
    """Record `seconds` of sampled CPU stacks (TRACE_PROFILE) with Windows Performance Recorder to
    path; returns what happened. wpr.exe is the system's own copy, found through GetSystemDirectory
    rather than the environment, which an unelevated process could have set for this elevated one.
    The profile is written beside this script: for the installed task that is the admin-only
    directory, so nothing unelevated can change what wpr is told to record. A recording somebody
    else started is left alone: wpr refuses a second start, and this then stops nothing."""
    wpr = system_directory() / "wpr.exe"
    profile = profile or Path(__file__).resolve().with_name("dwm-trace.wprp")
    try:
        profile.write_text(TRACE_PROFILE, encoding="utf-8")
    except OSError as error:
        return f"could not write the recording profile {profile}: {error}"
    started = run([str(wpr), "-start", f"{profile}!DwmCpu", "-filemode"], capture_output=True, text=True)
    if started.returncode != 0:
        return f"wpr -start failed ({started.returncode}): {(started.stderr or started.stdout).strip()[:200]}"
    sleep(seconds)
    path.parent.mkdir(parents=True, exist_ok=True)
    stopped = run([str(wpr), "-stop", str(path)], capture_output=True, text=True)
    if stopped.returncode != 0:
        run([str(wpr), "-cancel"], capture_output=True, text=True)
        return f"wpr -stop failed ({stopped.returncode}): {(stopped.stderr or stopped.stdout).strip()[:200]}"
    return f"wrote {path} ({path.stat().st_size // (1024 * 1024)} MB, {seconds:.0f} s)"


# --- run: what the task does (elevated) -------------------------------------------------------------

def log(line: str) -> None:
    LOG_PATH.parent.mkdir(parents=True, exist_ok=True)
    with open(LOG_PATH, "a", encoding="ascii", errors="replace") as out:
        out.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} {line}\n")


def run() -> int:
    mode, run_id, text = read_request()
    try:
        return run_mode(mode, run_id)
    finally:
        finish_request(text)


def run_mode(mode: str, run_id: str) -> int:
    tag = f"[{run_id}]"
    if mode == "invalid":
        log(f"{tag} refused: the request names no known mode ({', '.join(MODES)}). Stopped")
        return 2
    session = this_session()
    dwm = session_dwm(processes(), session)
    log(f"{tag} {mode}: session {session}, dwm.exe pid {dwm}, elevated {is_elevated()}, "
        f"SeDebugPrivilege {enable_debug_privilege()}")
    if dwm is None:
        log(f"{tag} no dwm.exe in this session. Stopped")
        return 3
    kernel = _kernel32()
    if mode == "test":
        answers = {}
        for name, access in (("terminate", PROCESS_TERMINATE), ("dump", DUMP_ACCESS)):
            handle = kernel.OpenProcess(access, False, dwm)
            answers[name] = "ok" if handle else f"error {ctypes.get_last_error()}"
            if handle:
                kernel.CloseHandle(handle)
        verdict = ("a restart would work. Done" if answers["terminate"] == "ok"
                   else "a restart would fail. Stopped")
        log(f"{tag} test: opening dwm.exe to terminate: {answers['terminate']}, to dump: {answers['dump']}; {verdict}")
        return 0 if answers["terminate"] == "ok" else 4
    captured = []  # what each capture said; "wrote ..." is the only success
    if mode in ("dump", "trace", "dump-restart"):
        target = LOG_PATH.parent / time.strftime(f"dwm-{dwm}-%Y%m%d-%H%M%S.dmp")
        captured.append(dump_process(dwm, target))
        log(f"{tag} dump: {captured[-1]}")
    if mode == "trace":
        target = LOG_PATH.parent / time.strftime(f"dwm-trace-{dwm}-%Y%m%d-%H%M%S.etl")
        captured.append(record_trace(target))
        log(f"{tag} trace: {captured[-1]}")
    if mode in ("dump", "trace"):
        # The capture is all these modes are for, so one that wrote nothing is a failure. A
        # dump-restart goes on to the restart either way: there the dump is a bonus.
        if all(said.startswith("wrote ") for said in captured):
            log(f"{tag} dwm.exe pid {dwm} left running. Done")
            return 0
        log(f"{tag} a capture failed; dwm.exe pid {dwm} left running. Stopped")
        return 6
    handle = kernel.OpenProcess(PROCESS_TERMINATE, False, dwm)
    if not handle:
        log(f"{tag} could not open dwm.exe to end it (error {ctypes.get_last_error()}). Stopped")
        return 4
    try:
        if not kernel.TerminateProcess(handle, 1):
            log(f"{tag} TerminateProcess refused (error {ctypes.get_last_error()}). Stopped")
            return 4
    finally:
        kernel.CloseHandle(handle)
    log(f"{tag} ended dwm.exe pid {dwm}; waiting for Winlogon to start a new one")
    deadline = time.monotonic() + RESTART_WAIT_S
    while time.monotonic() < deadline:
        time.sleep(0.25)
        fresh = session_dwm(processes(), session)
        if fresh is not None and fresh != dwm:
            log(f"{tag} new dwm.exe pid {fresh}. Done")
            return 0
    log(f"{tag} no new dwm.exe within {RESTART_WAIT_S:.0f} s (the old one may still be exiting). Stopped")
    return 5


# --- the unelevated side ----------------------------------------------------------------------------

def schtasks(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["schtasks", *args], capture_output=True, text=True)


def trigger(mode: str = DEFAULT_MODE, wait_s: float | None = None, echo=print) -> int:
    """Start the task with this mode and print its log lines until it says Done (or wait_s; by
    default 40 s, and long enough for the recording when the mode is trace)."""
    if wait_s is None:
        wait_s = TRACE_WAIT_S if mode == "trace" else 40.0
    run_id = uuid.uuid4().hex[:8]
    try:
        write_request(mode, run_id)
    except RequestPending as pending:
        echo(f"not started: {pending}; try again once that run has logged its last line")
        return 1
    started = schtasks("/run", "/tn", TASK_NAME)
    if started.returncode != 0:
        REQUEST_PATH.unlink(missing_ok=True)  # ours: the exclusive create just made it
        echo(f"could not start {TASK_NAME}: {(started.stderr or started.stdout).strip()} "
             "(run `py tools/dwm_recover.py install` from an elevated terminal first)")
        return 1
    echo(f"started {TASK_NAME} ({mode}, run {run_id}); its lines from {LOG_PATH}:")
    tag = f"[{run_id}]"
    seen = 0
    deadline = time.monotonic() + wait_s
    while time.monotonic() < deadline:
        time.sleep(0.5)
        try:
            lines = [line for line in LOG_PATH.read_text(encoding="ascii", errors="replace").splitlines()
                     if tag in line]
        except FileNotFoundError:
            continue
        for line in lines[seen:]:
            echo(f"  {line}")
        seen = len(lines)
        if lines and lines[-1].endswith((" Done", ". Stopped")):
            return 0 if lines[-1].endswith(" Done") else 1
    echo(f"  no final line within {wait_s:.0f} s")
    return 1


def install_dir() -> Path:
    return Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Mattekar"


# Top-level Lib directories the script never imports. site-packages above all: it is the one place
# third-party code would come from.
SKIPPED_LIB = {"site-packages", "test", "idlelib", "tkinter", "turtledemo", "ensurepip", "venv",
               "sitecustomize.py", "usercustomize.py"}


def copy_runtime(source: Path, target: Path) -> Path:
    """Copy the interpreter, its DLLs and its standard library (no site-packages) from source, an
    installed Python's base prefix, to target, replacing any earlier copy. The elevated task runs
    the copy, so nothing it loads is writable without elevation: target sits under Program Files,
    -I keeps the environment, user site-packages and the script's directory out of sys.path, and -S
    skips the site module (no .pth files, no sitecustomize, which -I alone would still import).
    Returns the interpreter to run: pythonw.exe (no console window) when the install has one."""
    if target.exists():
        shutil.rmtree(target)
    target.mkdir(parents=True)
    for item in source.iterdir():
        if item.is_file() and item.suffix.lower() in (".exe", ".dll"):
            shutil.copy2(item, target / item.name)
    if (source / "DLLs").is_dir():
        shutil.copytree(source / "DLLs", target / "DLLs", ignore=shutil.ignore_patterns("__pycache__"))
    def skip(directory: str, names: list[str]) -> set[str]:
        top = Path(directory) == source / "Lib"
        return {name for name in names if name == "__pycache__" or (top and name in SKIPPED_LIB)}
    shutil.copytree(source / "Lib", target / "Lib", ignore=skip)
    windowless = target / "pythonw.exe"
    return windowless if windowless.exists() else target / "python.exe"


def install() -> int:
    if not is_elevated():
        print("install needs an elevated terminal (it registers a task that runs with the highest privileges)")
        return 1
    who = subprocess.run(["whoami", "/user", "/fo", "csv", "/nh"], capture_output=True, text=True)
    if who.returncode != 0 or "," not in who.stdout:
        print(f"could not read your user SID: {who.stderr.strip()}")
        return 1
    sid = who.stdout.strip().split(",")[-1].strip('"')
    target_dir = install_dir()
    target_dir.mkdir(parents=True, exist_ok=True)
    script = target_dir / "dwm_recover.py"
    shutil.copyfile(Path(__file__).resolve(), script)
    print(f"copying the Python runtime from {sys.base_prefix} ...")
    python = copy_runtime(Path(sys.base_prefix), target_dir / "python")
    with tempfile.TemporaryDirectory() as scratch:
        xml_path = Path(scratch) / "task.xml"
        xml_path.write_text(task_xml(sid, str(python), str(script)), encoding="utf-16")
        created = schtasks("/create", "/tn", TASK_NAME, "/xml", str(xml_path), "/f")
    if created.returncode != 0:
        print(f"schtasks /create failed: {(created.stderr or created.stdout).strip()}")
        return 1
    print(f"registered {TASK_NAME}: {python} -I -S -B \"{script}\" run, as {sid}, highest privileges, on demand")
    print("check it from an unelevated prompt: py tools/dwm_recover.py trigger --mode test")
    return 0


def uninstall() -> int:
    if not is_elevated():
        print("uninstall needs an elevated terminal")
        return 1
    deleted = schtasks("/delete", "/tn", TASK_NAME, "/f")
    print((deleted.stdout or deleted.stderr).strip())
    (install_dir() / "dwm_recover.py").unlink(missing_ok=True)
    (install_dir() / "dwm-trace.wprp").unlink(missing_ok=True)  # what a trace run wrote beside it
    shutil.rmtree(install_dir() / "python", ignore_errors=True)
    return 0 if deleted.returncode == 0 else 1


def status() -> int:
    query = schtasks("/query", "/tn", TASK_NAME, "/v", "/fo", "list")
    if query.returncode != 0:
        print(f"{TASK_NAME} is not installed ({(query.stderr or query.stdout).strip()})")
        return 1
    keep = ("TaskName", "Status", "Last Run Time", "Last Result", "Task To Run", "Run As User")
    for line in query.stdout.splitlines():
        if line.split(":", 1)[0].strip() in keep:
            print(line)
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("install", help="register the task (elevated terminal, once)")
    sub.add_parser("uninstall", help="remove the task (elevated terminal)")
    sub.add_parser("status", help="show the task")
    start = sub.add_parser("trigger", help="start the task from an unelevated prompt")
    start.add_argument("--mode", choices=MODES, default=DEFAULT_MODE)
    start.add_argument("--wait", type=float, default=None,
                       help="seconds to wait for the task's lines (default 40; 90 for trace)")
    sub.add_parser("run", help="what the task runs (elevated); reads the request file")
    args = ap.parse_args(argv)
    if os.name != "nt":
        print("dwm_recover runs on Windows only", file=sys.stderr)
        return 2
    if args.command == "trigger":
        return trigger(args.mode, args.wait)
    return {"install": install, "uninstall": uninstall, "status": status, "run": run}[args.command]()


if __name__ == "__main__":
    sys.exit(main())
