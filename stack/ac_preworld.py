#!/usr/bin/env python3
"""Pre-world (character list) mailbox operations for the AC bridge MCP server.

Split out of ac_mcp_server.py; no behavior change. Holds the ADR 0020 pre-world
write-view plumbing plus the acknowledge / creation / delete / enter operation
logic. Imported by the ac_mcp_server facade, which re-exports these names."""
import ctypes
import math
import mmap
import os
import re
import struct
import sys
import time
from ctypes import wintypes

_MCP_DIR = os.path.dirname(os.path.abspath(__file__))
if _MCP_DIR not in sys.path:
    sys.path.insert(0, _MCP_DIR)

from protocol_layout import *
from win32_support import (
    _kernel32, _FILE_MAP_READ, _FILE_MAP_WRITE, _MUTEX_MODIFY_STATE,
    _SYNCHRONIZE, _WAIT_OBJECT_0, _WAIT_ABANDONED, _pid_alive,
    enumerate_state_sections, scan_shmem_versions)
from shared_state import SharedState, STATE
from audio_decode import _audio_next_mode_gen, _audio_control_certified


def _next_nonzero_u32(value):
    value = (int(value) + 1) & 0xFFFFFFFF
    return value if value else 1


def _preworld_mutex_name(section_name):
    """The input mutex beside `section_name`: same namespace, same instance suffix (#4238)."""
    scope = "Global" if section_name.startswith("Global\\") else "Local"
    instance = re.search(r"\.i\d+$", section_name)
    return f"{scope}\\AC1Bridge.InputMutex{instance.group(0) if instance else ''}"


def _open_preworld_write_view():
    """Attach read/write to the existing live section and its existing mutex."""
    if _kernel32 is None:
        raise OSError("pre-world writes require Windows")
    name, version = STATE._discover()
    if not name or version is None:
        raise FileNotFoundError(NAME)
    if version != LAYOUT_VERSION:
        raise ValueError(
            "pre-world mutations require the exact current protocol "
            f"v{LAYOUT_VERSION} (live v{version})")
    mapping = _kernel32.OpenFileMappingW(
        _FILE_MAP_READ | _FILE_MAP_WRITE, False, name)
    if not mapping:
        raise OSError(
            ctypes.get_last_error(), f"OpenFileMappingW failed for {name}")
    mutex = _kernel32.OpenMutexW(
        _SYNCHRONIZE | _MUTEX_MODIFY_STATE,
        False, _preworld_mutex_name(name))
    if not mutex:
        _kernel32.CloseHandle(mapping)
        raise OSError(
            ctypes.get_last_error(), "the bridge input mutex is unavailable")
    try:
        view = mmap.mmap(
            -1, TOTAL, tagname=name, access=mmap.ACCESS_WRITE)
    except Exception:
        _kernel32.CloseHandle(mutex)
        _kernel32.CloseHandle(mapping)
        raise
    return view, mutex, mapping, version


def _new_preworld_request_id():
    request_id = (
        time.time_ns() ^ (os.getpid() << 32)
    ) & 0xFFFFFFFFFFFFFFFF
    return request_id if request_id != 0 else 1


def _lock_preworld_mutex(mutex, timeout_ms=1000):
    outcome = _kernel32.WaitForSingleObject(mutex, int(timeout_ms))
    if outcome not in (_WAIT_OBJECT_0, _WAIT_ABANDONED):
        raise TimeoutError("the bridge input mutex remained busy")


def _close_preworld_write_view(view, mutex, mapping, locked):
    if locked:
        _kernel32.ReleaseMutex(mutex)
    view.close()
    _kernel32.CloseHandle(mutex)
    _kernel32.CloseHandle(mapping)


def _stable_preworld_snapshot(view):
    for _ in range(8):
        seq0 = struct.unpack_from("<I", view, PREWORLD_SNAPSHOT_OFF)[0]
        if not seq0 or seq0 & 1:
            continue
        snapshot = bytes(
            view[PREWORLD_SNAPSHOT_OFF:
                 PREWORLD_SNAPSHOT_OFF + PREWORLD_SNAPSHOT_SIZE])
        if (struct.unpack_from("<I", view, PREWORLD_SNAPSHOT_OFF)[0] == seq0 and
                struct.unpack_from("<I", snapshot, 0)[0] == seq0):
            return snapshot
    raise ValueError("the pre-world snapshot remained unpublished or write-locked")


