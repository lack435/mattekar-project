"""Audio control-word decode helpers for the AC bridge MCP server.

Shared by the SharedState.audio() reader (shared_state_world) and the
request_audio_mode logic in the server facade. Split out of ac_mcp_server.py;
no behavior change.
"""
from protocol_layout import *


_AUDIO_FAULT_NAMES = {0: "none", 1: "drain_stall", 2: "install"}


def _audio_mode_name(value):
    if value == AC_AUDIO_MODE_REPLAY:
        return "replay"
    if value == AC_AUDIO_MODE_EMITTING:
        return "emitting"
    if value == AC_AUDIO_MODE_REJECTED:
        return "rejected"
    return f"unknown({value})"


def _decode_audio_control_flags(flags):
    return {
        "hooks_installed": bool(flags & AC_AUDIO_HOOKS_INSTALLED),
        "suppressed":      bool(flags & AC_AUDIO_SUPPRESSED),
        "ring_drained":    bool(flags & AC_AUDIO_RING_DRAINED),
        "gates_neutral":   bool(flags & AC_AUDIO_GATES_NEUTRAL),
        "egress_clean":    bool(flags & AC_AUDIO_EGRESS_CLEAN),
        "emitting":        bool(flags & AC_AUDIO_EMITTING),
        "fault":           bool(flags & AC_AUDIO_FAULT),
    }


def _audio_u32_newer(candidate, baseline):
    """RFC-1982-style ordering for bounded, nonzero uint32 generations."""
    candidate &= 0xFFFFFFFF
    baseline &= 0xFFFFFFFF
    if candidate == 0:
        return False
    if baseline == 0:
        return True
    distance = (candidate - baseline) & 0xFFFFFFFF
    return 0 < distance < 0x80000000


def _audio_next_mode_gen(cur_req, cur_ack):
    """Allocate a nonzero generation newer than both coherent high-water marks."""
    cur_req &= 0xFFFFFFFF
    cur_ack &= 0xFFFFFFFF
    if cur_req == cur_ack:
        base = cur_req
    elif cur_req == 0:
        base = cur_ack
    elif cur_ack == 0:
        base = cur_req
    elif _audio_u32_newer(cur_req, cur_ack):
        base = cur_req
    elif _audio_u32_newer(cur_ack, cur_req):
        base = cur_ack
    else:
        raise ValueError("audio mode generation high-water marks are half-range ambiguous")
    candidate = (base + 1) & 0xFFFFFFFF
    if candidate == 0:
        candidate = 1
    for mark in (cur_req, cur_ack):
        if mark != 0 and not _audio_u32_newer(candidate, mark):
            raise ValueError("audio mode generation high-water marks cannot advance safely")
    return candidate


def _audio_control_certified(control, ring, desired_mode, mode_gen,
                             expected_control_generation=None,
                             expected_epoch=None):
    """Return whether one coherent control/ring snapshot satisfies a mode entry."""
    required = {
        AC_AUDIO_MODE_REPLAY: AC_AUDIO_READY_REPLAY,
        AC_AUDIO_MODE_EMITTING: AC_AUDIO_READY_EMITTING,
    }.get(desired_mode)
    if required is None:
        return False
    flags = control.get("flags", 0)
    control_epoch = control.get("epoch", 0)
    forbidden = {
        AC_AUDIO_MODE_REPLAY: AC_AUDIO_EMITTING,
        AC_AUDIO_MODE_EMITTING: AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED,
    }[desired_mode]
    return (
        mode_gen != 0
        and expected_control_generation is not None
        and expected_epoch is not None
        and control.get("acked_mode_gen") == mode_gen
        and control.get("acked_mode") == desired_mode
        and (flags & required) == required
        and (flags & AC_AUDIO_EGRESS_CLEAN) != 0
        and (flags & forbidden) == 0
        and (flags & AC_AUDIO_FAULT) == 0
        and control.get("generation") == expected_control_generation
        and control_epoch != 0
        and control_epoch == ring.get("epoch", 0)
        and control_epoch == expected_epoch
    )
