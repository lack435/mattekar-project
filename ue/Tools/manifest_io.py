"""Atomic manifest writes and fail-loud manifest reads for the UE importers.

Two failure modes this exists to close, both found while planning the ADR 0004
first-install speedup (docs/asset-pipeline.md):

1. TORN WRITES. Every importer checkpoints its progress into JSON manifests after
   each chunk, precisely so a killed run keeps its work. But a plain
   `json.dump(m, open(path, "w"))` truncates the old file first and then streams
   the new one, so a kill mid-write leaves a prefix -- the checkpoint that exists
   to survive a kill is itself what a kill destroys. Writing a temp file in the
   destination directory and `os.replace`-ing it means a reader only ever sees
   fully-old or fully-new content.

2. SILENTLY SWALLOWED READS. `import_assets.load_map` and `import_gfx.load_json`
   caught every read error and returned an EMPTY map. Every incremental skip is
   gated on "is this id already in the map", so an unreadable manifest did not
   fail -- it silently re-imported the entire family, discarding hours of work
   with no diagnostic. Absent and unreadable are different states: absent is the
   ordinary first run, unreadable means something is wrong and the operator has to
   be told.

This module is the implementation shared by shard_manifest.py and the static/GFX
importers.

BYTE-FORMAT NOTE. `write_json_atomic` takes explicit indent/encoding/newline so
each call site reproduces exactly the bytes it wrote before. That is deliberate:
the runtime manifests are staged into pakchunk1 as UFS files, so normalizing their
format would change that chunk's SHA-256 and invalidate every recorded
determinism baseline. This module changes WHEN bytes land, never WHAT they are.
Format normalization, if wanted, is a separate deliberate change that carries its
own hash rebaseline.

DURABILITY NOTE, stated precisely rather than absolutely. `os.replace` publishes
atomically WHEN IT SUCCEEDS -- on Windows it can still fail outright, for example
on a sharing violation while another handle holds the destination -- and it
provides no power-loss durability at all. There is deliberately no `fsync`: the
failure this module addresses is a killed process, where the OS already holds the
written data, and `fsync` would buy only power-loss protection at real cost, since
the skeletal manifest is tens of MiB and checkpointed per chunk. A failed replace
raises, leaving the previous manifest intact, which is the outcome that matters.

Kept free of `import unreal` so it is directly testable outside the editor.
"""

import ctypes
import json
import os
import time
import uuid

if os.name == "nt":
    from ctypes import wintypes

# Distinctive so a stranded temp is identifiable as ours and sweepable. This matters
# more than it looks: ue/Config/DefaultGame.ini stages the whole manifests directory
# into pakchunk1 with
#   +DirectoriesToAlwaysStageAsUFS=(Path="AcAssets/manifests")
# so a temp file left beside a manifest by a HARD kill (taskkill /f, which no Python
# cleanup can catch) would be packaged into the chunk players receive AND would change
# that chunk's SHA-256, breaking the byte-identical determinism ADR 0004 relies on.
_TEMP_SUFFIX = ".mattekar-tmp"

# Windows: os.replace (MoveFileEx REPLACE_EXISTING) intermittently fails with PermissionError
# (ERROR_ACCESS_DENIED 5 / ERROR_SHARING_VIOLATION 32) when ANOTHER process momentarily holds the
# destination open without FILE_SHARE_DELETE -- a file watcher (IDE/language server) or the Windows
# Search indexer opening the freshly-written JSON between our write and our replace. Confirmed by
# reproduction: with a concurrent reader, ~93% of replaces hit ACCESS_DENIED; with none, 0/800.
# (This is NOT antivirus -- it reproduces with Defender exclusions in place, and the holder is the
# indexer/watcher, whose scope is separate from Defender's.) The handle is transient, so retry the
# replace with backoff before giving up. POSIX rename is atomic and immune, so the retry never fires
# there (guarded on os.name) and a real POSIX permission error still raises immediately.
_REPLACE_RETRY_DELAYS = (0.02, 0.05, 0.1, 0.2, 0.4, 0.8, 1.6)  # ~3.2s total across 7 retries

