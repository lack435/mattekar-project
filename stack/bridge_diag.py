#!/usr/bin/env python3
"""Read the bridge's durable diagnostic logs and say how the client died (#1443).

The writer is bridge/src/diag_log.cpp; the constants below MIRROR the ones in
bridge/src/diag_log.h and the mirror is asserted by tools/harness/test_bridge_diag.py,
because a drift here would silently stop finding the logs rather than fail loudly.

Why this exists: acclient sometimes exits with no message at all. From outside the
process every cause looks the same -- the process is gone and preflight reports an
orphaned shared section. The bridge now records its own epitaph, and this module turns
that into an answer: whether the client CHOSE to exit, crashed, or was cut down, what it
was doing at the time, and where the character was. exit_report() renders the whole thing
as a markdown block that can be pasted straight into a GitHub issue.

Pure file reading -- no shared memory, no live process required. The log outlives both.
"""
import os
import re
import sys
import time

_MCP_DIR = os.path.dirname(os.path.abspath(__file__))
if _MCP_DIR not in sys.path:
    sys.path.insert(0, _MCP_DIR)


def _process_identity(pid):
    """(alive, creation_time) for `pid`, or (None, None) where that cannot be asked.

    The Win32 import is LAZY and guarded on purpose. Everything else in this module is
    plain file parsing that has to work anywhere -- the CI harness job runs on Linux,
    where ctypes has no WinDLL at all -- and this is the only question that needs the
    platform. (stack_process has the same helper but binds WinDLL at import, so it is
    not an option here.)"""
    try:
        from win32_support import _pid_alive, _proc_creation_time
    except Exception:                             # noqa: BLE001 - platform probe
        return (None, None)
    return (_pid_alive(pid), _proc_creation_time(pid))

def _writer_identity(entry):
    """Is the pid in this log's header still the process that wrote it?

    A numeric pid is NOT an identity -- Windows recycles them -- and treating a recycled
    pid as the original would report a dead client as "still running", which is the one
    answer this module must never give wrongly. The bridge therefore publishes its own
    process creation FILETIME in the header, and this compares that EXACT value against
    the live pid's, the same (pid, creation_time) pairing stack_process uses for the
    client slot. A timestamp comparison would only be a heuristic; an equality check on
    the writer's own recorded identity is not.

    Returns "live" (same process), "recycled" (a different process holds that pid),
    "gone" (nothing holds it), "unverified" (alive, but the identity could not be
    established -- an access-denied process, or a log from a bridge that predates the
    header field), or "unavailable" (this platform cannot be asked at all, which off
    Windows is every time; the classification then rests on the log's own contents)."""
    pid = entry.get("pid")
    if not pid:
        return "gone"
    alive, live = _process_identity(pid)
    if alive is None:
        return "unavailable"
    if not alive:
        return "gone"
    recorded = entry.get("pid_created")
    if recorded is None or live is None:
        return "unverified"
    return "live" if int(live) == int(recorded) else "recycled"

# ---- format contract, mirrored from bridge/src/diag_log.h ----
LOG_FORMAT = 1
LOG_DIR_RELATIVE = os.path.join(".mattekar", "logs")
LOG_PREFIX = "acbridge-"
LOG_EXT = ".log"
EXIT_TAG = "EXIT "
LOG_KEEP = 20

# "<tick_ms> <tid> <text>"
_BODY = re.compile(r"^(\d+) (\d+) (.*)$")
# The header block's "key value" lines, up to the "===" terminator.
_HEADER_END = "==="
# "EXIT clean: ..." / "EXIT crash: ..."
_EXIT = re.compile(r"^" + EXIT_TAG + r"(\w+): (.*)$")
# The context line the bridge writes on a heartbeat, a state change, and at exit.
_STATE = re.compile(r"^state \(([^)]*)\): (.*)$")
_PHASE_IN_STATE = re.compile(r"phase '([^']*)'")
_MINIDUMP = re.compile(r"^\s*minidump: (.+)$")


def log_dir():
    """The directory the bridge writes to. Not created here -- the writer owns that."""
    return os.path.join(os.path.expanduser("~"), LOG_DIR_RELATIVE)


def _parse_header(lines):
    """The key/value block at the top of a log, as a dict. Unknown keys are kept.

    Blank lines are skipped rather than counted, so a file that picked up stray line
    endings on its way here still parses -- the header is the only thing that says where
    a log's ticks sit in wall-clock time, and losing it would silently degrade every
    timestamp in the report."""
    out = {}
    for line in lines:
        line = line.rstrip()
        if not line:
            continue
        if line.startswith("==="):
            if out:
                break
            continue
        key, _, value = line.partition(" ")
        if key:
            out[key] = value
    return out


def _started_epoch(header, stat_mtime):
    """Wall-clock seconds for the log's 'started' stamp.

    The body lines carry GetTickCount values (milliseconds since boot), which are only
    meaningful against this. Falls back to the file's own mtime when the header is
    unparseable, so a damaged header degrades the timestamps rather than the report."""
    raw = header.get("started", "")
    stamp = raw.split(" ")[0] if raw else ""
    try:
        return time.mktime(time.strptime(stamp, "%Y-%m-%dT%H:%M:%S"))
    except (ValueError, TypeError):
        return stat_mtime