def _prepare_echo_creation_request(view, request_id, requested_name):
    if not isinstance(requested_name, str):
        raise ValueError("requested_name is required for this operation")
    try:
        encoded_name = requested_name.encode("ascii")
    except UnicodeEncodeError as exc:
        raise ValueError("requested_name must be printable ASCII") from exc
    if (not encoded_name or len(encoded_name) >= 64 or
            any(value < 0x20 or value > 0x7E for value in encoded_name)):
        raise ValueError(
            "requested_name must contain 1-63 printable ASCII characters")

    for _ in range(8):
        seq0 = struct.unpack_from(
            "<I", view, PREWORLD_CREATION_STATE_OFF)[0]
        if not seq0 or seq0 & 1:
            continue
        state = bytes(
            view[PREWORLD_CREATION_STATE_OFF:
                 PREWORLD_CREATION_STATE_OFF + PREWORLD_CREATION_STATE_SIZE])
        if (struct.unpack_from(
                "<I", view, PREWORLD_CREATION_STATE_OFF)[0] == seq0 and
                struct.unpack_from("<I", state, 0)[0] == seq0):
            break
    else:
        raise ValueError(
            "the creation state remained unpublished or write-locked")

    state_header = struct.unpack_from("<32I", state, 0)
    required = 1 | 2 | 4
    if ((state_header[2] & required) != required or
            state_header[2] & ((1 << 3) | (1 << 4)) or
            state_header[1] != 1):
        raise ValueError("the client-authored creation state is not actionable")
    proposal = bytearray(
        state[PREWORLD_CREATION_STATE_HEADER_SIZE:
              PREWORLD_CREATION_STATE_HEADER_SIZE +
              PREWORLD_CREATION_PROPOSAL_SIZE])
    if struct.unpack_from("<II", proposal, 0) != (1, 0):
        raise ValueError("the client-authored creation proposal is malformed")
    proposal[652:716] = b"\0" * 64
    proposal[652:652 + len(encoded_name)] = encoded_name
    request = bytearray(PREWORLD_CREATION_REQUEST_SIZE)
    struct.pack_into(
        "<4I", request, 0, 1, request_id & 0xFFFFFFFF,
        request_id >> 32, 0)
    request[16:] = proposal
    return request


def _ack_preworld_result(published_seq, request_seq, request_id, terminal_state):
    view = mutex = mapping = None
    locked = False
    try:
        view, mutex, mapping, _ = _open_preworld_write_view()
        _lock_preworld_mutex(mutex)
        locked = True
        control = struct.unpack_from(
            "<8I", view, PREWORLD_RESULT_CONTROL_OFF)
        result = struct.unpack_from("<16I", view, PREWORLD_RESULT_OFF)
        matches = (
            control[0] != 0 and not control[0] & 1 and
            control[1] == 1 and control[2] & 1 and
            control[4] == published_seq and
            result[0] == published_seq and
            result[1] == request_seq and
            ((result[3] << 32) | result[2]) == request_id and
            result[9] == terminal_state)
        if not matches:
            return False
        mailbox = struct.unpack_from("<16I", view, PREWORLD_MAILBOX_OFF)
        if mailbox[3] != PREWORLD_EXTENSION_SCHEMA:
            return False
        if mailbox[2] != published_seq:
            struct.pack_into(
                "<I", view, PREWORLD_MAILBOX_OFF + 8, published_seq)
        return True
    finally:
        if view is not None:
            _close_preworld_write_view(
                view, mutex, mapping, locked)


def _preworld_terminal_is_stale(mailbox, control, result):
    """True when result_control retains a published terminal whose submitting
    bridge epoch is strictly older than the live one -- a dead-instance leftover.

    A client relaunch / bridge re-inject bumps result_control.bridge_epoch and
    re-advertises any unacknowledged terminal (dispatch_state DISPATCH_TERMINAL,
    see AcPreWorldRecoverRetainedTransport), but the retained result still
    carries the older submitted_bridge_epoch of the process that produced it. No
    one from that dead epoch will ever acknowledge it, so it would wedge the gate
    forever. See issue #1460. The mailbox must be a settled terminal
    (publish_seq == accepted_seq, dispatch_state == DISPATCH_TERMINAL): a live
    terminal (same epoch) or an operation still being accepted/dispatched is
    never treated as stale."""
    return bool(
        control[2] & 1 and control[1] == 1 and
        control[3] and result[4] and result[4] < control[3] and
        result[0] and control[4] == result[0] and
        mailbox[3] == PREWORLD_EXTENSION_SCHEMA and
        mailbox[0] == mailbox[1] and
        mailbox[11] == PREWORLD_DISPATCH_TERMINAL)