# Enough to ask "is this process still running": QUERY_LIMITED_INFORMATION is the
# least privilege that opens a process this one did not spawn, and SYNCHRONIZE is
# what permits waiting on the handle -- which is the part that actually answers the
# question (see _owner_is_alive).
_PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
_SYNCHRONIZE = 0x00100000
_WAIT_OBJECT_0 = 0x00000000
# OpenProcess reports a nonexistent pid as INVALID_PARAMETER and a live but
# protected one as ACCESS_DENIED. Only the first means dead.
_ERROR_INVALID_PARAMETER = 87

# Directories already swept in this process, so the sweep costs one listdir per
# directory rather than one per checkpoint write.
_swept_directories = set()


def _owner_is_alive(pid):
    """True when a process with this pid currently exists.

    Implemented on BOTH platforms rather than Windows-only. An earlier version
    returned True everywhere else, reasoning that a platform it could not
    interrogate should never have its temps deleted -- but that quietly turned the
    sweep into a no-op off Windows, which CI (Linux) caught only because three
    tests expected a file to be removed. A guard that silently does nothing is
    worse than one that is absent, because it still reads as protection.

    Errors resolve to "alive", which is the conservative direction: the cost is a
    temp kept until the fail-closed pre-cook check reports it, versus deleting a
    live worker's in-flight file.
    """
    if pid is None or pid <= 0:
        return False
    if os.name == "nt":
        try:
            # use_last_error is required: without it GetLastError cannot be read
            # back reliably, and the whole distinction below depends on WHY
            # OpenProcess failed. Signatures are declared because HANDLE is a
            # pointer -- left to ctypes' default int return, a handle above 2**31
            # is truncated.
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL,
                                             wintypes.DWORD]
            kernel32.OpenProcess.restype = wintypes.HANDLE
            kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
            kernel32.WaitForSingleObject.restype = wintypes.DWORD
            kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
            handle = kernel32.OpenProcess(
                _PROCESS_QUERY_LIMITED_INFORMATION | _SYNCHRONIZE, False, pid)
        except (AttributeError, OSError, TypeError, ValueError):
            return True
        if not handle:
            # A NULL handle is NOT proof of death. ERROR_INVALID_PARAMETER is the
            # code for "no such pid"; ERROR_ACCESS_DENIED means the process exists
            # and is simply protected from us. Reporting the latter as dead would
            # delete a LIVE worker's in-flight temp, so only the former counts.
            return ctypes.get_last_error() != _ERROR_INVALID_PARAMETER
        # OpenProcess SUCCEEDING is not proof of life either. A terminated process
        # whose handle is still held by somebody (Python's Popen holds one until it
        # is collected) leaves an openable process object behind, so an exited
        # worker would read as alive and its temp would never be swept. Waiting on
        # the handle answers it: signaled means exited. GetExitCodeProcess was the
        # other candidate and was rejected because STILL_ACTIVE (259) is a value a
        # process can legitimately exit WITH.
        try:
            wait = kernel32.WaitForSingleObject(handle, 0)
        finally:
            kernel32.CloseHandle(handle)
        # Only an explicitly signaled handle means terminated. WAIT_TIMEOUT means
        # running, and WAIT_FAILED means the question was not answered -- which
        # resolves to alive, like every other probe failure here.
        return wait != _WAIT_OBJECT_0
    # POSIX: signal 0 performs the permission and existence checks without
    # delivering anything. ProcessLookupError means gone; PermissionError means it
    # exists and belongs to somebody else, which still counts as alive.
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    except OSError:
        return True
    return True


def _temp_owner_pid(name):
    """Recover the writing process's pid from a temp filename, or None."""
    parts = name[:-len(_TEMP_SUFFIX)].rsplit(".", 2)
    if len(parts) < 2:
        return None
    try:
        return int(parts[-2])
    except ValueError:
        return None


class ManifestReadError(RuntimeError):
    """A manifest exists on disk but cannot be read as the JSON it should be."""


def file_is_absent(path):
    """True only when the path genuinely does not exist.

    NOT `os.path.exists`, which Python documents as returning False when the path
    exists but cannot be stat-ed -- a permissions problem, for instance. Every
    "absent means first run" decision in this module hangs off this answer, so a
    False that actually meant "could not look" would turn an unreadable file into a
    silently skipped one: the precise failure this module exists to prevent, coming
    back through the existence check rather than the read.
    """
    try:
        os.stat(path)
    except FileNotFoundError:
        return True
    except OSError as exc:
        raise ManifestReadError(
            f"cannot determine whether {path} exists: {exc}. Refusing to treat it "
            f"as absent, because that would silently skip it.") from exc
    return False


