"""Windows job context and out-of-job client launch transport."""
import base64
import ctypes
import json
import multiprocessing.connection
import os
import subprocess
import sys
import time
import uuid
from ctypes import wintypes

from stack_process import ROOT, DECAL_LAUNCH_BROKER, CERT_TOKEN_ENV, _kernel32


def _is_process_in_job():
    """Whether this launcher is constrained by a Windows job object.

    Recent Codex desktop hosts place MCP servers in a non-breakaway job. Decal's
    early DAT-path initialization corrupts its cached base path when acclient is
    created inside that launch context. The same injector succeeds when Windows
    Process Management creates the launcher outside the job.
    """
    in_job = wintypes.BOOL()
    if not _kernel32.IsProcessInJob(
            _kernel32.GetCurrentProcess(), None, ctypes.byref(in_job)):
        raise ctypes.WinError(ctypes.get_last_error())
    return bool(in_job.value)


class _JOBOBJECT_BASIC_LIMIT_INFORMATION(ctypes.Structure):
    _fields_ = [
        ("PerProcessUserTimeLimit", ctypes.c_int64),
        ("PerJobUserTimeLimit", ctypes.c_int64),
        ("LimitFlags", wintypes.DWORD),
        ("MinimumWorkingSetSize", ctypes.c_size_t),
        ("MaximumWorkingSetSize", ctypes.c_size_t),
        ("ActiveProcessLimit", wintypes.DWORD),
        ("Affinity", ctypes.c_size_t),
        ("PriorityClass", wintypes.DWORD),
        ("SchedulingClass", wintypes.DWORD),
    ]


JOB_OBJECT_LIMIT_BREAKAWAY_OK = 0x00000800
JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK = 0x00001000
CREATE_BREAKAWAY_FROM_JOB = 0x01000000
CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)


def _decal_job_launch_mode():
    """Return direct, silent, breakaway, or broker for a Decal ac_login process."""
    if not _is_process_in_job():
        return "direct"
    limits = _JOBOBJECT_BASIC_LIMIT_INFORMATION()
    returned = wintypes.DWORD()
    if not _kernel32.QueryInformationJobObject(
            None, 2, ctypes.byref(limits), ctypes.sizeof(limits),
            ctypes.byref(returned)):
        raise ctypes.WinError(ctypes.get_last_error())
    if limits.LimitFlags & JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK:
        return "silent"
    if limits.LimitFlags & JOB_OBJECT_LIMIT_BREAKAWAY_OK:
        return "breakaway"
    return "broker"


def _is_pid_in_job(pid):
    """Whether pid is in any job, failing closed when it cannot be queried."""
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    handle = _kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        in_job = wintypes.BOOL()
        if not _kernel32.IsProcessInJob(handle, None, ctypes.byref(in_job)):
            raise ctypes.WinError(ctypes.get_last_error())
        return bool(in_job.value)
    finally:
        _kernel32.CloseHandle(handle)


def _probe_job_escape(creationflags):
    """Prove these creation flags produce a child outside every nested job.

    QueryInformationJobObject only describes the immediate job. A short-lived
    probe catches the nested-job case before ac_login can create acclient. Any
    create/query failure returns False so the caller uses the WMI broker.
    """
    try:
        probe = subprocess.Popen(
            [sys.executable, "-c", "import time; time.sleep(30)"],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, creationflags=creationflags)
    except OSError:
        return False
    try:
        try:
            return not _is_pid_in_job(probe.pid)
        except OSError:
            return False
    finally:
        try:
            if probe.poll() is None:
                probe.terminate()
            probe.wait(timeout=5)
        except OSError:
            pass
        except subprocess.TimeoutExpired:
            try:
                probe.kill()
                probe.wait(timeout=5)
            except (OSError, subprocess.TimeoutExpired):
                pass


def _broker_env_overrides(env):
    """Keep the broker request narrow: AC launch inputs, not the server's environment.

    In particular, do not forward unrelated API keys or CLI authentication. The
    password is included because ac_login requires it, but it travels only through
    the mutually pid-verified local pipe -- never the WMI command line or a file.
    """
    if not env:
        return {}
    result = {}
    for key, value in env.items():
        upper = key.upper()
        safe_base = {
            "APPDATA", "COMSPEC", "LOCALAPPDATA", "PATH", "PATHEXT",
            "PROGRAMDATA", "PROGRAMFILES", "PROGRAMFILES(X86)",
            "SYSTEMDRIVE", "SYSTEMROOT", "TEMP", "TMP", "USERPROFILE", "WINDIR",
        }
        if (upper == "AC" or upper.startswith("AC_") or
                upper.startswith("MATTEKAR_") or upper in safe_base):
            result[key] = value
    return result