def _preworld_gate_ready(view, mailbox, control, result):
    """Evaluate the ADR 0020 submit gate, self-healing a stale cross-epoch
    terminal in place.

    Returns (ready, mailbox). When the mailbox holds a dead-epoch terminal (see
    _preworld_terminal_is_stale), acknowledge it (terminal_ack_seq =
    published_seq, exactly what acknowledge_pre_world_result writes) AND drop
    dispatch_state to DISPATCH_NONE, so a one-call launch_client no longer needs
    a human to clear it. Dropping dispatch_state is the write the caller's own
    request would make anyway (request payloads publish dispatch_state 0); it
    admits the fresh request now, and the bridge retires the acknowledged
    result_control on its next tick via the retired-for-pending path in
    AcPreWorldConsumeAcknowledgedResult. The mailbox is re-read after any heal
    and returned so the caller preserves the healed terminal_ack_seq in the
    request it publishes next. A live terminal or an in-flight operation is left
    untouched and still reports backpressure."""
    if _preworld_terminal_is_stale(mailbox, control, result):
        struct.pack_into("<I", view, PREWORLD_MAILBOX_OFF + 8, result[0])
        struct.pack_into(
            "<I", view, PREWORLD_MAILBOX_OFF + 44, PREWORLD_DISPATCH_NONE)
        mailbox = struct.unpack_from("<16I", view, PREWORLD_MAILBOX_OFF)
    prior_acknowledged = (
        mailbox[13] == 0 or
        (mailbox[2] != 0 and mailbox[2] == mailbox[13]))
    result_available = (
        not control[2] & 1 or
        (control[4] != 0 and control[4] == result[0] and
         mailbox[2] == result[0]))
    ready = (
        mailbox[0] == mailbox[1] and mailbox[11] == 0 and
        prior_acknowledged and result_available)
    return ready, mailbox


def acknowledge_preworld_result_logic(
        published_seq, request_seq, request_id, terminal_state):
    try:
        published_seq = int(published_seq)
        request_seq = int(request_seq)
        request_id = int(request_id)
        terminal_state = int(terminal_state)
    except (TypeError, ValueError):
        return {
            "acknowledged": False,
            "error": "result identity fields must be integers",
        }
    if (published_seq <= 0 or request_seq <= 0 or request_id <= 0 or
            terminal_state < 1 or terminal_state > 6):
        return {
            "acknowledged": False,
            "error": "result identity fields are outside the protocol range",
        }
    try:
        acknowledged = _ack_preworld_result(
            published_seq, request_seq, request_id, terminal_state)
    except (FileNotFoundError, OSError, TimeoutError, ValueError) as exc:
        return {
            "acknowledged": False,
            "error": str(exc),
        }
    return {
        "acknowledged": acknowledged,
        "error": None if acknowledged else (
            "the retained result no longer matches that exact identity"),
    }


