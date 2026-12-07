"""Bridge action mailbox: publish one AcActionOperation and wait for its result.

The primitive every in-world action rides on (select/use/cast/chat/capture/
lighting/render policy), plus the render-policy action itself, which the editor
stack toolbar needs without the MCP server. Split out of mcp/ac_mcp_server.py;
no behavior change. The server re-imports these names, so its action *_logic
functions still look `_publish_action` up in their own module globals.
"""
import struct
import threading
import time

from protocol_layout import *
from win32_support import _kernel32
from render_policy import RENDER_POLICIES, normalize_policy
# The mailbox write-view primitives live in ac_preworld but are shared shmem-write
# plumbing: the action mailbox writes through the same view+mutex the pre-world and
# audio-request paths use.
from ac_preworld import (
    _new_preworld_request_id, _open_preworld_write_view,
    _lock_preworld_mutex, _close_preworld_write_view)

# AcActionOperation (mirror of the C enum).
_ACT_OP_SELECT = 1
_ACT_OP_USE = 2
_ACT_OP_EXAMINE = 3
_ACT_OP_CAST_SPELL = 4
_ACT_OP_SEND_COMMAND = 5
_ACT_OP_SET_COMBAT_MODE = 6
_ACT_OP_LOG_OFF = 7
_ACT_OP_CAPTURE_FRAME = 8
_ACT_OP_SET_LIGHTING_PHASE = 9
_ACT_OP_SET_RENDER_POLICY = 10
_ACT_OP_SET_WEATHER_DAY_GROUP = 11  # v137
# AcActionRequestFlags.
_ACT_FLAG_TARGETED = 1 << 0
_ACT_FLAG_LIGHTING_RESTORE = 1 << 1
_ACT_FLAG_WEATHER_RESTORE = 1 << 2
# AC_WEATHER_DAY_GROUP_*: one representative Dereth day group per weather kind
# (0 Sunny, 12 Cloudy, 3 Rainy -- the bridge's 20-profile table).
WEATHER_KIND_DAY_GROUPS = {"clear": 0, "cloudy": 12, "rain": 3}
WEATHER_DAY_GROUP_COUNT = 20
# AcActionMailboxSchema.
_ACT_MAILBOX_SCHEMA = 1
# AcActionTerminalState / AcActionError name maps for readable results.
_ACT_TERMINAL_NAMES = {0: "none", 1: "succeeded", 2: "rejected",
                       3: "invalid_request", 4: "unavailable"}
_ACT_ERROR_NAMES = {0: "none", 1: "invalid_operation", 2: "not_in_world",
                    3: "object_not_resolved", 4: "magic_system_null",
                    5: "comm_not_ready", 6: "chat_invalid", 7: "capture_failed",
                    8: "lighting_failed", 9: "native_exception", 10: "bridge_reset",
                    11: "render_policy_failed", 12: "weather_failed"}
_ACT_TERMINAL_SUCCEEDED = 1

# Field offsets inside AcActionOperationMailbox / result (see the C structs).
_ACT_MB_PUBLISH = 0
_ACT_MB_ACCEPTED = 4
_ACT_MB_TERMINAL_ACK = 8
_ACT_MB_SCHEMA = 12
_ACT_MB_REQID_LO = 16
_ACT_MB_REQID_HI = 20
_ACT_MB_OPERATION = 24
_ACT_MB_FLAGS = 28
_ACT_MB_OBJECT_IID = 32
_ACT_MB_VERB = 36
_ACT_MB_SPELL_ID = 40
_ACT_MB_COMBAT_MODE = 44
_ACT_MB_LIGHTING_PHASE = 48
_ACT_MB_RENDER_POLICY = 52
_ACT_MB_REQUESTER_PID = 56
_ACT_MB_WEATHER_DAY_GROUP = 60
_ACT_MB_CHAT = 64
_ACT_MB_CHAT_MAX = CHAT_COMMAND_MAX  # v110: 2048 (was 256)
_ACT_MB_PATH = _ACT_MB_CHAT + _ACT_MB_CHAT_MAX
_ACT_MB_PATH_MAX = 260
_ACT_RC_SEQ = 0
_ACT_RC_RESULT_PUBLISH = 8