def list_temp_files(directory):
    """Temp files this module owns that are currently present in `directory`.

    Only a MISSING directory counts as empty. Any other enumeration failure --
    a permission problem, a transient sharing error -- propagates, because callers
    use this to PROVE a staged directory is clean before cooking. Converting every
    OSError to [] would let that proof pass without having looked.
    """
    try:
        entries = os.listdir(directory)
    except FileNotFoundError:
        return []
    return [os.path.join(directory, name) for name in sorted(entries)
            if name.endswith(_TEMP_SUFFIX)]


def sweep_stale_temps(directory):
    """Remove temp files whose writing process is gone. Returns the count.

    OWNERSHIP, NOT AGE. An earlier design age-gated this: sharded static workers
    share a manifests directory, so an unconditional sweep could delete a live
    worker's in-flight temp and break its rename. But an age gate is both unsound
    and insufficient:

    - unsound, because it only makes that race improbable, not impossible; and
    - insufficient, because it defeats cleanup exactly when cleanup is needed --
      a run killed at T and recovered at T+5min leaves a temp too young to sweep,
      which the next cook would then package into the chunk players download.

    Embedding the writer's pid in the temp name replaces a probabilistic guess with
    a fact: a temp whose owner is still running is never touched, and a temp whose
    owner is gone is always removed, however recently it was written. It also
    removes all clock arithmetic -- a file's mtime can land microseconds ahead of a
    later time.time() reading, which made the previous "unconditional" sweep
    intermittently keep the very file it was asked to remove.

    Residual, accepted: if the OS recycles a dead writer's pid onto an unrelated
    live process, that one temp is kept. The fail-closed pre-cook check in
    tools/make_content_pack.py then catches it rather than shipping it.
    """
    removed = 0
    for candidate in list_temp_files(directory):
        pid = _temp_owner_pid(os.path.basename(candidate))
        # This process counts as a live owner like any other. A failed write already
        # removes its own temp, so a surviving one under our pid is in flight -- on
        # another thread, or the write that triggered this very sweep.
        if pid is not None and _owner_is_alive(pid):
            continue
        try:
            os.remove(candidate)
            removed += 1
        except OSError:
            pass
    return removed


def write_json_atomic(path, data, indent=None, encoding=None, newline=None,
                      trailing_newline=False, sort_keys=False, allow_nan=True):
    """Serialize `data` to `path` so a reader sees only the old or the new content.

    The temp file is created in the destination directory, because `os.replace` is
    atomic only within one filesystem, and carries a uuid suffix so two writers of
    the same manifest cannot collide on the temp name. `indent=None` selects the
    compact separator form the large skeletal manifest uses; every other caller
    passes its existing indent. `encoding=None` and `newline=None` reproduce
    Python's text-mode defaults, which is what the callers that did not name them
    were already getting. `sort_keys` and `allow_nan` default to json.dump's own
    behavior, so existing callers are unchanged; deterministic strict-report
    writers can opt in without bypassing atomic publication.
    """
    directory = os.path.dirname(path)
    if directory:
        os.makedirs(directory, exist_ok=True)
        if directory not in _swept_directories:
            _swept_directories.add(directory)
            sweep_stale_temps(directory)
    temp = f"{path}.{os.getpid()}.{uuid.uuid4().hex}{_TEMP_SUFFIX}"
    try:
        with open(temp, "w", encoding=encoding, newline=newline) as fh:
            if indent is None:
                json.dump(data, fh, separators=(",", ":"), sort_keys=sort_keys,
                          allow_nan=allow_nan)
            else:
                json.dump(data, fh, indent=indent, sort_keys=sort_keys,
                          allow_nan=allow_nan)
            if trailing_newline:
                fh.write("\n")
        # Retry the replace against a transient watcher/indexer handle on the destination (see
        # _REPLACE_RETRY_DELAYS). On the final attempt, or on any non-Windows PermissionError, the
        # error propagates to the cleanup below.
        for attempt in range(len(_REPLACE_RETRY_DELAYS) + 1):
            try:
                os.replace(temp, path)
                break
            except PermissionError:
                if os.name != "nt" or attempt == len(_REPLACE_RETRY_DELAYS):
                    raise
                time.sleep(_REPLACE_RETRY_DELAYS[attempt])
    except BaseException:
        # Includes KeyboardInterrupt/SystemExit: a killed run must not strand temp
        # files next to the manifests, or the next run's directory listing is dirty.
        try:
            os.remove(temp)
        except OSError:
            pass
        raise