def preworld_creation_operation_logic(
        operation, requested_name=None, confirm=False,
        timeout_seconds=30.0, acknowledge=True):
    """Publish one v50 creation request, wait without retrying, and reconcile."""
    operation_name = str(operation).strip().lower()
    operation_value = PREWORLD_OPERATION_NAMES.get(operation_name)
    if operation_value is None or operation_value < 4:
        return {
            "submitted": False,
            "error": (
                "operation must be begin_create, apply_proposal, randomize, "
                "submit_create, confirm_unused_attributes, or cancel_create"),
        }
    if (operation_value in PREWORLD_DESTRUCTIVE_CREATION_OPERATIONS and
            not confirm):
        return {
            "submitted": False,
            "error": (
                f"{operation_name} requires confirm=true because it can create "
                "and automatically enter a character"),
        }
    timeout_seconds = max(1.0, min(float(timeout_seconds), 140.0))
    request_id = _new_preworld_request_id()
    view = mutex = mapping = None
    locked = False
    request_seq = 0
    version = None
    try:
        view, mutex, mapping, version = _open_preworld_write_view()
        _lock_preworld_mutex(mutex)
        locked = True
        directory = struct.unpack_from(
            "<12I", view, PREWORLD_EXTENSION_OFF)
        if not (
                struct.unpack_from("<II", view, 0) == (MAGIC, version) and
                directory[0] == PREWORLD_EXTENSION_MAGIC and
                directory[1] == PREWORLD_EXTENSION_SCHEMA and
                directory[2] == PREWORLD_EXTENSION_SIZE and
                directory[3] != 0 and
                directory[4] == PREWORLD_EXTENSION_HEADER_SIZE and
                directory[5] == PREWORLD_SNAPSHOT_SIZE and
                directory[6] ==
                    PREWORLD_MAILBOX_OFF - PREWORLD_EXTENSION_OFF and
                directory[7] == PREWORLD_MAILBOX_SIZE and
                directory[8] ==
                    PREWORLD_RESULT_CONTROL_OFF - PREWORLD_EXTENSION_OFF and
                directory[9] == PREWORLD_RESULT_CONTROL_SIZE and
                directory[10] ==
                    PREWORLD_RESULT_OFF - PREWORLD_EXTENSION_OFF and
                directory[11] == PREWORLD_RESULT_SIZE):
            raise ValueError("the pre-world directory is not the v51 contract")

        snapshot = _stable_preworld_snapshot(view)
        header = struct.unpack_from("<24I", snapshot, 0)
        generation = (header[5] << 32) | header[4]
        required_snapshot_flags = 1 | 2
        expected_mode = 1 if operation_value == 4 else 2
        if (header[1] != 1 or
                (header[2] & required_snapshot_flags) !=
                    required_snapshot_flags or
                header[2] & ((1 << 2) | (1 << 3) | (1 << 4)) or
                header[3] != directory[3] or not generation or
                header[8] != expected_mode or
                not header[9] & (1 << 2)):
            raise ValueError(
                "the authoritative pre-world snapshot is not actionable "
                f"for {operation_name}")
        if operation_value == 4 and header[12] >= header[11]:
            raise ValueError("the authoritative roster is full")

        mailbox = struct.unpack_from("<16I", view, PREWORLD_MAILBOX_OFF)
        control = struct.unpack_from(
            "<8I", view, PREWORLD_RESULT_CONTROL_OFF)
        result = struct.unpack_from("<16I", view, PREWORLD_RESULT_OFF)
        ready, mailbox = _preworld_gate_ready(view, mailbox, control, result)
        if not ready:
            raise ValueError("the pre-world mailbox is busy or backpressured")

        if operation_value in PREWORLD_PROPOSAL_OPERATIONS:
            creation_request = _prepare_echo_creation_request(
                view, request_id, requested_name)
            view[
                PREWORLD_CREATION_REQUEST_OFF:
                PREWORLD_CREATION_REQUEST_OFF +
                PREWORLD_CREATION_REQUEST_SIZE] = creation_request

        request_seq = _next_nonzero_u32(mailbox[0])
        request_words = [
            mailbox[0], mailbox[1], mailbox[2],
            PREWORLD_EXTENSION_SCHEMA, directory[3],
            request_id & 0xFFFFFFFF, request_id >> 32,
            generation & 0xFFFFFFFF, generation >> 32,
            operation_value, 0, 0, 0, 0, 0, 0,
        ]
        struct.pack_into(
            "<16I", view, PREWORLD_MAILBOX_OFF, *request_words)
        struct.pack_into(
            "<I", view, PREWORLD_MAILBOX_OFF, request_seq)
    except (FileNotFoundError, OSError, TimeoutError, ValueError) as exc:
        return {
            "submitted": False,
            "error": str(exc),
        }
    finally:
        if view is not None:
            _close_preworld_write_view(
                view, mutex, mapping, locked)

    deadline = time.monotonic() + timeout_seconds
    last_result = None
    while time.monotonic() < deadline:
        try:
            candidate = STATE.preworld_result_status()
        except (OSError, ValueError):
            candidate = None
        if candidate:
            last_result = candidate
            if (candidate.get("published") and
                    candidate.get("request_seq") == request_seq and
                    candidate.get("request_id") == request_id and
                    candidate.get("operation") == operation_value):
                acknowledged = False
                if acknowledge and candidate.get("valid"):
                    acknowledged = _ack_preworld_result(
                        candidate["published_seq"], request_seq, request_id,
                        candidate["terminal_state"])
                try:
                    snapshot = STATE.preworld_status(PREWORLD_MAX_IDENTITIES)
                    creation = STATE.preworld_creation_status(128)
                except (OSError, ValueError):
                    snapshot = None
                    creation = None
                return {
                    "submitted": True,
                    "version": version,
                    "operation": operation_name,
                    "request_seq": request_seq,
                    "request_id": request_id,
                    "result": candidate,
                    "acknowledged": acknowledged,
                    "pre_world": snapshot,
                    "creation": creation,
                }
        time.sleep(0.05)
    return {
        "submitted": True,
        "version": version,
        "operation": operation_name,
        "request_seq": request_seq,
        "request_id": request_id,
        "indeterminate": True,
        "error": "no matching terminal arrived before the timeout; not retried",
        "last_result": last_result,
        "acknowledged": False,
    }