def _parse_filetime(raw):
    """"<high>:<low>" from the header back into one 64-bit FILETIME, or None.

    Split in two because the bridge formats it with wsprintfA, which has no 64-bit
    conversion at all."""
    if not raw or ":" not in raw:
        return None
    high, _, low = raw.partition(":")
    try:
        return (int(high) << 32) | int(low)
    except ValueError:
        return None


def _start_tick(header):
    m = re.search(r"tick (\d+)", header.get("started", ""))
    return int(m.group(1)) if m else None


def list_logs(limit=LOG_KEEP):
    """Every bridge log, newest first, each with its parsed header. Cheap: only the
    header block is read."""
    directory = log_dir()
    out = []
    try:
        names = [n for n in os.listdir(directory)
                 if n.startswith(LOG_PREFIX) and n.endswith(LOG_EXT)]
    except OSError:
        return out
    for name in names:
        path = os.path.join(directory, name)
        try:
            stat = os.stat(path)
            with open(path, "r", encoding="ascii", errors="replace") as fh:
                # Read past the header's terminator rather than a fixed line count, with
                # a cap so a file that lost its terminator cannot pull the whole body in.
                head = []
                for line in fh:
                    head.append(line)
                    if len(head) > 1 and line.strip() == _HEADER_END:
                        break
                    if len(head) >= 64:
                        break
        except OSError:
            continue
        header = _parse_header(head)
        pid = header.get("pid")
        out.append({
            "path": path,
            "pid": int(pid) if pid and pid.isdigit() else None,
            "pid_created": _parse_filetime(header.get("pid_created")),
            "format": header.get("format"),
            "protocol": header.get("protocol"),
            "exe": header.get("exe"),
            "env": header.get("env", "").strip(),
            "started": header.get("started", "").split(" ")[0],
            "started_epoch": _started_epoch(header, stat.st_mtime),
            "start_tick": _start_tick(header),
            "mtime": stat.st_mtime,
            "size": stat.st_size,
        })
    out.sort(key=lambda e: e["mtime"], reverse=True)
    return out[:limit]


def _read_body(path):
    """Every body line of a log, each parsed into (tick, tid, text).

    Deliberately ALL of them, not a tail. The classification below has to find the exit
    record, and an exit is followed by its own detail block (stack frames, the minidump
    path), so a tail short enough to be readable is short enough to push the "EXIT ..."
    line out of view -- which reported a clean exit as a disappearance. `tail` now only
    trims what is DISPLAYED. Logs are one client session long, so reading the file is
    cheap and a seek-based tail would buy nothing."""
    rows = []
    try:
        with open(path, "r", encoding="ascii", errors="replace") as fh:
            past_header = False
            for line in fh:
                line = line.rstrip("\r\n")
                if not past_header:
                    if line == _HEADER_END:
                        past_header = True
                    continue
                m = _BODY.match(line)
                if m:
                    rows.append((int(m.group(1)), int(m.group(2)), m.group(3)))
    except OSError as exc:
        return [], str(exc)
    return rows, None


def describe_log(entry, tail=60):
    """Classify one log: how that process ended, what it was doing, and where.

    reason is one of:
      running   -- the writer process is still alive; this is a live session, not an exit
      clean     -- the client called ExitProcess (it CHOSE to go)
      crash     -- an unhandled exception reached the bridge's filter
      unloaded  -- the BRIDGE was ejected, not the client. The log stops because nothing
                   is recording any more; what the client did afterwards is not here
      vanished  -- the process is gone and the log has no epitaph. Nothing in the process
                   got to run, which is TerminateProcess from outside (a task kill, a
                   debugger, the OS), not anything the client decided
      unknown   -- the log could not be read
    """
    out = dict(entry)
    rows, error = _read_body(entry["path"])
    if error:
        out.update({"reason": "unknown", "detail": f"could not read the log: {error}"})
        return out

    start_tick = entry.get("start_tick")
    started = entry.get("started_epoch")

    def when(tick):
        """Wall-clock seconds for a body line's tick, or None."""
        if start_tick is None or started is None:
            return None
        return started + (tick - start_tick) / 1000.0

    display = rows[-tail:] if tail else rows
    out["lines"] = [f"{t} {tid} {text}" for t, tid, text in display]
    out["line_count"] = len(rows)
    out["last_line_epoch"] = when(rows[-1][0]) if rows else None

    exit_row = next((r for r in reversed(rows) if r[2].startswith(EXIT_TAG)), None)
    state_row = next((r for r in reversed(rows) if _STATE.match(r[2])), None)
    dump_row = next((r for r in reversed(rows) if _MINIDUMP.match(r[2])), None)

    if state_row:
        m = _STATE.match(state_row[2])
        out["state"] = m.group(2)
        phase = _PHASE_IN_STATE.search(m.group(2))
        out["phase"] = phase.group(1) if phase else None
    if dump_row:
        dump = _MINIDUMP.match(dump_row[2]).group(1).strip()
        out["minidump"] = dump if dump != "(none)" else None

    identity = _writer_identity(entry)
    out["writer_identity"] = identity

    if exit_row:
        m = _EXIT.match(exit_row[2])
        out["reason"] = m.group(1) if m else "unknown"
        out["detail"] = m.group(2) if m else exit_row[2]
        out["exit_epoch"] = when(exit_row[0])
        if out["reason"] == "unloaded" and identity == "live":
            out["detail"] += " -- that client process is STILL RUNNING; rebuild_bridge or " \
                             "reinject to start recording it again"
        return out

    if identity in ("live", "unverified"):
        out["reason"] = "running"
        out["detail"] = ("the client that wrote this log is still alive"
                         + (" (its identity could not be confirmed, so this rests on the "
                            "pid alone)" if identity == "unverified" else ""))
        return out

    out["reason"] = "vanished"
    out["exit_epoch"] = out["last_line_epoch"]
    out["detail"] = ("neither exit path ran -- no DLL_PROCESS_DETACH and no unhandled "
                     "exception, so nothing in the process got to react. The log's last "
                     "line bounds how recently the loop was alive.")
    return out