# Deleting a file the importer REGENERATES is a valid remedy; deleting a datpipe
# source export is not -- the next run would treat it as absent and quietly proceed
# with missing palette/slot/default data, which is the very failure this helper
# exists to stop. Callers reading source exports must pass SOURCE_EXPORT_REMEDY.
GENERATED_REMEDY = ("The incremental state is unusable. Delete the file to force a "
                    "clean rebuild of that family, or restore it from a backup.")
SOURCE_EXPORT_REMEDY = ("This is a datpipe export, not a generated manifest. Re-run "
                        "the export that produces it. Do NOT simply delete it: the "
                        "next run would treat it as absent and continue with missing "
                        "data instead of failing.")


def read_json_section(value, key, path, description=None, remedy=GENERATED_REMEDY,
                      required=True):
    """Return `value[key]` as a mapping, distinguishing THREE states, not two.

    `expect=dict` on the whole document only validates the ROOT. Every real caller
    then indexes a nested section -- `.get("assets")`, `.get("gfx")`,
    `.get("setups")` -- so a document like `{"gfx": []}` parses fine, passes the
    root check, and degrades to an empty mapping downstream: a silent full
    re-import, or an import that proceeds with missing metadata.

    The three states:

    - the FILE does not exist: an ordinary first run (or an absent optional
      export). Returns an empty mapping, quietly.
    - the file exists but the required section is MISSING: not a first run. Some
      earlier step produced a document without the data it is defined to carry, so
      this raises rather than pretending the import had nothing to do. Pass
      `required=False` for a section that is genuinely optional.
    - the section is present but WRONG-SHAPED: always raises.

    Collapsing the first two -- which an earlier version did -- is what let an
    existing-but-sectionless manifest read as "nothing imported yet".
    """
    label = description or os.path.basename(path)
    if key not in value:
        if not required or file_is_absent(path):
            return {}
        raise ManifestReadError(
            f"{label} at {path} exists but has no '{key}' section. That is not an "
            f"empty first run: something produced a document without the data it "
            f"must carry. {remedy}")
    section = value[key]
    if not isinstance(section, dict):
        raise ManifestReadError(
            f"{label} at {path} has a '{key}' section that is a "
            f"{type(section).__name__}, not a JSON object. {remedy}")
    return section


def read_json_manifest(path, default=None, description=None, expect=None,
                       remedy=GENERATED_REMEDY):
    """Parse `path`, returning `default` when it does not exist.

    Raises `ManifestReadError` when the file EXISTS but cannot be parsed, or when
    `expect` is given and the parsed value is not that type. Never conflates the
    two states: a missing file is an ordinary first run, while an unreadable one
    means the state is gone and the operator must know, rather than silently
    paying a full re-import or continuing with missing data.

    `remedy` is caller-supplied because the correct action differs by file: see
    GENERATED_REMEDY and SOURCE_EXPORT_REMEDY.

    Read as UTF-8 explicitly rather than at the locale default. These files hold
    hex ids and ASCII object paths, and the repo is ASCII-only, so UTF-8 agrees
    byte for byte with the code page the older writers used.
    """
    if file_is_absent(path):
        return default
    label = description or os.path.basename(path)
    try:
        with open(path, "r", encoding="utf-8") as fh:
            value = json.load(fh)
    except (OSError, ValueError) as exc:
        raise ManifestReadError(f"cannot read {label} at {path}: {exc}. {remedy}") from exc
    if expect is not None and not isinstance(value, expect):
        raise ManifestReadError(
            f"{label} at {path} is not a JSON {expect.__name__}. {remedy}")
    return value