def preworld_delete_operation_logic(
        gid, confirmed_name, confirm=False,
        timeout_seconds=45.0, acknowledge=True):
    """Publish one exact-name-bound v51 soft-delete request without retrying."""
    if not confirm:
        return {
            "submitted": False,
            "error": (
                "delete requires confirm=true because it starts the "
                "server-authored soft-delete countdown"),
        }
    try:
        target_gid = int(gid, 0) if isinstance(gid, str) else int(gid)
    except (TypeError, ValueError):
        return {"submitted": False, "error": "gid must be a nonzero uint32"}
    if target_gid <= 0 or target_gid > 0xFFFFFFFF:
        return {"submitted": False, "error": "gid must be a nonzero uint32"}
    if not isinstance(confirmed_name, str):
        return {
            "submitted": False,
            "error": "confirmed_name must be the exact current display name",
        }
    try:
        encoded_name = confirmed_name.encode("ascii")
    except UnicodeEncodeError:
        return {
            "submitted": False,
            "error": "confirmed_name must contain printable ASCII",
        }
    if (not encoded_name or len(encoded_name) >= 64 or
            any(value < 0x20 or value > 0x7E for value in encoded_name)):
        return {
            "submitted": False,
            "error": (
                "confirmed_name must contain 1-63 printable ASCII characters"),
        }

    timeout_seconds = max(1.0, min(float(timeout_seconds), 140.0))
    request_id = _new_preworld_request_id()
    view = mutex = mapping = None
    locked = False
    request_seq = 0
    version = None
    try:
        view, mutex, mapping, version = _open_preworld_write_view()
        _lock_preworld_mutex(mutex)
        locked = True
        directory = struct.unpack_from(
            "<12I", view, PREWORLD_EXTENSION_OFF)
        if not (
                struct.unpack_from("<II", view, 0) == (MAGIC, version) and
                directory[0] == PREWORLD_EXTENSION_MAGIC and
                directory[1] == PREWORLD_EXTENSION_SCHEMA and
                directory[2] == PREWORLD_EXTENSION_SIZE and
                directory[3] != 0 and
                directory[4] == PREWORLD_EXTENSION_HEADER_SIZE and
                directory[5] == PREWORLD_SNAPSHOT_SIZE and
                directory[6] ==
                    PREWORLD_MAILBOX_OFF - PREWORLD_EXTENSION_OFF and
                directory[7] == PREWORLD_MAILBOX_SIZE and
                directory[8] ==
                    PREWORLD_RESULT_CONTROL_OFF - PREWORLD_EXTENSION_OFF and
                directory[9] == PREWORLD_RESULT_CONTROL_SIZE and
                directory[10] ==
                    PREWORLD_RESULT_OFF - PREWORLD_EXTENSION_OFF and
                directory[11] == PREWORLD_RESULT_SIZE):
            raise ValueError("the pre-world directory is not the v51 contract")

        snapshot = _stable_preworld_snapshot(view)
        header = struct.unpack_from("<24I", snapshot, 0)
        generation = (header[5] << 32) | header[4]
        required_flags = 1 | 2
        if (header[1] != 1 or
                (header[2] & required_flags) != required_flags or
                header[2] & ((1 << 2) | (1 << 3) | (1 << 4)) or
                header[3] != directory[3] or not generation or
                header[8] != 1 or
                not header[9] & (1 << 3) or
                header[14] > PREWORLD_MAX_IDENTITIES):
            raise ValueError(
                "the authoritative pre-world snapshot is not actionable "
                "for delete")

        matched = False
        for index in range(header[14]):
            off = 96 + index * PREWORLD_IDENTITY_SIZE
            identity = struct.unpack_from("<8I", snapshot, off)
            if identity[0] != target_gid:
                continue
            display_bytes = snapshot[off + 96:off + 160]
            if b"\0" not in display_bytes:
                raise ValueError(
                    "the authoritative display name is not terminated")
            actual_name = display_bytes.split(b"\0", 1)[0]
            flags = identity[1]
            if ((flags & (1 | (1 << 1) | (1 << 3))) !=
                    (1 | (1 << 1) | (1 << 3)) or
                    flags & ((1 << 4) | (1 << 5)) or
                    identity[4] != 0):
                raise ValueError(
                    "the exact character is not delete eligible")
            if actual_name != encoded_name:
                raise ValueError(
                    "confirmed_name does not exactly match the current "
                    "authoritative display name")
            matched = True
            break
        if not matched:
            raise ValueError("the exact character GID is not in the roster")

        mailbox = struct.unpack_from("<16I", view, PREWORLD_MAILBOX_OFF)
        control = struct.unpack_from(
            "<8I", view, PREWORLD_RESULT_CONTROL_OFF)
        result = struct.unpack_from("<16I", view, PREWORLD_RESULT_OFF)
        ready, mailbox = _preworld_gate_ready(view, mailbox, control, result)
        if not ready:
            raise ValueError("the pre-world mailbox is busy or backpressured")

        deletion_payload = bytearray(PREWORLD_DELETION_REQUEST_SIZE)
        struct.pack_into(
            "<4I", deletion_payload, 0,
            1, request_id & 0xFFFFFFFF, request_id >> 32, 0)
        deletion_payload[16:16 + len(encoded_name)] = encoded_name
        view[
            PREWORLD_DELETION_REQUEST_OFF:
            PREWORLD_DELETION_REQUEST_OFF +
            PREWORLD_DELETION_REQUEST_SIZE] = deletion_payload

        request_seq = _next_nonzero_u32(mailbox[0])
        request_words = [
            mailbox[0], mailbox[1], mailbox[2],
            PREWORLD_EXTENSION_SCHEMA, directory[3],
            request_id & 0xFFFFFFFF, request_id >> 32,
            generation & 0xFFFFFFFF, generation >> 32,
            PREWORLD_OPERATION_NAMES["delete"], target_gid,
            0, 0, 0, 0, 0,
        ]
        struct.pack_into(
            "<16I", view, PREWORLD_MAILBOX_OFF, *request_words)
        struct.pack_into(
            "<I", view, PREWORLD_MAILBOX_OFF, request_seq)
    except (FileNotFoundError, OSError, TimeoutError, ValueError) as exc:
        return {"submitted": False, "error": str(exc)}
    finally:
        if view is not None:
            _close_preworld_write_view(
                view, mutex, mapping, locked)

    deadline = time.monotonic() + timeout_seconds
    last_result = None
    while time.monotonic() < deadline:
        try:
            candidate = STATE.preworld_result_status()
        except (OSError, ValueError):
            candidate = None
        if candidate:
            last_result = candidate
            if (candidate.get("published") and
                    candidate.get("request_seq") == request_seq and
                    candidate.get("request_id") == request_id and
                    candidate.get("operation") ==
                    PREWORLD_OPERATION_NAMES["delete"]):
                acknowledged = False
                if acknowledge and candidate.get("valid"):
                    acknowledged = _ack_preworld_result(
                        candidate["published_seq"], request_seq,
                        request_id, candidate["terminal_state"])
                try:
                    snapshot_status = STATE.preworld_status(
                        PREWORLD_MAX_IDENTITIES)
                except (OSError, ValueError):
                    snapshot_status = None
                return {
                    "submitted": True,
                    "version": version,
                    "operation": "delete",
                    "request_seq": request_seq,
                    "request_id": request_id,
                    "result": candidate,
                    "acknowledged": acknowledged,
                    "pre_world": snapshot_status,
                }
        time.sleep(0.05)
    return {
        "submitted": True,
        "version": version,
        "operation": "delete",
        "request_seq": request_seq,
        "request_id": request_id,
        "indeterminate": True,
        "error": "no matching terminal arrived before the timeout; not retried",
        "last_result": last_result,
        "acknowledged": False,
    }


