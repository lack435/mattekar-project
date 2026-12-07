r"""Cold-DDC isolation + cross-process assertion for an instrumented Run A.

A run is only a valid COLD baseline if
every process in the pipeline -- static import, skeletal cohorts, GFX import, the
label commandlet, and the UAT cook -- shares ONE cold derived-data-cache identity.
A process that silently falls back to the warm default cache is indistinguishable
from a genuinely fast one, so the plan requires the run to PROVE shared identity and
fail fast on any mismatch, rather than assume it.

Mechanism (verified against engine/.../DerivedDataCache/Private/ZenCacheStore.cpp and
a live probe):

  Passing `-ddc=(ZenLocal(Sandbox=<name>))` makes UE launch a SEPARATE local Zen
  instance whose on-disk data dir is the default Zen data dir with `_<name>`
  appended (ZenCacheStore.cpp: `DataPath += "_"; DataPath += Sandbox`) on its own
  port (default+1). A brand-new sandbox name is therefore an EMPTY cache -- cold by
  construction, with no need for a Flush. The engine announces the data dir it
  opened in a single-quoted field:

    LogZenServiceInstance: ... data dir 'C:/.../Zen/Data_<name>', args '--port 8559
      --data-dir C:\...\Zen\Data_<name> ...'

  A process that ignored `-ddc=` instead opens the default `.../Zen/Data` (no
  `_<name>` suffix) on the default port.

The assertion decides SOLELY from that parsed `data dir '...'` field -- the data dir
the engine actually opened. It does NOT trust a bare `Data_<name>` substring: that
token also appears in the echoed `--data-dir` argument text, which proves the arg
was passed, not that the directory was opened. So a log that attempted the sandbox
but fell back to the default is caught (it opens the default dir), and the echoed
command line alone never passes.

This module is pure logic + filesystem stats (no UE, no subprocess) so it is unit
testable. It is only exercised on an opt-in cold run; when enabled it is a GATE and
fails CLOSED (the caller aborts the run) -- unlike the fail-open instrumentation
around it, a cache identity it cannot prove is exactly the thing that must stop a
two-hour baseline.
"""
import os
import re

# A sandbox name is appended to a filesystem path by the engine and must be a plain
# token; the existing skeletal cold path sanitizes to alphanumerics the same way.
_SANDBOX_RE = re.compile(r"^[A-Za-z0-9]+$")

# LogZenServiceInstance announces the data dir it OPENED in single quotes, e.g.
#   ... working dir '...', data dir 'C:/.../Zen/Data_AcRunA...', args '--port 8559 ...'
# The " '" delimiters and the literal "data dir " (space, not the "--data-dir" hyphen
# form that also appears in the args text) pin this to the authoritative field.
_ZEN_DATADIR_RE = re.compile(r"(?<![-\w])data dir '([^']+)'")
# The port a server actually came up on (its "status: OK" line) -- the EFFECTIVE
# port, which UE may pick differently from the requested one when it is taken. The
# DDC is tied to whichever server's OK line precedes the DerivedDataCache
# confirmation, and each launch's data dir is bound to its OWN effective port, so a
# failed sandbox launch that falls back to an already-running default server is
# attributed to the default (correctly), not the stale sandbox launch.
_ZEN_OK_PORT_RE = re.compile(r"HTTP service at http://\[::1\]:(\d+)")


def sanitize_sandbox(text):
    """Reduce arbitrary text (a run timestamp, a nonce) to a valid sandbox token."""
    return "".join(ch for ch in (text or "") if ch.isalnum())


def sandbox_name(stamp, nonce=None, prefix="AcRunA"):
    """Mint a per-run sandbox name. Alphanumeric so the engine can append it to the
    Zen data-dir path; a fresh name guarantees an empty (cold) cache. The optional
    nonce (a PID + uuid fragment) keeps concurrent runs or an immediate retry from
    colliding on -- and silently reusing -- a populated sandbox dir."""
    name = prefix + sanitize_sandbox(stamp) + (sanitize_sandbox(nonce) if nonce else "")
    if not is_valid_sandbox(name):
        raise ValueError(f"cannot mint a valid sandbox name from {stamp!r}/{nonce!r}")
    return name


