"""Watch for the desktop compositor freeze of issue #4934 and record its onset and recovery.

The freeze: the displays stop updating (the cursor still moves), a GDI grab of the screen blocks,
and the session's dwm.exe uses no GPU engine while it spins in kernel time. It has begun at a
client's startup beside a running editor and lasted from minutes to a reboot. This samples, every
--interval seconds:

- a screen grab (BitBlt of the virtual screen) in a child process: "ok", "failed" (returned without
  a picture) or "HUNG" (no result by --timeout). A timed-out worker is asked to terminate; if Windows
  retains it, samples report the pending PID until another grab can start;
- this session's dwm.exe CPU (cores of kernel and user time) and the GPU engine use of every
  dwm.exe, acclient.exe and UnrealEditor.exe (performance counters: nothing needs elevation).

Each sample is a line in the log (default ~/.mattekar/logs/freeze-monitor-<stamp>.log, beside the
bridge logs); the onset and the recovery are printed too. --dump-dwm DIR writes a minidump of the
session's dwm.exe (its threads' stacks: what they wait on) at the onset. That needs an elevated
terminal; without one the refusal is logged and the monitor carries on.

--capture dump|trace needs no elevation at the time: it starts the tools/dwm_recover.py task
(install it once from an elevated terminal) in that mode, which dumps dwm.exe, and for trace also
records 15 s of CPU stacks, and leaves dwm.exe running. It fires at the onset, and also
when dwm.exe has used most of a core for several samples in a row ("pinned"): on "dan" a freeze was
one dwm.exe thread spinning, and that shows before a grab hangs. At most one capture every five
minutes. --recover-after SECONDS starts the task's dump-then-restart once a freeze has lasted that
long. A restart is the last resort: it takes the Direct3D device from a running Unreal editor.

    py tools/freeze_monitor.py
    py tools/freeze_monitor.py --capture trace
    py tools/freeze_monitor.py --grab-diagnostics
    py tools/freeze_monitor.py --dump-dwm D:/scratch/4934
    py tools/freeze_monitor.py --recover-after 600

Apart from --capture and --recover-after, it only reads: it never touches the AC client, the editor
or dwm.exe beyond the queries above. Windows only; stdlib only.
"""
from __future__ import annotations

import argparse
import ctypes
import os
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from dataclasses import dataclass
from pathlib import Path

try:
    from tools import dwm_recover
except ImportError:  # run as a script (python -I leaves even tools/ off the path): load the sibling
    import importlib.util
    _SPEC = importlib.util.spec_from_file_location("dwm_recover", Path(__file__).with_name("dwm_recover.py"))
    dwm_recover = importlib.util.module_from_spec(_SPEC)
    _SPEC.loader.exec_module(dwm_recover)

# The grab, run as `python -I -c GRAB_CODE` so a blocked BitBlt blocks only the child.
GRAB_CODE = r"""
import ctypes, sys
from ctypes import wintypes as W
u = ctypes.windll.user32; g = ctypes.windll.gdi32
u.GetDC.restype = W.HDC; u.GetDC.argtypes = [W.HWND]
u.ReleaseDC.argtypes = [W.HWND, W.HDC]
g.CreateCompatibleDC.restype = W.HDC; g.CreateCompatibleDC.argtypes = [W.HDC]
g.CreateCompatibleBitmap.restype = W.HBITMAP
g.CreateCompatibleBitmap.argtypes = [W.HDC, ctypes.c_int, ctypes.c_int]
g.SelectObject.restype = W.HGDIOBJ; g.SelectObject.argtypes = [W.HDC, W.HGDIOBJ]
g.BitBlt.argtypes = [W.HDC] + [ctypes.c_int] * 4 + [W.HDC, ctypes.c_int, ctypes.c_int, W.DWORD]
g.DeleteObject.argtypes = [W.HGDIOBJ]; g.DeleteDC.argtypes = [W.HDC]
def mark(message, result=False):
    if result or sys.argv[2] == "1":
        with open(sys.argv[1], "a", encoding="ascii") as status:
            print(message, file=status, flush=True)

def capture():
    mark("setup")
    u.SetProcessDPIAware()
    x, y = u.GetSystemMetrics(76), u.GetSystemMetrics(77)
    w, h = u.GetSystemMetrics(78), u.GetSystemMetrics(79)
    if w <= 0 or h <= 0:
        return False
    screen = u.GetDC(None)
    if not screen:
        return False
    memory = bitmap = previous = None
    try:
        memory = g.CreateCompatibleDC(screen)
        if not memory:
            return False
        bitmap = g.CreateCompatibleBitmap(screen, w, h)
        if not bitmap:
            return False
        selected = g.SelectObject(memory, bitmap)
        if not selected or selected == ctypes.c_void_p(-1).value:
            return False
        previous = selected
        mark("BitBlt")
        ok = g.BitBlt(memory, 0, 0, w, h, screen, x, y, 0x00CC0020)
        mark(f"BitBlt returned {bool(ok)}")
        return bool(ok)
    finally:
        mark("cleanup")
        if previous:
            g.SelectObject(memory, previous)
        if memory:
            g.DeleteDC(memory)
        if bitmap:
            g.DeleteObject(bitmap)
        u.ReleaseDC(None, screen)
        mark("cleanup complete")

ok = capture()
mark("result ok" if ok else "result failed", result=True)
sys.exit(0 if ok else 2)
"""