def _preworld_enter_target(snapshot, header, character):
    """Resolve the (gid, display_name) to enter through the mailbox.

    character=None targets the authoritative currently-selected character (the
    header's selected_gid -- the "last selected" default). A string matches an
    enter-eligible roster identity by display or raw name; a single leading '+'
    (the server's name prefix) may be omitted and matching is case-insensitive.
    Raises ValueError on no/ambiguous match or an ineligible target -- the same
    conditions the bridge would reject, surfaced early with a clear message."""
    identity_count = min(header[14], PREWORLD_MAX_IDENTITIES)
    entries = []
    for index in range(identity_count):
        off = 96 + index * PREWORLD_IDENTITY_SIZE
        fields = struct.unpack_from("<8I", snapshot, off)
        display = snapshot[off + 96:off + 160].split(b"\0", 1)[0]
        raw = snapshot[off + 32:off + 96].split(b"\0", 1)[0]
        entries.append((fields[0], fields[1], display, raw))

    def eligible(flags):
        return bool(flags & PREWORLD_IDENTITY_ENTER_ELIGIBLE)

    def label(display, raw):
        return (display or raw).decode("ascii", "replace")

    if character is None:
        target = header[10]  # selected_gid
        if not target:
            raise ValueError(
                "no character is currently selected; pass an explicit name")
        for gid, flags, display, raw in entries:
            if gid == target:
                if not eligible(flags):
                    raise ValueError(
                        "the currently selected character is not enter eligible")
                return gid, label(display, raw)
        raise ValueError(
            "the currently selected character is not in the roster")

    want = character.strip()
    if not want:
        raise ValueError("character name must be non-empty")

    def norm(value):
        text = (value.decode("ascii", "replace")
                if isinstance(value, bytes) else value)
        return (text[1:] if text.startswith("+") else text).lower()

    want_norm = norm(want)
    matches = []
    for gid, flags, display, raw in entries:
        if want_norm in {norm(display), norm(raw)}:
            matches.append((gid, flags, display, raw))
    if not matches:
        raise ValueError(f"no roster character matched {character!r}")
    if len({gid for gid, _flags, _display, _raw in matches}) > 1:
        raise ValueError(
            f"{character!r} matched more than one roster character; "
            "pass the exact display name")
    gid, flags, display, raw = matches[0]
    if not eligible(flags):
        raise ValueError(
            f"{character!r} is not enter eligible (soft-deleted or busy)")
    return gid, label(display, raw)