def is_valid_sandbox(name):
    return bool(name) and _SANDBOX_RE.match(name) is not None


def ddc_arg(sandbox):
    """The `-ddc=` argument that selects a unique cold Zen sandbox. Accepted verbatim
    by the editor commandlets AND (proven) by cmd/RunUAT.bat -> UAT -> the cook
    commandlet, so the same token threads through every process."""
    if not is_valid_sandbox(sandbox):
        raise ValueError(f"invalid sandbox name: {sandbox!r}")
    return f"-ddc=(ZenLocal(Sandbox={sandbox}))"


_DDC_SANDBOX_ARG_RE = re.compile(r"^-ddc=\(ZenLocal\(Sandbox=([^)]+)\)\)$", re.IGNORECASE)


def sandbox_from_ddc_arg(arg):
    """Extract X from a `-ddc=(ZenLocal(Sandbox=X))` argument, or None if `arg` is not that shape or
    X is not a valid sandbox token. Lets a consumer that is HANDED the pipeline's shared sandbox arg
    (rather than minting its own from `-ddc=Cold`) recover the sandbox name to verify against."""
    match = _DDC_SANDBOX_ARG_RE.match(arg or "")
    return match.group(1) if match and is_valid_sandbox(match.group(1)) else None


def data_token(sandbox):
    """The on-disk data-dir basename the engine writes for this sandbox."""
    return "Data_" + sandbox


def zen_data_root():
    """The default local Zen data dir (a sandbox's dir is this + `_<name>`).

    `AC_ZEN_DATA_ROOT` overrides for a relocated store; otherwise the documented
    default under LOCALAPPDATA. Returns None when it cannot be resolved, in which
    case the caller relies on the log-reported path instead of an assumed one."""
    override = os.environ.get("AC_ZEN_DATA_ROOT")
    if override:
        # The engine NormalizeDirectoryName()s the root before appending `_<sandbox>`,
        # so strip any trailing separator or a configured `Data/` would become
        # `Data/_<sandbox>` and the filesystem checks would inspect the wrong dir.
        return _norm(override)
    base = os.environ.get("LOCALAPPDATA")
    if not base:
        return None
    return _norm(os.path.join(base, "UnrealEngine", "Common", "Zen", "Data"))


def expected_sandbox_dir(sandbox):
    """Where `Data_<sandbox>` will live, from the default Zen root, or None."""
    root = zen_data_root()
    return (root + "_" + sandbox) if root else None


def _norm(path):
    """Forward-slash, no trailing separator. Windows paths are compared case-
    insensitively separately; this only canonicalizes shape."""
    return path.replace("\\", "/").rstrip("/")


def _basename(path):
    return os.path.basename(_norm(path))


def resolved_data_dirs(log_text):
    """Every Zen data dir the log announces it OPENED (the single-quoted field).
    NOTE: a process can open MORE than one -- notably the cook opens a second Zen
    instance for its cooked-output store. Use ddc_data_dir() to get the one the
    DERIVED DATA CACHE actually used; this raw list is a lower-level helper."""
    return [d.replace("\\", "/") for d in _ZEN_DATADIR_RE.findall(log_text or "")]