WATCHED_GPU = ("dwm.exe", "acclient.exe", "unrealeditor.exe")
PINNED_CORES = 0.8  # kernel plus user; a visible client alone costs dwm.exe about half a core
PINNED_SAMPLES = 3
CAPTURE_COOLDOWN_S = 300.0


@dataclass
class GrabResult:
    state: str  # "ok", "failed", "HUNG" or "pending" (the previous worker is still live)
    ms: int
    detail: str = ""


class FreezeTracker:
    """Turns grab results into the freeze's edges. Only a HUNG grab counts as frozen: a grab that
    fails at once is logged but is not the stuck compositor."""

    def __init__(self) -> None:
        self.onset: float | None = None
        self.recovery_started = False  # the dwm_recover task was started for this freeze
        self.pinned_run = 0  # consecutive samples with dwm.exe pinned
        self.last_capture: float | None = None

    def observe(self, result: GrabResult, now: float) -> str | None:
        if result.state == "pending":
            return None
        if result.state == "HUNG":
            if self.onset is None:
                self.onset = now
                self.recovery_started = False
                return "onset"
            return None
        if self.onset is not None:
            lasted = now - self.onset
            self.onset = None
            return f"recovered after {lasted:.0f} s"
        return None

    def observe_cpu(self, cores: float | None) -> bool:
        """True on the sample where dwm.exe has been pinned (PINNED_CORES or more) for
        PINNED_SAMPLES samples in a row; not again until it has dropped below."""
        if cores is None or cores < PINNED_CORES:
            self.pinned_run = 0
            return False
        self.pinned_run += 1
        return self.pinned_run == PINNED_SAMPLES

    def should_capture(self, now: float) -> bool:
        """True unless a capture started within CAPTURE_COOLDOWN_S: an onset and a pinned dwm.exe
        usually come together, and a trace is tens of megabytes."""
        if self.last_capture is not None and now - self.last_capture < CAPTURE_COOLDOWN_S:
            return False
        self.last_capture = now
        return True

    def should_recover(self, now: float, after_s: float) -> bool:
        """True once per freeze, when it has lasted after_s (0 or less: never)."""
        if after_s <= 0 or self.onset is None or self.recovery_started or now - self.onset < after_s:
            return False
        self.recovery_started = True
        return True


def gpu_by_pid(items: dict[str, float]) -> dict[int, float]:
    """Sum GPU Engine utilization instances ("pid_1234_luid_..._engtype_3D") per process; a stuck
    dwm reads 0 on every engine."""
    totals: dict[int, float] = {}
    for name, value in items.items():
        if not name.startswith("pid_"):
            continue
        pid_text = name[4:].split("_", 1)[0]
        if not pid_text.isdigit():
            continue
        pid = int(pid_text)
        totals[pid] = totals.get(pid, 0.0) + value
    return totals


