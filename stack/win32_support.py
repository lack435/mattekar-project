"""Windows shared-memory section plumbing for the AC bridge MCP server.

ctypes handles (kernel32/ntdll), the process-liveness probe, and ceiling-free
section discovery by object-namespace enumeration. Split out of
ac_mcp_server.py; no behavior change.
"""
import ctypes
import mmap
import re
import struct
import sys
from ctypes import wintypes

from protocol_layout import *


# A reader must NEVER *create* the section. mmap(-1, tagname=...) creates it if
# absent, and access=ACCESS_READ creates it PAGE_READONLY -- so if any reader runs
# before the bridge is injected, the writer's later CreateFileMapping returns that
# existing read-only object and its MapViewOfFile(FILE_MAP_ALL_ACCESS) is denied,
# silently starving the bridge. We probe with OpenFileMapping first and only mmap
# when the section already exists (created read-write by the bridge).
_kernel32 = None
if sys.platform == "win32":
    _kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel32.OpenFileMappingW.restype = wintypes.HANDLE
    _kernel32.OpenFileMappingW.argtypes = (
        wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    _kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    _kernel32.OpenMutexW.restype = wintypes.HANDLE
    _kernel32.OpenMutexW.argtypes = (
        wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    _kernel32.WaitForSingleObject.restype = wintypes.DWORD
    _kernel32.WaitForSingleObject.argtypes = (
        wintypes.HANDLE, wintypes.DWORD)
    _kernel32.ReleaseMutex.restype = wintypes.BOOL
    _kernel32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
    _kernel32.ProcessIdToSessionId.argtypes = (
        wintypes.DWORD, ctypes.POINTER(wintypes.DWORD))
    _kernel32.ProcessIdToSessionId.restype = wintypes.BOOL
    _kernel32.OpenProcess.restype = wintypes.HANDLE
    _kernel32.OpenProcess.argtypes = (
        wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    _kernel32.GetExitCodeProcess.argtypes = (
        wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
    _kernel32.GetExitCodeProcess.restype = wintypes.BOOL
    # The four FILETIME outs are c_void_p, not POINTER(c_ulonglong): they are passed as
    # offsets into one array via byref(arr, n), which a strict pointer type rejects.
    _kernel32.GetProcessTimes.argtypes = (
        wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
        ctypes.c_void_p, ctypes.c_void_p)
    _kernel32.GetProcessTimes.restype = wintypes.BOOL
_FILE_MAP_READ = 0x0004
_FILE_MAP_WRITE = 0x0002
_MUTEX_MODIFY_STATE = 0x0001
_SYNCHRONIZE = 0x00100000
_WAIT_OBJECT_0 = 0
_WAIT_ABANDONED = 0x00000080
_PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
_STILL_ACTIVE = 259


def _pid_alive(pid):
    """True if `pid` is a live process. Used to tell a live bridge section from a
    stale one whose writer has exited: our mmap view keeps the (now frozen) section
    object alive, so reads of a dead writer's section still succeed -- only a
    process-liveness check catches it. Access-denied is treated as 'alive' (a
    running process we can't open); truly-gone pids fail to open."""
    if not pid or _kernel32 is None:
        return False
    h = _kernel32.OpenProcess(_PROCESS_QUERY_LIMITED_INFORMATION, False, int(pid))
    if not h:
        return ctypes.get_last_error() == 5  # ERROR_ACCESS_DENIED -> exists but locked down
    try:
        code = wintypes.DWORD()
        if _kernel32.GetExitCodeProcess(h, ctypes.byref(code)):
            return code.value == _STILL_ACTIVE
        return True  # couldn't query -- assume alive rather than thrash rediscovery
    finally:
        _kernel32.CloseHandle(h)

def _proc_creation_time(pid):
    """The process's creation time (Win32 FILETIME, 100ns units) as a stable
    per-process identity, or None if unopenable. A numeric PID alone is NOT an
    identity -- Windows can recycle a PID after a process exits -- so freshness
    checks pair (pid, creation_time): a replacement process reusing the same PID
    has a different creation time and is rejected. Best-effort (None on failure).

    Lives here rather than in stack_process because the bridge's log reader needs it
    too, and that reader must import on Linux (the CI harness job runs there, where
    ctypes has no WinDLL at all). Everything in this module is already guarded that
    way; stack_process is not, and is Windows-only by construction."""
    if pid is None or _kernel32 is None:
        return None
    h = _kernel32.OpenProcess(_PROCESS_QUERY_LIMITED_INFORMATION, False, int(pid))
    if not h:
        return None
    try:
        times = (ctypes.c_ulonglong * 4)()  # creation, exit, kernel, user
        if not _kernel32.GetProcessTimes(h, ctypes.byref(times, 0),
                                         ctypes.byref(times, 8),
                                         ctypes.byref(times, 16),
                                         ctypes.byref(times, 24)):
            return None
        return times[0]  # creation FILETIME
    finally:
        _kernel32.CloseHandle(h)


# ---- named-object-directory enumeration (ceiling-free section discovery) ----
# The section name embeds the protocol version (AC1Bridge.State.v<N>), so a reader
# must know N to open it. Rather than probe a bounded numeric range (which is itself
# a latent version ceiling), we ENUMERATE the Windows object namespace and match
# names by pattern -- so any version the bridge publishes is found, no matter how
# high, with no edit ever. This uses the stable-since-NT4 (but undocumented) ntdll
# NtQueryDirectoryObject; if it is ever unavailable, discovery falls back to a
# numeric probe over SCAN_VERSIONS. Global names live in \BaseNamedObjects; a
# session's Local\ names live in \Sessions\<id>\BaseNamedObjects.
_ntdll = ctypes.WinDLL("ntdll", use_last_error=True) if _kernel32 is not None else None
_DIRECTORY_QUERY = 0x0001
_OBJ_CASE_INSENSITIVE = 0x40


class _UNICODE_STRING(ctypes.Structure):
    _fields_ = [("Length", wintypes.USHORT),
                ("MaximumLength", wintypes.USHORT),
                ("Buffer", ctypes.c_void_p)]  # raw ptr (NOT c_wchar_p, which would auto-copy)


class _OBJECT_ATTRIBUTES(ctypes.Structure):
    _fields_ = [("Length", wintypes.ULONG),
                ("RootDirectory", wintypes.HANDLE),
                ("ObjectName", ctypes.POINTER(_UNICODE_STRING)),
                ("Attributes", wintypes.ULONG),
                ("SecurityDescriptor", ctypes.c_void_p),
                ("SecurityQualityOfService", ctypes.c_void_p)]


class _OBJECT_DIRECTORY_INFORMATION(ctypes.Structure):
    _fields_ = [("Name", _UNICODE_STRING), ("TypeName", _UNICODE_STRING)]


if _ntdll is not None:
    _ntdll.NtOpenDirectoryObject.restype = wintypes.LONG
    _ntdll.NtOpenDirectoryObject.argtypes = (
        ctypes.POINTER(wintypes.HANDLE), wintypes.ULONG,
        ctypes.POINTER(_OBJECT_ATTRIBUTES))
    _ntdll.NtQueryDirectoryObject.restype = wintypes.LONG
    _ntdll.NtQueryDirectoryObject.argtypes = (
        wintypes.HANDLE, ctypes.c_void_p, wintypes.ULONG, wintypes.BOOLEAN,
        wintypes.BOOLEAN, ctypes.POINTER(wintypes.ULONG),
        ctypes.POINTER(wintypes.ULONG))


def _enum_object_directory(nt_path):
    """Enumerate the leaf names of every object in the NT object-directory `nt_path`
    (e.g. '\\BaseNamedObjects'). Returns (names, opened): `opened` is False when the
    directory itself could not be opened OR enumeration raised, so callers can tell
    'enumeration unavailable' (fall back to a numeric probe) from 'opened fine, no
    matching sections' (authoritative). Never raises. Uses ReturnSingleEntry so
    parsing is unambiguous (one entry per call); the namespace is small enough that
    the extra syscalls are cheap and this runs only when (re)discovering a section."""
    names = []
    if _ntdll is None:
        return names, False
    try:
        # Build the UNICODE_STRING from a buffer we keep alive for the whole call.
        # (RtlInitUnicodeString would point Buffer at a transient ctypes temporary
        # freed before NtOpenDirectoryObject dereferences it -- a dangling pointer.)
        wpath = ctypes.create_unicode_buffer(nt_path)
        us = _UNICODE_STRING()
        us.Length = len(nt_path) * 2          # bytes, excluding the NUL
        us.MaximumLength = us.Length + 2
        us.Buffer = ctypes.cast(wpath, ctypes.c_void_p)
        oa = _OBJECT_ATTRIBUTES()
        oa.Length = ctypes.sizeof(_OBJECT_ATTRIBUTES)
        oa.ObjectName = ctypes.pointer(us)
        oa.Attributes = _OBJ_CASE_INSENSITIVE
        hdir = wintypes.HANDLE()
        if _ntdll.NtOpenDirectoryObject(ctypes.byref(hdir), _DIRECTORY_QUERY,
                                        ctypes.byref(oa)) < 0:
            return names, False
        try:
            buf = ctypes.create_string_buffer(2048)  # one entry + its name string
            ctx = wintypes.ULONG(0)
            retlen = wintypes.ULONG(0)
            first = True
            for _ in range(100000):  # hard backstop against a pathological loop
                # ReturnSingleEntry=True: one object per call, advancing via `ctx`.
                # Each returns STATUS_SUCCESS (0) or STATUS_MORE_ENTRIES (both >= 0);
                # the scan ends with STATUS_NO_MORE_ENTRIES (0x8000001A, negative).
                st = _ntdll.NtQueryDirectoryObject(hdir, buf, ctypes.sizeof(buf), True,
                                                   first, ctypes.byref(ctx),
                                                   ctypes.byref(retlen))
                first = False
                if st < 0:
                    break  # STATUS_NO_MORE_ENTRIES or an error
                info = _OBJECT_DIRECTORY_INFORMATION.from_buffer_copy(buf)
                if info.Name.Buffer and info.Name.Length:
                    names.append(ctypes.wstring_at(info.Name.Buffer, info.Name.Length // 2))
        finally:
            _kernel32.CloseHandle(hdir)
        return names, True
    except Exception:
        return names, False  # any ctypes/OS failure -> unavailable, use the fallback


def _namespace_dirs():
    """(nt_directory, win32_scope_prefix) pairs to search: the Global directory,
    plus this session's Local directory when running in a non-zero session (where
    Local\\ resolves to \\Sessions\\<id>\\BaseNamedObjects; in session 0 Local and
    Global are the same directory, so Global alone covers it)."""
    dirs = [("\\BaseNamedObjects", "Global")]
    if _kernel32 is None:
        return dirs
    sid = wintypes.DWORD()
    if _kernel32.ProcessIdToSessionId(_kernel32.GetCurrentProcessId(), ctypes.byref(sid)) \
            and sid.value != 0:
        dirs.append((f"\\Sessions\\{sid.value}\\BaseNamedObjects", "Local"))
    return dirs


def _section_leaf_re():
    """AC1Bridge.State.v<N> for the bridge instance these tools read (instance_suffix): another
    client's '.i<n>' section never matches."""
    return re.compile(rf"^AC1Bridge\.State\.v\d+{re.escape(instance_suffix())}$", re.IGNORECASE)


def enumerate_state_sections():
    """All existing AC1Bridge.State.v<N> sections of this instance as Win32-openable names
    (e.g. 'Local\\AC1Bridge.State.v25'), discovered by namespace enumeration with
    no version ceiling. Returns None if enumeration is unavailable (no directory
    could be opened) so callers fall back to a numeric probe; returns a possibly-
    empty list when enumeration worked (authoritative -- an empty list then means
    'no bridge section exists', not 'enumeration broke')."""
    found = []
    any_opened = False
    leaf_re = _section_leaf_re()
    for nt_dir, scope in _namespace_dirs():
        leaves, opened = _enum_object_directory(nt_dir)
        any_opened = any_opened or opened
        for leaf in leaves:
            if leaf_re.match(leaf):
                found.append(f"{scope}\\{leaf}")
    return found if any_opened else None




_ANY_INSTANCE_LEAF = re.compile(r"^AC1Bridge\.State\.v\d+(?:\.i(\d+))?$", re.IGNORECASE)


def section_writers_by_instance():
    """Bridge writers by instance, excluding a retained section's recycled process identity.

    A checkout uses these candidates to protect another checkout's client (#4718).
    The probe is read-only and falls back to the current version if names cannot be enumerated.
    """
    if _kernel32 is None:
        return {}
    from message_ring import writer_start_tokens
    from stack_process import all_client_pids

    client_pids = set(all_client_pids())
    if not client_pids:
        return {}
    names = []
    leaves_seen = False
    for nt_dir, scope in _namespace_dirs():
        leaves, opened = _enum_object_directory(nt_dir)
        leaves_seen = leaves_seen or opened
        names += [f"{scope}\\{leaf}" for leaf in leaves if _ANY_INSTANCE_LEAF.match(leaf)]
    if not leaves_seen:
        names = [NAME_TEMPLATE.format(scope=s, version=LAYOUT_VERSION) + instance_name_suffix(i)
                 for i in range(MAX_INSTANCES) for s in ("Global", "Local")]
    writers = {}
    for name in names:
        match = _ANY_INSTANCE_LEAF.match(name.split("\\", 1)[-1])
        if not match:
            continue
        h = _kernel32.OpenFileMappingW(_FILE_MAP_READ, False, name)
        if not h:
            continue
        try:
            mm = mmap.mmap(-1, CONTROL, tagname=name, access=mmap.ACCESS_READ)
            try:
                magic, _version, _active, pid = struct.unpack_from("<4I", mm, 0)
            finally:
                mm.close()
        except (OSError, ValueError):
            continue
        finally:
            _kernel32.CloseHandle(h)
        if magic != MAGIC or pid not in client_pids or not _pid_alive(pid):
            continue
        instance = int(match.group(1) or 0)
        tokens = writer_start_tokens(pid, instance_name_suffix(instance))
        if tokens:
            created = _proc_creation_time(pid)
            if created is not None and created not in tokens:
                continue
        # A live acclient from a legacy bridge may have no ring identity. Keep
        # its account protected unless we have positive evidence of PID reuse.
        writers.setdefault(instance, set()).add(pid)
    return writers


# Mirror of AcBridgeInstance_ClaimName (bridge/src/bridge_instance.h): the mutex whose existence
# claims an instance. MattekarHost takes it before it starts a client; a bridge takes it on load.
CLAIM_NAME_TEMPLATE = "{scope}\\AC1Bridge.Instance.v{version}.{instance}"
_SYNCHRONIZE = 0x00100000


def claimed_instances():
    """The bridge instances whose claim mutex exists on this machine (#4718). A claim with no live
    lease and no live section yet is a client still starting -- MattekarHost's packaged game
    waits at the character list before its bridge loads -- and cannot be told apart from ours."""
    found = set()
    for instance in range(MAX_INSTANCES):
        for scope in ("Global", "Local"):
            name = CLAIM_NAME_TEMPLATE.format(scope=scope, version=LAYOUT_VERSION, instance=instance)
            h = _kernel32.OpenMutexW(_SYNCHRONIZE, False, name)
            if h:
                _kernel32.CloseHandle(h)
                found.add(instance)
                break
    return found


def scan_shmem_versions():
    """Every AC1Bridge.State section that currently exists, as a diagnostic list of
    {name, version, writer_pid, magic_ok}. Discovered by namespace enumeration (no
    version ceiling), falling back to a numeric probe if enumeration is unavailable.
    Read-only: OpenFileMapping probe first, then a tiny control-block view -- never
    creates a section (see SharedState note)."""
    names = enumerate_state_sections()
    if names is None:  # enumeration unavailable -> numeric fallback (empty is authoritative)
        names = [NAME_TEMPLATE.format(scope=s, version=v) + instance_suffix()
                 for v in SCAN_VERSIONS for s in ("Global", "Local")]
    found = []
    for n in names:
        h = _kernel32.OpenFileMappingW(_FILE_MAP_READ, False, n)
        if not h:
            continue
        entry = {"name": n, "version": None, "writer_pid": None, "magic_ok": None}
        try:
            mm = mmap.mmap(-1, CONTROL, tagname=n, access=mmap.ACCESS_READ)
            try:
                magic, version, _active, pid = struct.unpack_from("<4I", mm, 0)
                entry.update({"version": version, "writer_pid": pid,
                              "magic_ok": magic == MAGIC})
            finally:
                mm.close()
        except (OSError, ValueError):
            pass  # existence alone is still worth reporting
        finally:
            _kernel32.CloseHandle(h)
        found.append(entry)
    return found