def ddc_endpoint(log_text):
    """Return ``(ddc_data_dir_or_None, ddc_port_or_None)`` for the DERIVED DATA CACHE.

    A process may open several Zen data dirs; the cook in particular opens a separate
    instance for its cooked-OUTPUT store (the default `.../Zen/Data`), which is NOT a
    cache and must not be read as a warm DDC. So the DDC is tied to the Zen server
    whose ``status: OK`` line most recently PRECEDES the
    ``LogDerivedDataCache: ... ZenLocal: Using ZenServer`` confirmation, identified by
    its PORT. Keying on the confirmed server's port (not merely the last launch line)
    is robust to a sandbox launch that FAILS and falls back to an already-running
    default server: the fallback server's OK line -- not the stale sandbox launch --
    decides the port.

    The data dir is returned only when THIS log launched that port's server. A
    process that merely CONNECTS to an already-running server (a later skeletal cohort
    worker joining the launcher's sandbox, or a warm process joining the default) logs
    no data-dir launch of its own, so it yields ``(None, port)`` -- the port still lets
    the caller tell a sandbox connector from a default (warm) one.

    A launch's data dir is bound to the EFFECTIVE port from the launch's OWN following
    `status: OK` line (UE may pick an effective port different from the requested one).
    A `Found existing instance` line means a pre-existing server is being used, so any
    pending (as-yet-unconfirmed) launch is discarded -- this is what keeps a failed
    sandbox launch from being mis-bound to the default server it fell back to.
    """
    port_to_dir = {}
    pending_dir = None       # data dir of a launch whose own OK line we have not hit yet
    last_ok_port = None
    for line in (log_text or "").splitlines():
        if "LogZenServiceInstance" in line:
            if "Found existing instance" in line:
                pending_dir = None
                continue
            dm = _ZEN_DATADIR_RE.search(line)
            if dm:
                pending_dir = _norm(dm.group(1))
                continue
            okm = _ZEN_OK_PORT_RE.search(line)
            if okm and "status: OK" in line:
                last_ok_port = okm.group(1)
                if pending_dir is not None:
                    port_to_dir[last_ok_port] = pending_dir   # bind to the EFFECTIVE port
                    pending_dir = None
        elif "LogDerivedDataCache" in line and "ZenLocal: Using ZenServer" in line:
            return (port_to_dir.get(last_ok_port), last_ok_port)
    return (None, None)


def ddc_data_dir(log_text):
    """The Zen data dir the DERIVED DATA CACHE opened, or None (see ddc_endpoint)."""
    return ddc_endpoint(log_text)[0]


def sandbox_dir_from_log(log_text, sandbox):
    """The full on-disk `Data_<sandbox>` path the engine's DDC opened, if it is the
    sandbox. Lets the caller locate the sandbox on disk without guessing the Zen root."""
    ddc = ddc_data_dir(log_text)
    return ddc if ddc and _basename(ddc).lower() == data_token(sandbox).lower() else None


class PhaseVerdict:
    """The cache-identity result for one pipeline phase."""

    def __init__(self, phase, ok, signal, detail, sandbox_dir=None):
        self.phase = phase
        self.ok = ok
        self.signal = signal      # evidence that decided it: log | filesystem | log+filesystem | none
        self.detail = detail      # human-readable reason, always set
        self.sandbox_dir = sandbox_dir

    def as_dict(self):
        return {"phase": self.phase, "ok": self.ok, "signal": self.signal,
                "detail": self.detail, "sandbox_dir": self.sandbox_dir}