def cpu_by_pid(privileged: dict[str, float], user: dict[str, float]) -> dict[int, tuple[float, float]]:
    """(kernel, user) cores per pid, from Process V2 counter instances ("dwm:1268"). The counters
    are a percentage of one core, so 100 is one core."""
    joined: dict[int, tuple[float, float]] = {}
    for name, kernel in privileged.items():
        pid_text = name.rpartition(":")[2]
        if pid_text.isdigit() and name in user:
            joined[int(pid_text)] = (kernel / 100.0, user[name] / 100.0)
    return joined


class GrabWorker:
    """Owns at most one capture, including a worker Windows has yet to release."""

    def __init__(self, status_path: Path, diagnostics: bool = False) -> None:
        self.status_path = status_path
        self.diagnostics = diagnostics
        self._child: subprocess.Popen | None = None

    def pending_pid(self) -> int | None:
        if self._child and self._child.poll() is None:
            return self._child.pid
        self._child = None
        return None

    def grab(self, timeout: float) -> GrabResult:
        if (pid := self.pending_pid()) is not None:
            return GrabResult("pending", 0, f"worker {pid} has not exited")
        self.status_path.write_bytes(b"")
        start = time.monotonic()
        child = self._child = subprocess.Popen(
            [sys.executable, "-I", "-c", GRAB_CODE, str(self.status_path), str(int(self.diagnostics))],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            code = child.wait(timeout)
        except subprocess.TimeoutExpired:
            elapsed = int((time.monotonic() - start) * 1000)
            progress = self.status_path.read_text(encoding="ascii").splitlines()
            final = progress[-1] if progress else ""
            state = {"result ok": "ok", "result failed": "failed"}.get(final, "HUNG")
            detail = f"{self._describe(child.pid, progress)}; exit deadline reached"
            try:
                child.kill()
            except OSError as error:
                detail += f"; termination request: {error}"
            try:
                child.wait(0.25)
            except subprocess.TimeoutExpired:
                detail += "; still pending after termination request"
            else:
                detail += f"; exited {child.returncode}"
            return GrabResult(state, elapsed, detail)
        detail = ""
        if self.diagnostics:
            detail = self._describe(child.pid, self.status_path.read_text(encoding="ascii").splitlines())
        return GrabResult("ok" if code == 0 else "failed", int((time.monotonic() - start) * 1000), detail)

    @staticmethod
    def _describe(pid: int, progress: list[str]) -> str:
        return f"worker {pid}: " + (" > ".join(progress) or "no breadcrumbs")


# --- Win32 queries --------------------------------------------------------------------------------

PDH_FMT_DOUBLE = 0x200
PDH_FMT_NOCAP100 = 0x8000
PDH_MORE_DATA = 0x800007D2
GPU_COUNTER = "\\GPU Engine(*)\\Utilization Percentage"
# The Process V2 counters ("name:pid" instances) read dwm.exe's CPU without opening it: dwm.exe
# refuses an unelevated open.
PRIVILEGED_COUNTER = "\\Process V2(*)\\% Privileged Time"
USER_COUNTER = "\\Process V2(*)\\% User Time"


class _CounterValue(ctypes.Union):
    _fields_ = [("longValue", ctypes.c_long), ("doubleValue", ctypes.c_double),
                ("largeValue", ctypes.c_longlong)]


class PDH_FMT_COUNTERVALUE(ctypes.Structure):
    _fields_ = [("CStatus", wintypes.DWORD), ("value", _CounterValue)]


class PDH_FMT_COUNTERVALUE_ITEM_W(ctypes.Structure):
    _fields_ = [("szName", wintypes.LPWSTR), ("FmtValue", PDH_FMT_COUNTERVALUE)]


class Counters:
    """PDH counters with wildcard instances; a sample maps each counter path to {instance: value}.
    Empty when PDH refuses."""

    def __init__(self, paths: tuple[str, ...]) -> None:
        self.pdh = ctypes.WinDLL("pdh")
        self.pdh.PdhOpenQueryW.argtypes = [wintypes.LPCWSTR, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
        self.pdh.PdhAddEnglishCounterW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR, ctypes.c_void_p,
                                                   ctypes.POINTER(ctypes.c_void_p)]
        self.pdh.PdhCollectQueryData.argtypes = [ctypes.c_void_p]
        self.pdh.PdhGetFormattedCounterArrayW.argtypes = [ctypes.c_void_p, wintypes.DWORD,
                                                          ctypes.POINTER(wintypes.DWORD),
                                                          ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
        self.query = ctypes.c_void_p()
        self.counters: dict[str, ctypes.c_void_p] = {}
        self.ready = self.pdh.PdhOpenQueryW(None, None, ctypes.byref(self.query)) == 0
        for path in paths if self.ready else ():
            counter = ctypes.c_void_p()
            if self.pdh.PdhAddEnglishCounterW(self.query, path, None, ctypes.byref(counter)) == 0:
                self.counters[path] = counter
        self.ready = self.ready and bool(self.counters)
        if self.ready:
            self.pdh.PdhCollectQueryData(self.query)  # rates need a first sample

    def sample(self) -> dict[str, dict[str, float]]:
        if not self.ready or self.pdh.PdhCollectQueryData(self.query) != 0:
            return {}
        return {path: self._values(counter) for path, counter in self.counters.items()}

    def _values(self, counter: ctypes.c_void_p) -> dict[str, float]:
        size = wintypes.DWORD(0)
        count = wintypes.DWORD(0)
        flags = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100
        status = self.pdh.PdhGetFormattedCounterArrayW(counter, flags, ctypes.byref(size),
                                                       ctypes.byref(count), None)
        if status & 0xFFFFFFFF != PDH_MORE_DATA:
            return {}
        buffer = ctypes.create_string_buffer(size.value)
        if self.pdh.PdhGetFormattedCounterArrayW(counter, flags, ctypes.byref(size),
                                                 ctypes.byref(count), buffer) != 0:
            return {}
        items = ctypes.cast(buffer, ctypes.POINTER(PDH_FMT_COUNTERVALUE_ITEM_W))
        values: dict[str, float] = {}
        for i in range(count.value):
            if items[i].FmtValue.CStatus in (0, 1):  # PDH_CSTATUS_VALID_DATA, PDH_CSTATUS_NEW_DATA
                name = items[i].szName or ""
                values[name] = values.get(name, 0.0) + items[i].FmtValue.value.doubleValue
        return values


# --- the loop -------------------------------------------------------------------------------------

def default_log() -> Path:
    return Path.home() / ".mattekar" / "logs" / time.strftime("freeze-monitor-%Y%m%d-%H%M%S.log")


def dwm_cores(sample: dict[str, dict[str, float]], dwm: int | None) -> tuple[float, float] | None:
    """(kernel, user) cores of this session's dwm.exe in the sample, if the counters gave it."""
    return cpu_by_pid(sample.get(PRIVILEGED_COUNTER, {}), sample.get(USER_COUNTER, {})).get(dwm)


def describe(sample: dict[str, dict[str, float]], listing: list[tuple[int, int, str]],
             dwm: int | None) -> str:
    """This session's dwm CPU and the watched processes' GPU, for one log line."""
    names = {pid: name for pid, _session, name in listing}
    cores = dwm_cores(sample, dwm)
    cpu_text = f"dwm cpu kernel {cores[0]:.2f} user {cores[1]:.2f} cores" if cores else "dwm cpu n/a"
    gpu = gpu_by_pid(sample.get(GPU_COUNTER, {}))
    gpu_text = " ".join(f"{names[pid]}:{pid} {value:.0f}%" for pid, value in sorted(gpu.items())
                        if names.get(pid) in WATCHED_GPU)
    return f"{cpu_text}; gpu {gpu_text or 'n/a'}"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--interval", type=float, default=2.0, help="seconds between samples")
    ap.add_argument("--timeout", type=float, default=6.0, help="seconds before a grab counts as HUNG")
    ap.add_argument("--grab-diagnostics", action="store_true",
                    help="log the capture worker's setup, BitBlt, cleanup and exit progress")
    ap.add_argument("--log", type=Path, default=None, help="log file (default under ~/.mattekar/logs)")
    ap.add_argument("--dump-dwm", type=Path, default=None, metavar="DIR",
                    help="write a dwm.exe minidump here at each onset (needs an elevated terminal)")
    ap.add_argument("--capture", choices=("dump", "trace"), default=None,
                    help="at an onset, or when dwm.exe is pinned on a core, start the dwm_recover task "
                         "in this mode: it leaves dwm.exe running (`py tools/dwm_recover.py install` first)")
    ap.add_argument("--recover-after", type=float, default=0.0, metavar="SECONDS",
                    help="once a freeze has lasted this long, start the dwm_recover task once (dump, "
                         "then restart dwm.exe, which ends a running Unreal editor). 0: never")
    ap.add_argument("--duration", type=float, default=0.0, help="stop after this many seconds (0: Ctrl+C)")
    args = ap.parse_args(argv)
    if os.name != "nt":
        print("freeze_monitor runs on Windows only", file=sys.stderr)
        return 2

    log_path = args.log or default_log()
    log_path.parent.mkdir(parents=True, exist_ok=True)
    counters = Counters((GPU_COUNTER, PRIVILEGED_COUNTER, USER_COUNTER))
    tracker = FreezeTracker()
    started = time.monotonic()
    session = dwm_recover.this_session()
    dwm = dwm_recover.session_dwm(dwm_recover.processes(), session)
    print(f"freeze monitor: logging to {log_path}; Ctrl+C to stop", flush=True)
    with tempfile.TemporaryDirectory(prefix="freeze-grab-", ignore_cleanup_errors=True) as scratch, \
            open(log_path, "a", encoding="ascii", errors="replace") as log:
        worker = GrabWorker(Path(scratch) / "progress.txt", args.grab_diagnostics)
        writing = threading.Lock()  # a capture's thread writes its lines too

        def write(line: str, echo: bool = False) -> None:
            stamped = f"{time.strftime('%H:%M:%S')} {line}"
            with writing:
                log.write(stamped + "\n")
                log.flush()
                if echo:
                    print(stamped, flush=True)

        write(f"start: interval {args.interval} s, timeout {args.timeout} s, this session's dwm.exe "
              f"pid {dwm}, counters {'on' if counters.ready else 'unavailable'}", echo=True)
        try:
            while not args.duration or time.monotonic() - started < args.duration:
                sample_start = time.monotonic()
                result = worker.grab(args.timeout)
                listing = dwm_recover.processes()
                current = dwm_recover.session_dwm(listing, session)
                if current != dwm:
                    write(f"dwm.exe pid changed {dwm} -> {current}", echo=True)
                    dwm = current
                grab_text = f"grab {result.state} {result.ms} ms"
                if result.detail:
                    grab_text += f"; {result.detail}"
                sample = counters.sample()
                write(f"{grab_text}; {describe(sample, listing, dwm)}")
                edge = tracker.observe(result, time.monotonic())
                cores = dwm_cores(sample, dwm)
                pinned = tracker.observe_cpu(sum(cores) if cores else None)
                if pinned:
                    write(f"dwm.exe PINNED: {PINNED_CORES} cores or more for {PINNED_SAMPLES} samples", echo=True)
                if edge:
                    write(f"FREEZE {edge}", echo=True)
                    if edge == "onset" and args.dump_dwm and dwm:
                        target = args.dump_dwm / time.strftime(f"dwm-{dwm}-%Y%m%d-%H%M%S.dmp")
                        write(f"dwm dump: {dwm_recover.dump_process(dwm, target)}", echo=True)
                if args.capture and (edge == "onset" or pinned) and tracker.should_capture(time.monotonic()):
                    write(f"starting the dwm_recover task ({args.capture})", echo=True)
                    # On its own thread: a trace takes most of a minute, and the samples it would
                    # hold up are the ones that time the freeze.
                    threading.Thread(target=dwm_recover.trigger, args=(args.capture,), daemon=True,
                                     kwargs={"echo": lambda line: write(line, echo=True)}).start()
                if tracker.should_recover(time.monotonic(), args.recover_after):
                    write(f"frozen {args.recover_after:.0f} s: starting the dwm_recover task", echo=True)
                    dwm_recover.trigger(echo=lambda line: write(line, echo=True))
                time.sleep(max(0.0, args.interval - (time.monotonic() - sample_start)))
        except KeyboardInterrupt:
            pass
        write(f"stop{'; still frozen' if tracker.onset is not None else ''}", echo=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