# Must exceed the bridge's native ENTER deadline (ENTER_OPERATION_TIMEOUT_MS =
# 120s in bridge/src/preworld_capture_internal.h) with margin, or this can report
# indeterminate while the client is still legitimately entering and the bridge
# then publishes SUCCEEDED. 135s stays under the 140s hard cap below.
PREWORLD_ENTER_TIMEOUT_SECONDS = 135.0


def _missing_section_error(waited_seconds):
    """Name why no readable bridge section appeared: a live section at another
    protocol version (both sides need a rebuild) reads exactly like no bridge."""
    try:
        name, version = STATE._discover()
    except OSError:
        name, version = None, None
    if name and version != LAYOUT_VERSION:
        return (f"the live bridge section {name} is protocol v{version}, but this "
                f"reader expects v{LAYOUT_VERSION}; rebuild the bridge and reader")
    return (f"bridge shared section did not appear within {waited_seconds:.0f}s "
            "(inject the bridge first)")


def preworld_enter_operation_logic(
        character=None, timeout_seconds=PREWORLD_ENTER_TIMEOUT_SECONDS,
        acknowledge=True, wait_for_roster_seconds=30.0):
    """Enter the world through the ADR 0020 pre-world mailbox (operation ENTER,
    which drives the client-owned SelectCharacter + EnterGame). This is the
    injection path that replaces the interim character-list mouse double-click.

    character=None enters the authoritative currently-selected character (the
    "last selected" default); a name enters that exact enter-eligible roster
    identity. Requires the bridge to be injected and publishing the pre-world
    snapshot. The startup wait only tolerates post-injection latency (the bridge
    maps its shared section on its own init thread, after the injector has
    already returned, then publishes the roster); the mailbox operation itself
    is published exactly once and never retried."""
    if character is not None:
        if not isinstance(character, str):
            return {"submitted": False, "error": "character must be a string name"}
        try:
            character.encode("ascii")
        except UnicodeEncodeError:
            return {"submitted": False,
                    "error": "character name must be printable ASCII"}

    timeout_seconds = max(1.0, min(float(timeout_seconds), 140.0))
    wait_for_roster_seconds = max(0.0, min(float(wait_for_roster_seconds), 120.0))

    # Tolerate post-injection startup latency (#3151): the injector returns
    # before the bridge's init thread has mapped the shared section, and the
    # roster takes a moment more to publish an enter-actionable character-list
    # snapshot. Both phases share one bounded wait. The mailbox op below is single-shot.
    roster_deadline = time.monotonic() + wait_for_roster_seconds
    status = None
    while True:
        c = STATE.control()
        if c is not None:
            if not c["ok"]:
                return {"submitted": False,
                        "error": "magic mismatch (bridge not initialized)"}
            if c["version"] < 49:
                return {"submitted": False,
                        "error": "pre-world operations require protocol v49 or newer"}
            try:
                status = STATE.preworld_status(PREWORLD_MAX_IDENTITIES)
            except (OSError, ValueError):
                status = None
            if (status and status.get("actionable") and
                    status.get("mode") == "character_list" and
                    status.get("availability", 0) & PREWORLD_AVAILABLE_ENTER):
                break
        if time.monotonic() >= roster_deadline:
            if c is None:
                return {"submitted": False,
                        "error": _missing_section_error(wait_for_roster_seconds)}
            last_mode = status.get("mode") if status else None
            return {"submitted": False,
                    "error": ("the authoritative character-list snapshot did not "
                              f"become enter-actionable in time (last mode: {last_mode})"),
                    "pre_world": status}
        time.sleep(0.1)

    request_id = _new_preworld_request_id()
    view = mutex = mapping = None
    locked = False
    request_seq = 0
    version = None
    target_gid = 0
    target_name = None
    try:
        view, mutex, mapping, version = _open_preworld_write_view()
        _lock_preworld_mutex(mutex)
        locked = True
        directory = struct.unpack_from("<12I", view, PREWORLD_EXTENSION_OFF)
        if not (
                struct.unpack_from("<II", view, 0) == (MAGIC, version) and
                directory[0] == PREWORLD_EXTENSION_MAGIC and
                directory[1] == PREWORLD_EXTENSION_SCHEMA and
                directory[2] == PREWORLD_EXTENSION_SIZE and
                directory[3] != 0 and
                directory[4] == PREWORLD_EXTENSION_HEADER_SIZE and
                directory[5] == PREWORLD_SNAPSHOT_SIZE and
                directory[6] ==
                    PREWORLD_MAILBOX_OFF - PREWORLD_EXTENSION_OFF and
                directory[7] == PREWORLD_MAILBOX_SIZE and
                directory[8] ==
                    PREWORLD_RESULT_CONTROL_OFF - PREWORLD_EXTENSION_OFF and
                directory[9] == PREWORLD_RESULT_CONTROL_SIZE and
                directory[10] ==
                    PREWORLD_RESULT_OFF - PREWORLD_EXTENSION_OFF and
                directory[11] == PREWORLD_RESULT_SIZE):
            raise ValueError("the pre-world directory is not the v51 contract")

        snapshot = _stable_preworld_snapshot(view)
        header = struct.unpack_from("<24I", snapshot, 0)
        generation = (header[5] << 32) | header[4]
        required_flags = 1 | 2
        if (header[1] != 1 or
                (header[2] & required_flags) != required_flags or
                header[2] & ((1 << 2) | (1 << 3) | (1 << 4)) or
                header[3] != directory[3] or not generation or
                header[8] != 1 or
                not header[9] & PREWORLD_AVAILABLE_ENTER or
                header[14] > PREWORLD_MAX_IDENTITIES):
            raise ValueError(
                "the authoritative pre-world snapshot is not actionable for enter")

        target_gid, target_name = _preworld_enter_target(
            snapshot, header, character)

        mailbox = struct.unpack_from("<16I", view, PREWORLD_MAILBOX_OFF)
        control = struct.unpack_from(
            "<8I", view, PREWORLD_RESULT_CONTROL_OFF)
        result = struct.unpack_from("<16I", view, PREWORLD_RESULT_OFF)
        ready, mailbox = _preworld_gate_ready(view, mailbox, control, result)
        if not ready:
            raise ValueError("the pre-world mailbox is busy or backpressured")

        request_seq = _next_nonzero_u32(mailbox[0])
        request_words = [
            mailbox[0], mailbox[1], mailbox[2],
            PREWORLD_EXTENSION_SCHEMA, directory[3],
            request_id & 0xFFFFFFFF, request_id >> 32,
            generation & 0xFFFFFFFF, generation >> 32,
            PREWORLD_OPERATION_NAMES["enter"], target_gid,
            0, 0, 0, 0, 0,
        ]
        struct.pack_into(
            "<16I", view, PREWORLD_MAILBOX_OFF, *request_words)
        struct.pack_into(
            "<I", view, PREWORLD_MAILBOX_OFF, request_seq)
    except (FileNotFoundError, OSError, TimeoutError, ValueError) as exc:
        return {"submitted": False, "error": str(exc)}
    finally:
        if view is not None:
            _close_preworld_write_view(view, mutex, mapping, locked)

    deadline = time.monotonic() + timeout_seconds
    last_result = None
    while time.monotonic() < deadline:
        try:
            candidate = STATE.preworld_result_status()
        except (OSError, ValueError):
            candidate = None
        if candidate:
            last_result = candidate
            if (candidate.get("published") and
                    candidate.get("request_seq") == request_seq and
                    candidate.get("request_id") == request_id and
                    candidate.get("operation") ==
                    PREWORLD_OPERATION_NAMES["enter"]):
                acknowledged = False
                if acknowledge and candidate.get("valid"):
                    acknowledged = _ack_preworld_result(
                        candidate["published_seq"], request_seq, request_id,
                        candidate["terminal_state"])
                try:
                    snapshot_status = STATE.preworld_status(
                        PREWORLD_MAX_IDENTITIES)
                except (OSError, ValueError):
                    snapshot_status = None
                return {
                    "submitted": True,
                    "version": version,
                    "operation": "enter",
                    "character": target_name,
                    "target_gid": f"0x{target_gid:08X}",
                    "request_seq": request_seq,
                    "request_id": request_id,
                    "result": candidate,
                    "acknowledged": acknowledged,
                    # terminal SUCCEEDED (1) is published only after the bridge
                    # observes the authoritative in-world frame for this GID.
                    "entered_world": candidate.get("terminal_state") == 1,
                    "pre_world": snapshot_status,
                }
        time.sleep(0.05)
    return {
        "submitted": True,
        "version": version,
        "operation": "enter",
        "character": target_name,
        "target_gid": f"0x{target_gid:08X}",
        "request_seq": request_seq,
        "request_id": request_id,
        "indeterminate": True,
        "error": "no matching terminal arrived before the timeout; not retried",
        "last_result": last_result,
        "acknowledged": False,
    }