# Only one action may be outstanding end-to-end: the cross-process input mutex
# serializes the write, and this cross-thread lock keeps two anyio worker threads
# from overwriting each other's result before each has read its own.
_ACTION_LOCK = threading.Lock()


def _action_to_int(value, what="id"):
    if isinstance(value, int):
        return value & 0xFFFFFFFF
    if isinstance(value, str):
        try:
            return int(value, 0) & 0xFFFFFFFF
        except ValueError:
            pass
    raise ValueError(f"{what} must be an int or a 0x-hex / decimal string, got {value!r}")


def _parse_action_result(res):
    (published_seq, request_seq, rid_lo, rid_hi, operation, terminal, error,
     native, det_a, det_b, det_c, det_d) = res
    return {
        "ok": terminal == _ACT_TERMINAL_SUCCEEDED,
        "terminal_state": terminal,
        "terminal": _ACT_TERMINAL_NAMES.get(terminal, terminal),
        "error_code": error,
        "error_name": _ACT_ERROR_NAMES.get(error, error),
        "operation": operation,
        "native_result": native,
        "detail": (det_a, det_b, det_c, det_d),
    }


def _publish_action(operation, timeout=5.0, *, flags=0, object_iid=0, verb=0,
                    spell_id=0, combat_mode=0, lighting_phase=0,
                    render_policy=0, requester_pid=0, weather_day_group=0,
                    chat_command=None, capture_path=None):
    """Publish one action into the mailbox and block for the bridge-echoed result.
    Raises OSError/FileNotFoundError/ValueError (not connected / wrong version /
    bad payload) or TimeoutError. Returns the parsed result dict."""
    wait_seconds = max(0.5, min(float(timeout), 30.0))
    with _ACTION_LOCK:
        view = mutex = mapping = None
        locked = False
        request_id = _new_preworld_request_id()
        try:
            view, mutex, mapping, _ = _open_preworld_write_view()
            _lock_preworld_mutex(mutex)
            locked = True
            cur = struct.unpack_from("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_PUBLISH)[0]
            ack = struct.unpack_from("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_TERMINAL_ACK)[0]
            # Only an EVEN cur is a cleanly-published request. An odd cur means a writer
            # crashed between the odd and even seqlock writes -- and since we now hold the
            # (possibly abandoned) mutex, no writer is live, so it is safe to overwrite.
            if cur != 0 and not (cur & 1) and cur != ack:
                # An earlier request is still unacknowledged. The process-local lock
                # above rules that out within THIS process, so this means another MCP
                # writer holds the mailbox (a second server), or a prior writer died
                # mid-flight. Only reclaim the slot if the bridge has already published
                # that request's terminal result -- then nothing is racing the client
                # and the prior caller merely never acked. Otherwise refuse rather than
                # overwrite an action that may still be in flight.
                # Seqlock read of the result control: an even seq that is unchanged
                # across the result_publish_seq read means the bridge is not mid-write,
                # so `rpub` is a stable value and not a half-written field.
                rc_seq = struct.unpack_from("<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_SEQ)[0]
                rpub = struct.unpack_from("<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_RESULT_PUBLISH)[0]
                rc_seq2 = struct.unpack_from("<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_SEQ)[0]
                completed = (rc_seq and not (rc_seq & 1) and rc_seq2 == rc_seq and rpub == cur)
                if not completed:
                    raise RuntimeError(
                        "another in-world action is already in flight (a different MCP "
                        "writer holds the action mailbox); retry once it completes")
                struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_TERMINAL_ACK, cur)
            writing = (cur & ~1) + 1        # odd: write in progress
            published = writing + 1         # next even: published
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_PUBLISH, writing)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_SCHEMA, _ACT_MAILBOX_SCHEMA)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_REQID_LO, request_id & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_REQID_HI, request_id >> 32)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_OPERATION, operation)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_FLAGS, flags)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_OBJECT_IID, object_iid & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_VERB, verb)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_SPELL_ID, spell_id & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_COMBAT_MODE, combat_mode & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_LIGHTING_PHASE, lighting_phase & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_RENDER_POLICY, render_policy & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_REQUESTER_PID, requester_pid & 0xFFFFFFFF)
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_WEATHER_DAY_GROUP, weather_day_group & 0xFFFFFFFF)
            chat_bytes = chat_command.encode("utf-8") if chat_command else b""
            view[ACTION_MAILBOX_OFF + _ACT_MB_CHAT:
                 ACTION_MAILBOX_OFF + _ACT_MB_CHAT + _ACT_MB_CHAT_MAX] = b"\0" * _ACT_MB_CHAT_MAX
            if chat_bytes:
                view[ACTION_MAILBOX_OFF + _ACT_MB_CHAT:
                     ACTION_MAILBOX_OFF + _ACT_MB_CHAT + len(chat_bytes)] = chat_bytes
            path_bytes = capture_path.encode("mbcs") if capture_path else b""
            view[ACTION_MAILBOX_OFF + _ACT_MB_PATH:
                 ACTION_MAILBOX_OFF + _ACT_MB_PATH + _ACT_MB_PATH_MAX] = b"\0" * _ACT_MB_PATH_MAX
            if path_bytes:
                view[ACTION_MAILBOX_OFF + _ACT_MB_PATH:
                     ACTION_MAILBOX_OFF + _ACT_MB_PATH + len(path_bytes)] = path_bytes
            # Publish (even) last, so the bridge only observes a complete payload.
            struct.pack_into("<I", view, ACTION_MAILBOX_OFF + _ACT_MB_PUBLISH, published)
            _kernel32.ReleaseMutex(mutex)
            locked = False

            deadline = time.monotonic() + wait_seconds
            while time.monotonic() < deadline:
                rc_seq = struct.unpack_from("<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_SEQ)[0]
                if rc_seq and not (rc_seq & 1):  # result seqlock stable
                    rpub = struct.unpack_from(
                        "<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_RESULT_PUBLISH)[0]
                    if rpub == published:
                        res = struct.unpack_from("<12I", view, ACTION_RESULT_OFF)
                        stable = struct.unpack_from(
                            "<I", view, ACTION_RESULT_CONTROL_OFF + _ACT_RC_SEQ)[0] == rc_seq
                        rid = (res[3] << 32) | res[2]
                        if stable and res[0] == published and rid == request_id:
                            # Free the slot for the next action (advisory; the bridge
                            # keys off publish_seq, not this ack).
                            struct.pack_into(
                                "<I", view, ACTION_MAILBOX_OFF + _ACT_MB_TERMINAL_ACK, published)
                            return _parse_action_result(res)
                time.sleep(0.01)
            raise TimeoutError(
                f"the bridge did not echo an action result within {wait_seconds:g}s "
                "(client not in-world / not rendering, or the bridge is not injected?)")
        finally:
            if view is not None:
                _close_preworld_write_view(view, mutex, mapping, locked)


def _action_guard(go):
    try:
        return go()
    except FileNotFoundError:
        return {"ok": False, "error": "bridge shared section not found -- is the client "
                                      "running with the bridge injected?"}
    except (TimeoutError, ValueError, OSError, RuntimeError) as exc:
        return {"ok": False, "error": str(exc)}


def set_client_render_policy_logic(policy, requester_pid=None, timeout=5.0):
    """Ask a LIVE client to adopt an ADR 0044 render policy (visible-render,
    visible-sim-only, hidden-sim-only) through the action mailbox -- the runtime
    form of the AC_BRIDGE_SIM_ONLY / AC_BRIDGE_HIDE launch environment. The bridge
    applies it on its next DoFrameSleep tick; render consumers that force RENDER
    (Original View, capture, Decal, eject) still win while they are active."""
    def go():
        key = normalize_policy(policy)
        if key is None:
            return {"ok": False, "error": "policy must be one of " + ", ".join(RENDER_POLICIES)}
        watch = 0
        if requester_pid is not None:
            watch = _action_to_int(requester_pid, "requester_pid")
        r = _publish_action(_ACT_OP_SET_RENDER_POLICY, timeout=timeout,
                            render_policy=RENDER_POLICIES[key], requester_pid=watch)
        out = {"ok": r["ok"], "policy": key, "terminal": r["terminal"]}
        if not r["ok"]:
            out["error"] = r["error_name"]
            return out
        hidden, bypass_installed, watch_armed = r["detail"][0], r["detail"][1], r["detail"][2]
        out["window_hidden"] = bool(hidden)
        out["bypass_installed"] = bool(bypass_installed)
        out["requester_watch_armed"] = bool(watch_armed)
        if key == "hidden-sim-only" and watch and not watch_armed:
            out["watch_error"] = r["detail"][3]
            out["warning"] = (f"the bridge could not open pid {watch} to watch it "
                              f"(OpenProcess error {r['detail'][3]}); the hidden client will "
                              "NOT re-show itself if that process exits")
        if key != "visible-render" and not bypass_installed:
            out["warning"] = ("the render-bypass detours are not installed in this client "
                              "(prologue drift?), so sim_only cannot engage; get_status will "
                              "keep reporting client_render_mode=render")
        out["note"] = ("Applied at the next DoFrameSleep tick; get_status client_render_mode "
                       "reflects it. Original View / capture force render while active; with "
                       "Decal loaded a sim-only policy resolves to world_skip (#1438).")
        return out
    return _action_guard(go)


def set_client_weather_logic(day_group=None, kind=None, restore=False, timeout=10.0):
    """Pin the retail client to one weather day group (v137 SET_WEATHER_DAY_GROUP), or
    release the pin with restore=True. kind picks a representative group (clear/cloudy/
    rain); day_group names one of Dereth's 20 directly. The bridge holds the pin across
    frames until restore or eject, so the client's own storm sky and its scripts run."""
    def go():
        if restore:
            r = _publish_action(_ACT_OP_SET_WEATHER_DAY_GROUP, timeout=timeout,
                                flags=_ACT_FLAG_WEATHER_RESTORE)
            if not r["ok"]:
                return {"ok": False, "error": r["error_name"], "terminal": r["terminal"]}
            return {"ok": True, "restored": True,
                    "note": "Released the pin; the client recomputes its own day group "
                            "on its next sky update."}
        if (day_group is None) == (kind is None):
            return {"ok": False, "error": "pass exactly one of day_group or kind, or restore=true"}
        if kind is not None:
            group = WEATHER_KIND_DAY_GROUPS.get(str(kind).strip().lower())
            if group is None:
                return {"ok": False, "error": "kind must be one of " + ", ".join(WEATHER_KIND_DAY_GROUPS)}
        else:
            if isinstance(day_group, bool) or not isinstance(day_group, int):
                return {"ok": False, "error": "day_group must be an integer"}
            group = day_group
        if not 0 <= group < WEATHER_DAY_GROUP_COUNT:
            return {"ok": False, "error": f"day_group must be within [0, {WEATHER_DAY_GROUP_COUNT})"}
        r = _publish_action(_ACT_OP_SET_WEATHER_DAY_GROUP, timeout=timeout,
                            weather_day_group=group)
        pinned, count, computed = r["detail"][0], r["detail"][1], r["detail"][2]
        if not r["ok"]:
            out = {"ok": False, "error": r["error_name"], "terminal": r["terminal"],
                   "day_group_count": count}
            if r["error_name"] == "weather_failed":
                out["hint"] = ("not in world, no client sky, a sky without 20 day groups, or "
                               "the bridge's weather hook is not installed (prologue drift?)")
            return out
        return {"ok": True, "day_group": pinned, "client_day_group": computed,
                "day_group_count": count,
                "note": "Pinned until set_client_weather(restore=true) or a bridge eject; "
                        "read_weather shows the group and a new weather_epoch. A storm "
                        "group rains only at the times of day its sky authors rain."}
    return _action_guard(go)