def _start_process_via_wmi(command_line):
    """Create one process through Win32_Process so it is outside our parent job.

    The broker command line contains only executable paths, a random pipe name, and
    the expected parent pid. Encode it into the PowerShell program so Windows quoting
    cannot reinterpret any path characters.
    """
    command_b64 = base64.b64encode(command_line.encode("utf-16le")).decode("ascii")
    script = (
        "$ErrorActionPreference='Stop';"
        "$line=[Text.Encoding]::Unicode.GetString("
        f"[Convert]::FromBase64String('{command_b64}'));"
        "$startup=([wmiclass]'Win32_ProcessStartup').CreateInstance();"
        "$startup.ShowWindow=0;"
        "$result=([wmiclass]'Win32_Process').Create($line,$null,$startup);"
        "if ($null -eq $result) { throw 'Win32_Process.Create returned no result' };"
        "if ($result.ReturnValue -ne 0) { throw ('Win32_Process.Create failed: ' + "
        "$result.ReturnValue) };"
        "[Console]::Out.Write([string]$result.ProcessId)"
    )
    encoded = base64.b64encode(script.encode("utf-16le")).decode("ascii")
    system_root = os.environ.get("SystemRoot", r"C:\Windows")
    powershell = os.path.join(
        system_root, "System32", "WindowsPowerShell", "v1.0", "powershell.exe")
    try:
        result = subprocess.run(
            [powershell, "-NoLogo", "-NoProfile", "-NonInteractive",
             "-EncodedCommand", encoded],
            stdin=subprocess.DEVNULL, capture_output=True, text=True,
            errors="replace", timeout=20,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        return False, f"could not start the out-of-job Decal broker: {exc}"
    if result.returncode != 0:
        detail = ((result.stdout or "") + (result.stderr or "")).strip()
        return False, "could not start the out-of-job Decal broker" + (
            f": {detail[-1000:]}" if detail else "")
    try:
        return True, int((result.stdout or "").strip())
    except ValueError:
        return False, "Win32_Process.Create returned an invalid process id"


def _broker_python_executable():
    """Use the windowless interpreter for the WMI-created one-shot broker."""
    directory, name = os.path.split(sys.executable)
    if name.lower() == "python.exe":
        candidate = os.path.join(directory, "pythonw.exe")
        if os.path.isfile(candidate):
            return candidate
    return sys.executable


def _run_outside_job(cmd, timeout, cwd=ROOT, env=None, output_limit=2000):
    """Run ac_login through a one-shot process outside the Codex Windows job.

    A randomly named pipe carries JSON only. Both endpoints verify the other process
    id using the kernel's named-pipe peer query before any credentials cross. The WMI
    command line contains no secret, and no request or response is written to disk.
    Failure to create/connect the broker is fail-closed: acclient is not launched in
    the known-bad job as a fallback.
    """
    pipe_name = rf"\\.\pipe\Mattekar.DecalLaunch.{uuid.uuid4().hex}"
    broker_cmd = subprocess.list2cmdline([
        _broker_python_executable(), DECAL_LAUNCH_BROKER,
        "--pipe", pipe_name,
        "--parent-pid", str(os.getpid()),
    ])
    started, broker_pid = _start_process_via_wmi(broker_cmd)
    if not started:
        return None, broker_pid

    connection = None
    last_error = None
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        try:
            connection = multiprocessing.connection.Client(
                pipe_name, family="AF_PIPE", authkey=None)
            break
        except OSError as exc:
            last_error = exc
            time.sleep(0.05)
    if connection is None:
        return None, ("out-of-job Decal broker did not create its pipe within "
                      f"15 seconds: {last_error}")

    try:
        server_pid = wintypes.ULONG()
        if not _kernel32.GetNamedPipeServerProcessId(
                connection.fileno(), ctypes.byref(server_pid)):
            return None, ("cannot verify the out-of-job Decal broker process: "
                          f"{ctypes.WinError(ctypes.get_last_error())}")
        if server_pid.value != broker_pid:
            return None, ("out-of-job Decal broker peer mismatch: expected pid "
                          f"{broker_pid}, got {server_pid.value}")
        request = {
            "cmd": list(cmd),
            "cwd": cwd,
            "env": _broker_env_overrides(env),
            "unset": [] if env and CERT_TOKEN_ENV in env else [CERT_TOKEN_ENV],
            "timeout": timeout,
            "output_limit": output_limit,
        }
        connection.send_bytes(json.dumps(request).encode("utf-8"))
        if not connection.poll(timeout + 15):
            return None, f"out-of-job Decal broker timed out after {timeout:g}s"
        response = json.loads(connection.recv_bytes(1024 * 1024).decode("utf-8"))
    except (OSError, EOFError, UnicodeError, json.JSONDecodeError) as exc:
        return None, f"out-of-job Decal broker communication failed: {exc}"
    finally:
        connection.close()

    if not isinstance(response, dict) or "returncode" not in response:
        return None, "out-of-job Decal broker returned an invalid response"
    return response["returncode"], str(response.get("output", ""))[-output_limit:]