def verify_from_logs(phase, sandbox, named_logs, expected_dir=None):
    """Verify a phase from its editor log(s), deciding ONLY from the FULL data-dir
    paths the engine reports opening.

    named_logs: list of (name, text). PASSES iff at least one log opened the sandbox
    data dir AND every opened data dir is that SAME sandbox path. Matching on the full
    path (not just the `Data_<sandbox>` basename) means a different Zen root with a
    coincident basename -- `C:/Zen/Data_X` vs `D:/Other/Data_X` -- is a separate cache
    and fails. Because the run's sandbox name is freshly minted, the first process to
    touch it MUST launch it and log the sandbox data dir, so requiring positive
    sandbox evidence is satisfiable even across the concurrent skeletal workers, where
    later workers merely connect to the server the first one launched.

    expected_dir pins the required path once an earlier phase has had the engine
    report it (cross-phase consistency); pass None to bootstrap it from this phase and
    require only that this phase's logs agree among themselves.
    """
    token = data_token(sandbox).lower()
    exp = _norm(expected_dir).lower() if expected_dir else None
    endpoints = [(name, *ddc_endpoint(text)) for name, text in named_logs]

    # Pass 1: find the sandbox launcher(s) and the port(s) they opened it on.
    sandbox_paths = {}       # ci-path -> original-case path (one shared cache expected)
    sandbox_ports = set()
    foreign = []             # (log_name, DDC dir) -- launched a warm/foreign data dir
    for name, ddir, port in endpoints:
        if ddir is None:
            continue
        if _basename(ddir).lower() == token and (exp is None or ddir.lower() == exp):
            sandbox_paths[ddir.lower()] = ddir
            if port is not None:
                sandbox_ports.add(port)
        else:
            foreign.append((name, ddir))

    if foreign:
        who = "; ".join(f"{n}: {d}" for n, d in foreign)
        return PhaseVerdict(phase, False, "log",
                            f"a process's DDC opened a NON-sandbox data dir ({who}) -- "
                            f"it went warm (or a foreign cache) instead of the cold "
                            f"sandbox {sandbox}",
                            sandbox_dir=next(iter(sandbox_paths.values()), None))
    if len(sandbox_paths) > 1:
        return PhaseVerdict(phase, False, "log",
                            f"processes opened DIFFERENT sandbox data dirs "
                            f"({', '.join(sorted(sandbox_paths.values()))}) -- not one "
                            f"shared cold cache")
    if not sandbox_paths:
        return PhaseVerdict(phase, False, "none",
                            f"no process launched the cold sandbox {sandbox} in the "
                            f"phase log(s) -- cannot prove the cold cache was used (a "
                            f"process that silently connected to the warm default "
                            f"would look like this)")

    # Pass 2: fail CLOSED on any NON-launcher log that is not a proven sandbox-port
    # connector. This catches a warm worker that joined the default server (port not
    # the sandbox's) AND one whose DDC server could not be identified at all (no port),
    # so unverifiable evidence never passes in a multi-process phase.
    bad = []
    for name, ddir, port in endpoints:
        if ddir is not None:
            continue                          # a launcher (sandbox -- foreign already failed)
        if port is None:
            bad.append((name, "no identifiable DDC server"))
        elif port not in sandbox_ports:
            bad.append((name, f"joined port {port}, not the sandbox's "
                              f"{', '.join(sorted(sandbox_ports))}"))
    if bad:
        who = "; ".join(f"{n}: {why}" for n, why in bad)
        return PhaseVerdict(phase, False, "log",
                            f"a process's DDC was not the cold sandbox {sandbox} ({who})",
                            sandbox_dir=next(iter(sandbox_paths.values())))

    only = next(iter(sandbox_paths.values()))
    connectors = sum(1 for _n, ddir, _p in endpoints if ddir is None)
    return PhaseVerdict(phase, True, "log",
                        f"the engine opened the cold sandbox data dir {only}"
                        + (f" ({connectors} connector(s) joined it)" if connectors else ""),
                        sandbox_dir=only)


def dir_stats(path):
    """(file_count, total_bytes) under `path`, best-effort. A missing dir is (0, 0);
    unreadable entries are skipped. Used for a pre/post snapshot so a phase is proven
    to have WRITTEN the sandbox during its own window, not merely that the sandbox is
    non-empty (which the preceding phase already made true)."""
    count = 0
    total = 0
    if path and os.path.isdir(path):
        for root, _dirs, files in os.walk(path):
            for fn in files:
                try:
                    total += os.path.getsize(os.path.join(root, fn))
                    count += 1
                except OSError:
                    continue
    return (count, total)


def stats_grew(before, after):
    """True if the sandbox gained files or bytes between the two snapshots."""
    return after[0] > before[0] or after[1] > before[1]


def verify_by_write(phase, sandbox, sandbox_dir, before_stats):
    """Prove a phase WROTE the sandbox during its window, from a pre/post snapshot.
    Used to corroborate the concurrent skeletal workers (and as the cook fallback):
    a process that went warm would have grown the DEFAULT cache instead, leaving the
    sandbox dir unchanged for this phase's window."""
    if not sandbox_dir:
        return PhaseVerdict(phase, False, "none",
                            "sandbox data dir was never resolved; cannot check writes")
    after = dir_stats(sandbox_dir)
    if stats_grew(before_stats, after):
        return PhaseVerdict(phase, True, "filesystem",
                            f"the cold sandbox {os.path.basename(sandbox_dir)} grew "
                            f"during the phase ({before_stats[0]}->{after[0]} files, "
                            f"{before_stats[1]}->{after[1]} bytes)",
                            sandbox_dir=sandbox_dir)
    return PhaseVerdict(phase, False, "filesystem",
                        f"the cold sandbox {sandbox_dir} did NOT grow during the phase "
                        f"(still {after[0]} files, {after[1]} bytes) -- the process "
                        f"likely used the warm default cache", sandbox_dir=sandbox_dir)