def _ago(epoch):
    if not epoch:
        return "unknown"
    seconds = max(0, int(time.time() - epoch))
    if seconds < 90:
        return f"{seconds}s ago"
    if seconds < 5400:
        return f"{seconds // 60}m {seconds % 60}s ago"
    return f"{seconds // 3600}h {(seconds % 3600) // 60}m ago"


def _stamp(epoch):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(epoch)) if epoch else "unknown"


_HEADLINE = {
    "clean": "the client called ExitProcess -- it chose to exit",
    "crash": "the client crashed",
    "unloaded": "the BRIDGE was ejected -- this is not a client exit",
    "vanished": "the client was terminated from outside",
    "running": "still running (no exit recorded)",
    "unknown": "undetermined",
}


def issue_markdown(report, tail=40):
    """The report as a block to paste into a GitHub issue. Everything a reader needs to
    act without the machine that produced it."""
    lines = report.get("lines") or []
    body = [
        "### acclient exit report",
        "",
        f"- **Outcome:** {_HEADLINE.get(report.get('reason'), 'undetermined')}"
        f" -- {report.get('detail', '')}",
        f"- **When:** {_stamp(report.get('exit_epoch') or report.get('last_line_epoch'))}"
        f" ({_ago(report.get('exit_epoch') or report.get('last_line_epoch'))})",
        f"- **Client pid:** {report.get('pid')}",
        f"- **Bridge protocol:** v{report.get('protocol')}",
    ]
    if report.get("env"):
        body.append(f"- **Render-policy environment:** `{report['env']}`")
    if report.get("phase"):
        body.append(f"- **Bridge phase at exit:** `{report['phase']}`")
    if report.get("state"):
        body.append(f"- **Last published state:** `{report['state']}`")
    if report.get("minidump"):
        body.append(f"- **Minidump:** `{report['minidump']}`")
    body.append(f"- **Log:** `{report.get('path')}`")
    body += [
        "",
        f"<details><summary>Last {min(tail, len(lines))} log lines</summary>",
        "",
        "```",
    ]
    body += lines[-tail:]
    body += ["```", "", "</details>"]
    return "\n".join(body)


def exit_report_logic(pid=None, tail=60):
    """The newest bridge log (or the one for `pid`), classified, plus issue markdown.

    This is what to reach for after 'the client is just gone': it answers which of the
    three ways it went, from an artifact that survived the process."""
    logs = list_logs()
    if not logs:
        return {"ok": False, "log_dir": log_dir(),
                "error": "no bridge diagnostic logs found -- the client has not run with "
                         "a bridge new enough to write them, or ~/.mattekar/logs was cleared"}
    if pid is not None:
        logs = [e for e in logs if e.get("pid") == int(pid)]
        if not logs:
            return {"ok": False, "log_dir": log_dir(),
                    "error": f"no bridge log for pid {pid}"}
    report = describe_log(logs[0], tail=tail)
    report["ok"] = True
    report["log_dir"] = log_dir()
    report["issue_markdown"] = issue_markdown(report)
    return report


def last_exit_summary():
    """One compact dict for preflight/client_status, or None when there is nothing to
    say. Deliberately omits the log body: the callers are status views, and the full
    text is one read_exit_report away."""
    logs = list_logs(limit=1)
    if not logs:
        return None
    report = describe_log(logs[0], tail=8)
    if report.get("reason") == "running":
        return None
    epoch = report.get("exit_epoch") or report.get("last_line_epoch")
    return {
        "reason": report.get("reason"),
        "detail": report.get("detail"),
        "pid": report.get("pid"),
        "phase": report.get("phase"),
        "state": report.get("state"),
        "when": _stamp(epoch),
        "ago": _ago(epoch),
        "minidump": report.get("minidump"),
        "log": report.get("path"),
    }
