#!/usr/bin/env python3
"""Passive shared-memory read and status logic for the AC bridge MCP server.

Split out of ac_mcp_server.py; no behavior change. Holds the status/read *_logic
functions the passive MCP tools call, plus the offline layout cross-check against
shmem_read.py. Imported by the ac_mcp_server facade, which re-exports these names."""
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
# Shared shmem-write primitives (defined in ac_preworld): request_audio_mode_logic
# writes its request through the same view+mutex the pre-world mailbox uses. These
# are underscore names, so `import *` would skip them -- import them explicitly.
from ac_preworld import (
    _open_preworld_write_view, _lock_preworld_mutex, _close_preworld_write_view)


def status_logic():
    c = STATE.control()
    if c is None:
        # No mappable section. Scan for any AC1Bridge sections so a section that
        # exists but can't be read (mid-launch, bad magic) is still diagnosed.
        others = scan_shmem_versions()
        if others:
            live = [o for o in others if o.get("magic_ok")
                    and _pid_alive(o.get("writer_pid"))]
            newest = max(live, key=lambda o: o["version"], default=None)
            if newest and newest["version"] != LAYOUT_VERSION:
                version = newest["version"]
                refresh = ("use refresh_runtime to load the matching reader"
                           if os.environ.get("MATTEKAR_MCP_OWNER_PID") else
                           "reconnect the MCP server (/mcp) to load the matching reader")
                return {"connected": False, "reader_mismatch": True,
                        "version": version, "reader_version": LAYOUT_VERSION,
                        "writer_pid": newest["writer_pid"], "found_sections": others,
                        "error": f"bridge section is at v{version}, but this MCP server "
                                 f"reads v{LAYOUT_VERSION} -- {refresh}. If the mismatch "
                                 "persists, rebuild the bridge from the same checkout."}
            # An orphan: a mappable section with valid magic whose writer pid has EXITED.
            # This is the "client closed but the section is still pinned by a reader" case --
            # report it precisely instead of implying the section is unreadable.
            orphans = [o for o in others if o.get("magic_ok") and o.get("writer_pid")
                       and not _pid_alive(o["writer_pid"])]
            if orphans:
                vers = sorted({o["version"] for o in orphans if o.get("version")})
                vtxt = ("v" + "/v".join(map(str, vers))) if vers else "unknown version"
                return {"connected": False, "found_sections": others, "writer_exited": True,
                        "error": f"AC1Bridge section ({vtxt}) exists but its writer (the client) "
                                 "has EXITED -- an orphaned section (frozen frame) still pinned by "
                                 "a reader's mapping, not a live bridge. The client is not running; "
                                 "launch_client to start it. (The orphan clears once every reader "
                                 "unmaps it, e.g. an MCP server restart.)"}
            vers = sorted({o["version"] for o in others if o.get("version")})
            vtxt = ("v" + "/v".join(map(str, vers))) if vers else "unknown version"
            return {"connected": False, "found_sections": others,
                    "error": f"found AC1Bridge section(s) ({vtxt}) but could not map a "
                             "consistent control block -- the client may be mid-launch, the "
                             "writer just exited, or the section predates this reader's frame "
                             "layout. Retry get_status; if it persists, rebuild the bridge."}
        return {"connected": False,
                "error": "no AC1Bridge section found (searched Global + session Local "
                "namespaces) -- is the bridge injected and the client in-world?"}
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    hdr, _ = STATE.snapshot(cap=0)
    flags = hdr["flags"]
    out = {"connected": True, "version": c["version"], "writer_pid": c["writer_pid"],
           "status_bits": c["status"], "active_buffer": c["active_buffer"],
           # ADR 0044: bit 0x20 = the client's render span is being skipped (SIM_ONLY);
           # #1438: bit 0x40 = only the world draw is skipped, EndScene kept for Decal (WORLD_SKIP).
           "client_render_mode": ("sim_only" if (c["status"] & 0x20)
                                  else "world_skip" if (c["status"] & 0x40) else "render"),
           # #1438: bit 0x80 = the bridge raised the client's GPU scheduling class to REALTIME, so
           # its EndScene is not starved while the mirror is the foreground window.
           "client_gpu_priority": "realtime" if (c["status"] & 0x80) else "default",
           "object_count": hdr["object_count"], "frame_index": hdr["frame_index"],
           "override_count": hdr.get("override_count", 0),
           "part_swap_count": hdr.get("part_swap_count", 0),
           "pal_shift_count": hdr.get("pal_shift_count", 0),
           "palette_count": hdr.get("palette_count", 0),
           "lighting": hdr.get("lighting"),
           "in_world": bool(flags & AC_FRAME_IN_WORLD),
           "frame_flags": flags,
           "frame_flag_names": [v for k, v in FRAME_FLAG.items() if flags & k],
           "player_object_id": f"0x{hdr['player_object_id']:08X}",
           "layout_verified_through": LAYOUT_VERSION}
    if c["version"] >= 55:
        out["legacy_view"] = STATE.legacy_view()
    if c["max_objects"] != MAX_OBJECTS:
        out["warning_capacity"] = (f"region max_objects={c['max_objects']} != reader "
                                   f"MAX_OBJECTS={MAX_OBJECTS} -- object reads may be wrong")
    if hdr.get("stale"):
        out["warning_stale"] = "could not obtain a consistent frame (writer contention)"
    return out


def _not_connected():
    return {"connected": False,
            "error": "no AC1Bridge section found (searched Global + session Local "
            "namespaces) -- is the bridge injected and the client in-world?"}


def player_logic():
    try:
        hdr, objs = STATE.snapshot()
    except OSError:
        return _not_connected()
    pid = hdr["player_object_id"]
    for o in objs:
        if o["id"] == pid:
            return o
    return {"error": f"player 0x{pid:08X} not found in table"}


def _object_id_filter(value, name):
    """An int from an int or a decimal/0x-hex string; None passes through. Anything else (a bool, a
    float) is refused rather than truncated into some other id."""
    if value is None:
        return None
    if isinstance(value, int) and not isinstance(value, bool):
        return value
    if isinstance(value, str):
        text = value.strip()
        hexadecimal = text[:2].lower() == "0x"
        digits = text[2:] if hexadecimal else text
        if digits and all(c in ("0123456789abcdefABCDEF" if hexadecimal else "0123456789") for c in digits):
            return int(digits, 16 if hexadecimal else 10)
    raise ValueError(f"invalid {name} {value!r} (use an integer, decimal or 0x-hex)")


def list_objects_logic(placed_only=True, limit=50, flags=None, setup_id=None, weenie_class_id=None):
    try:
        setup = _object_id_filter(setup_id, "setup_id")
        weenie = _object_id_filter(weenie_class_id, "weenie_class_id")
    except ValueError as error:
        return {"error": str(error)}
    try:
        hdr, objs = STATE.snapshot()
    except OSError:
        return _not_connected()
    if setup is not None:
        objs = [o for o in objs if o.get("setup_id") == setup]
    if weenie is not None:
        objs = [o for o in objs if o.get("weenie_class_id") == weenie]
    if placed_only:
        objs = [o for o in objs if o["cell"] != 0]
    if flags:
        want = {f.strip().lower() for f in str(flags).split(",") if f.strip()}
        unknown = want - set(OBJ_FLAG.values())
        if unknown:
            return {"error": f"unknown flag(s) {sorted(unknown)}; valid: "
                             f"{sorted(OBJ_FLAG.values())}"}
        objs = [o for o in objs if want <= set(o["flag_names"])]
    return {"object_count": hdr["object_count"], "frame_index": hdr["frame_index"],
            "returned": min(len(objs), limit), "objects": objs[:limit]}


def read_object_logic(object_id):
    try:
        oid = int(object_id, 0) if isinstance(object_id, str) else int(object_id)
    except (ValueError, TypeError):
        return {"error": f"invalid object_id {object_id!r} (use decimal or 0x-hex)"}
    try:
        # objects and overrides are read under two separate seqlock retries, so they may
        # come from adjacent frames (a one-frame-stale override list, or an override for an
        # object that just despawned). Harmless for this read-only introspection; don't make
        # decisions off the pairing.
        _, objs = STATE.snapshot()
        overrides = STATE.overrides()
        swaps = STATE.part_swaps()
        palettes = STATE.palette_shifts()
        attachments = STATE.attachments()["records"]
    except OSError:
        return _not_connected()
    for o in objs:
        if o["id"] == oid:
            # v95 (issue #1504): the client's own parent/child pairing, in both directions.
            children = [x for x in attachments if x["parent_id"] == oid]
            if children:
                o = {**o, "attachments": children}
            parents = [x for x in attachments if x["object_id"] == oid]
            if parents:
                o = {**o, "attached_to": parents[0]}
            ov = [{"old_tex": x["old_tex"], "new_tex": x["new_tex"]}
                  for x in overrides if x["object_id"] == oid]
            if ov:
                o = {**o, "texture_overrides": ov}
            sw = [{"part_index": x["part_index"], "gfx_did": x["gfx_did"],
                   "source_item_id": x["source_item_id"],
                   "source_item_hex": x["source_item_hex"],
                   "source_material_type": x["source_material_type"],
                   "source_flags": x["source_flags"],
                   "source_item_valid": x["source_item_valid"],
                   "source_material_valid": x["source_material_valid"]}
                  for x in swaps if x["object_id"] == oid]
            if sw:
                o = {**o, "part_swaps": sw}
            pal = [{"part_index": x["part_index"], "palette_index": x["palette_index"],
                    "base_did": x["base_did"], "num_colors": x["num_colors"]}
                   for x in palettes if x["object_id"] == oid]
            if pal:
                o = {**o, "palette_shifts": pal}
            return o
    return {"error": f"object 0x{oid:08X} not present"}


def list_spellbook_logic(limit=100, offset=0, contains=None, full=False):
    """The local player's known spell ids, read from the ADR 0035 magic snapshot
    (AcMagicExtension) -- no Frida. The spellbook can be large, so the default
    response is a summary plus one page; limit/offset page through the learned
    spells (ascending id), contains=<substr> filters by name (the snapshot carries
    names), full returns every id (no paging)."""
    try:
        snap = STATE.magic(spell_limit=MAGIC_MAX_SPELLS, effect_limit=0)
    except (OSError, ValueError):
        return _not_connected()
    if "error" in snap:
        return {"ok": False, "error": snap["error"]}
    if not snap.get("valid"):
        # A valid-shaped-but-invalid snapshot (capture failure / character
        # transitioning) carries no spells; do not report it as "0 spells known".
        return {"ok": False, "error": "magic snapshot is not valid "
                "(character transitioning or not in-world?)"}
    learned = sorted(snap.get("spells", []), key=lambda s: s["spell_id_int"])
    total = len(learned)
    out = {"ok": True, "player": snap.get("player_iid"), "spell_count": total}
    if total:
        out["id_range"] = [learned[0]["spell_id"], learned[-1]["spell_id"]]
    if contains is not None:
        needle = str(contains).lower()
        learned = [s for s in learned if needle in (s.get("name") or "").lower()]
        out["contains"] = contains
        out["match_count"] = len(learned)

    def fmt(s):
        return {"id": s["spell_id"], "name": s.get("name")}

    if full:
        out["full"] = True
        out["spells"] = [fmt(s) for s in learned]
        return out
    start = max(0, int(offset))
    page = max(0, int(limit))
    end = start + page
    window = learned[start:end]
    out["offset"] = start
    out["limit"] = page
    out["returned"] = len(window)
    # page == 0 is "summary only"; never advertise a next page (its offset would
    # equal this one -- a re-fetch-forever suggestion).
    out["has_more"] = page > 0 and end < len(learned)
    out["spells"] = [fmt(s) for s in window]
    if out["has_more"]:
        out["note"] = (f"showing {len(window)} of {len(learned)}; pass "
                       f"offset={end} for the next page, contains=<name> to filter, "
                       "or full=true for every id")
    return out


def get_selection_logic():
    """The currently-selected object id (what a targeted cast/use acts on), read
    from the ADR 0013 selection channel (AcSelection) -- no Frida."""
    try:
        sel = STATE.selection()
    except (OSError, ValueError):
        return _not_connected()
    if not sel.get("valid"):
        # AC_SEL_VALID clear means the selection is UNKNOWN (torn / not in-world),
        # not an empty selection -- do not surface a possibly-stale iid as truth.
        return {"ok": False, "error": "selection channel is not valid "
                "(character not in-world?)"}
    iid = sel.get("selected_int", 0)
    out = {"ok": True, "selected": sel.get("selected_id"), "selected_int": iid,
           "name": sel.get("name") or None,
           "note": None if iid else "nothing is selected"}
    if sel.get("item_mana_valid"):
        # v186: the client's own item-mana answer for the selected item (the toolbar's mana meter).
        out["item_mana"] = sel.get("item_mana")
    # v97 retail selection indicator inputs (corner markers / off-screen arrow).
    indicator = STATE.selection_indicator()
    if indicator.get("valid"):
        out["indicator"] = {k: indicator[k] for k in (
            "display_on", "has_target", "target_id", "color_rgba",
            "sphere_center", "sphere_radius")}
    return out


def list_overrides_logic(limit=200):
    try:
        overrides = STATE.overrides()
    except OSError:
        return _not_connected()
    return {"override_count": len(overrides), "returned": min(len(overrides), limit),
            "overrides": overrides[:limit]}


def read_radar_logic(limit=100):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 31:
        return {"connected": True, "version": c["version"],
                "error": "native radar requires protocol v31 or newer"}
    try:
        radar = STATE.radar(max(0, min(limit, MAX_RADAR_CONTACTS)))
        # v128 (#2340): the nameplate roster reaches past the radar's range.
        nameplates = STATE.nameplates() if c["version"] >= 128 else None
        # v134 (#2345 S2): the play scripts the client handled lately (a landed spell's TargetEffect).
        script_types = STATE.script_types() if c["version"] >= 134 else None
    except (OSError, ValueError):
        return _not_connected()
    out = {"connected": True, "version": c["version"], "radar": radar}
    if nameplates is not None:
        out["nameplates"] = nameplates
    if script_types is not None:
        out["script_types"] = script_types
    return out


def read_action_bar_logic(limit=100):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 35:
        return {"connected": True, "version": c["version"],
                "error": "combat action-bar reader requires protocol v35 or newer"}
    try:
        action_bar = STATE.action_bar(max(0, min(limit, ACTION_BAR_MAX_SPELLS)))
        # v146 (#3209): the wielded caster's spell beside the tabs.
        endowment = STATE.spell_endowment() if c["version"] >= 146 else None
    except (OSError, ValueError):
        return _not_connected()
    result = {"connected": True, "version": c["version"], "action_bar": action_bar}
    if endowment is not None:
        result["spell_endowment"] = endowment
    return result


def read_book_logic(all_text=False):
    """The v159 book being read (#3987): retail's book window, its title and pages."""
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 159:
        return {"connected": True, "version": c["version"],
                "error": "the book requires protocol v159 or newer"}
    try:
        book = STATE.book(all_text=all_text)
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "book": book}


def read_player_move_to_logic():
    """The v151 player move-to (#3449): the move-to in flight and how the last one ended."""
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 151:
        return {"connected": True, "version": c["version"],
                "error": "the player move-to requires protocol v151 or newer"}
    try:
        move_to = STATE.player_move_to()
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "player_move_to": move_to}


def read_item_shortcuts_logic():
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 52:
        return {"connected": True, "version": c["version"],
                "error": "item shortcuts require protocol v52 or newer"}
    try:
        shortcuts = STATE.item_shortcuts()
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"],
            "item_shortcuts": shortcuts}


def read_weather_logic():
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 40:
        return {"connected": True, "version": c["version"],
                "error": "client-authored weather requires protocol v40 or newer"}
    try:
        weather = STATE.weather()
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "weather": weather}


def read_external_container_logic(limit=50):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 43:
        return {"connected": True, "version": c["version"],
                "error": "external-container sessions require protocol v43 or newer"}
    try:
        snapshot = STATE.external_container_v43_status(
            max(0, min(limit, EXTERNAL_MAX_NODES)))
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "external": snapshot}


def read_vendor_logic(limit=100):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 44:
        return {"connected": True, "version": c["version"],
                "error": "vendor sessions require protocol v44 or newer"}
    try:
        snapshot = STATE.vendor_v44_status(
            max(0, min(limit, VENDOR_MAX_ITEMS)))
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "vendor": snapshot}


def read_character_logic(limit=64):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 47:
        return {"connected": True, "version": c["version"],
                "error": "character snapshots require protocol v47 or newer"}
    try:
        snapshot = STATE.character_status(
            max(0, min(limit, CHARACTER_MAX_SKILLS)))
        result = STATE.character_result_status()
    except (OSError, ValueError):
        return _not_connected()
    return {
        "connected": True,
        "version": c["version"],
        "character": snapshot,
        "operation_result": result,
    }


def read_pre_world_logic(limit=32):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 49:
        return {"connected": True, "version": c["version"],
                "error": "pre-world snapshots require protocol v49 or newer"}
    try:
          snapshot = STATE.preworld_status(
              max(0, min(limit, PREWORLD_MAX_IDENTITIES)))
          result = STATE.preworld_result_status()
          creation = (
              STATE.preworld_creation_status(128)
              if c["version"] >= 50 else None)
    except (OSError, ValueError):
        return _not_connected()
    return {
        "connected": True,
        "version": c["version"],
          "pre_world": snapshot,
          "creation": creation,
          "operation_result": result,
    }


def read_audio_logic(events_limit=16):
    """ADR 0025 P2 (v61): the sound-event ring + AcAudioControl readiness +
    AcAudioRequest. The minimal read half of the P2 audio handshake driver."""
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 61:
        return {"connected": True, "version": c["version"],
                "error": "audio (ADR 0025 P2) requires protocol v61 or newer"}
    try:
        audio = STATE.audio(events_limit)
    except (OSError, ValueError):
        return _not_connected()
    return {"connected": True, "version": c["version"], "audio": audio}


def request_audio_mode_logic(mode="replay", timeout_ms=2000):
    """ADR 0025 (v62): stand in for Unreal and drive the mode handshake -- write
    AcAudioRequest with a fresh mode_gen, then poll AcAudioControl until the bridge
    CERTIFIES that generation (bounded transaction timeout). REPLAY engages suppression +
    the drain; EMITTING restores direct client playback with its reduced readiness set. This is the
    P2/P3-A test driver; P3's UAcAudioDomain (FAcBridgeInputWriter::WriteAudioRequest)
    is the real request writer -- this remains for live verification cross-checks."""
    mode = (mode or "replay").strip().lower()
    if mode == "replay":
        desired = AC_AUDIO_MODE_REPLAY
    elif mode == "emitting":
        desired = AC_AUDIO_MODE_EMITTING
    else:
        return {"ok": False, "error": "mode must be 'replay' or 'emitting'"}
    timeout_ms = max(0, min(int(timeout_ms), 30000))
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    if c["version"] < 61:
        return {"connected": True, "version": c["version"],
                "error": "audio (ADR 0025 P2) requires protocol v61 or newer"}
    try:
        baseline = STATE.audio(events_limit=0)
    except (OSError, ValueError):
        return _not_connected()
    baseline_control = baseline.get("control", {}) or {}
    baseline_ring = baseline.get("sound_events", {}) or {}
    baseline_epoch = baseline_control.get("epoch", 0)
    baseline_generation = baseline_control.get("generation", 0)
    if (baseline_epoch == 0 or baseline_epoch != baseline_ring.get("epoch", 0) or
            baseline_generation == 0):
        return {"ok": False, "error": "audio baseline is not coherent"}
    expected_control_generation = (baseline_generation + 1) & 0xFFFFFFFF
    if expected_control_generation == 0:
        expected_control_generation = 1
    try:
        view, mutex, mapping, _version = _open_preworld_write_view()
    except (OSError, FileNotFoundError, ValueError) as exc:
        return {"ok": False, "error": f"could not open a write view: {exc}"}
    locked = False
    try:
        _lock_preworld_mutex(mutex)
        locked = True
        # Choose a mode_gen serial-newer than both the current request and last ack.
        cur_req = struct.unpack_from("<I", view, AUDIO_REQUEST_OFF + 4)[0]
        cur_ack = struct.unpack_from("<I", view, AUDIO_CONTROL_OFF + 12)[0]
        new_gen = _audio_next_mode_gen(cur_req, cur_ack)
        # Seqlock write of AcAudioRequest (UE is the sole writer; we stand in for it):
        # bump write_seq odd, store fields, bump even. We hold the mutex, so write_seq
        # is even and we are the only writer.
        s0 = struct.unpack_from("<I", view, AUDIO_REQUEST_OFF)[0] & ~1
        struct.pack_into("<I", view, AUDIO_REQUEST_OFF, s0 + 1)       # begin (odd)
        struct.pack_into("<I", view, AUDIO_REQUEST_OFF + 4, new_gen)  # mode_gen
        struct.pack_into("<I", view, AUDIO_REQUEST_OFF + 8, desired)  # desired_mode
        struct.pack_into("<I", view, AUDIO_REQUEST_OFF + 12, 0)       # _reserved
        struct.pack_into("<I", view, AUDIO_REQUEST_OFF, s0 + 2)       # publish (even)
    except (OSError, ValueError, TimeoutError) as exc:
        return {"ok": False, "error": f"request write failed: {exc}"}
    finally:
        _close_preworld_write_view(view, mutex, mapping, locked)
    # Poll AcAudioControl for this generation's CERTIFIED ack (bounded transaction timeout).
    # A reader must NOT treat acked_mode_gen alone as success. REPLAY also needs its completed
    # drain; EMITTING needs the reduced direct-play readiness set. Both require matching nonzero
    # control/ring epochs and a clear FAULT. REJECTED is terminal but never successful.
    deadline = time.time() + timeout_ms / 1000.0
    last = {}
    acked = False       # the bridge consumed this mode_gen (mode certified OR rejected)
    certified = False   # the requested mode's complete readiness contract holds
    rejected = False    # acked with our gen but acked_mode == REJECTED
    while True:
        try:
            snap = STATE.audio(events_limit=0)
            last = snap.get("control", {}) or {}
            ring = snap.get("sound_events", {}) or {}
        except (OSError, ValueError):
            last, ring = {}, {}
        if last.get("acked_mode_gen") == new_gen:
            acked = True
            amode = last.get("acked_mode")
            if amode == AC_AUDIO_MODE_REJECTED:
                rejected = True
                break
            certified = _audio_control_certified(
                last,
                ring,
                desired,
                new_gen,
                expected_control_generation=expected_control_generation,
                expected_epoch=baseline_epoch)
            if certified:
                break
            # acked our gen but not yet certified (drain still settling): keep polling to deadline.
        if time.time() >= deadline:
            break
        time.sleep(0.02)
    # ok means the requested mode is fully certified; a REJECTED ack is explicit and not ok.
    ok = bool(certified)
    # timed_out iff we reached the deadline without a terminal outcome (neither certified nor
    # rejected). A REPLAY that was acked-but-not-yet-certified before the deadline is a timeout,
    # not a silent non-ok (rv-19824-12 finding 7).
    return {
        "ok": ok,
        "requested_mode": mode,
        "mode_gen": new_gen,
        "baseline_control_generation": baseline_generation,
        "expected_control_generation": expected_control_generation,
        "expected_epoch": baseline_epoch,
        "acked": acked,
        "certified": certified,
        "rejected": rejected,
        "timed_out": (not certified) and (not rejected),
        "control": last,
    }


def read_channels_logic(vitals=True, selection=True, ui_events=20,
                        inventory=0, teleport=False, vendor=0, markers=0):
    c = STATE.control()
    if c is None:
        return _not_connected()
    if not c["ok"]:
        return {"connected": False, "error": "magic mismatch (bridge not initialized)"}
    try:
        out = {"connected": True, "version": c["version"]}
        if vitals:
            out["vitals"] = STATE.vitals()
        if selection:
            out["selection"] = STATE.selection()
        if ui_events:
            out["ui_events"] = STATE.ui_events(ui_events)
        if inventory:
            out["inventory"] = STATE.inventory(inventory)
        if c["version"] >= 41:
            out["inventory_v41"] = STATE.inventory_v41_status(inventory)
        if vendor and c["version"] >= 44:
            out["vendor"] = STATE.vendor_v44_status(vendor)
        if markers:
            if c["version"] >= 17:
                out["markers"] = STATE.markers(markers)
            else:
                out["markers"] = {
                    "error": ("marker channel requires protocol v17 or newer "
                              f"(live v{c['version']})"),
                    "required_protocol": 17,
                    "live_protocol": c["version"],
                }
        if teleport:
            out["teleport"] = STATE.teleport()
        if c["version"] >= 98:
            out["background_appraisal"] = STATE.background_appraisal()
    except (OSError, ValueError):  # match control(): a closed/short mmap raises ValueError
        return _not_connected()
    if c["version"] > LAYOUT_VERSION:
        out["warning"] = (f"live protocol v{c['version']} is newer than this reader's "
                          f"last layout-verified v{LAYOUT_VERSION}: appended-channel "
                          "offsets assume the layout is additive-unchanged.")
    return out


def _assert_layout_matches_shmem_read():
    """Cross-check this reader's mirrored channel offsets against the reader of record
    (bridge/tools/shmem_read.py). Called ONLY from --selftest, never the server run
    path, so this cross-package import can't affect the MCP stdio launch. Returns
    (ok, mismatches) where each mismatch is (name, this_value, shmem_read_value)."""
    import importlib.util
    import os
    sr_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "..", "bridge", "tools", "shmem_read.py")
    spec = importlib.util.spec_from_file_location("_shmem_read_xcheck", sr_path)
    sr = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(sr)  # module top is import-safe (main() gated on __main__)
    pairs = [("RADAR_OFF", RADAR_OFF, sr.RADAR_OFF),
             ("RADAR_CONTACT", RADAR_CONTACT, sr.RADAR_CONTACT_SIZE),
             ("RADAR_SIZE", RADAR_SIZE, sr.RADAR_SIZE),
             ("WEATHER_OFF", WEATHER_OFF, sr.WEATHER_OFF),
             ("WEATHER_SIZE", WEATHER_SIZE, sr.WEATHER_SIZE),
             ("PARTICLE_FRAME_OFF", PARTICLE_FRAME_OFF, sr.PARTICLE_FRAME_OFF),
             ("PARTICLE_FRAME_SIZE", PARTICLE_FRAME_SIZE, sr.PARTICLE_FRAME_SIZE),
             ("PARTICLE_POSE_SIZE", PARTICLE_POSE_SIZE, sr.PARTICLE_POSE_SIZE),
             ("PARTICLE_RENDER_POLICY_SIZE", PARTICLE_RENDER_POLICY_SIZE,
              sr.PARTICLE_RENDER_POLICY_SIZE),
             ("PARTICLE_EMITTER_STATE_SIZE", PARTICLE_EMITTER_STATE_SIZE,
              sr.PARTICLE_EMITTER_STATE_SIZE),
             ("PARTICLE_OWNER_STATE_SIZE", PARTICLE_OWNER_STATE_SIZE,
              sr.PARTICLE_OWNER_STATE_SIZE),
             ("PARTICLE_EVENT_SIZE", PARTICLE_EVENT_SIZE, sr.PARTICLE_EVENT_SIZE),
             ("PARTICLE_EVENTS_OFF", PARTICLE_EVENTS_OFF, sr.PARTICLE_EVENTS_OFF),
             ("PARTICLE_EVENTS_SIZE", PARTICLE_EVENTS_SIZE, sr.PARTICLE_EVENTS_SIZE),
             ("MAX_PARTICLE_EVENTS", MAX_PARTICLE_EVENTS, sr.MAX_PARTICLE_EVENTS),
             ("MAX_PARTICLE_EMITTERS", MAX_PARTICLE_EMITTERS, sr.MAX_PARTICLE_EMITTERS),
             ("MAX_PARTICLE_VISUALS", MAX_PARTICLE_VISUALS, sr.MAX_PARTICLE_VISUALS),
             ("MAX_PARTICLE_SLOTS", MAX_PARTICLE_SLOTS, sr.MAX_PARTICLE_SLOTS),
             ("PARTICLE_VISUAL_STATE_SIZE", PARTICLE_VISUAL_STATE_SIZE, sr.PARTICLE_VISUAL_STATE_SIZE),
             ("PARTICLE_VISUAL_RANGE_SIZE", PARTICLE_VISUAL_RANGE_SIZE, sr.PARTICLE_VISUAL_RANGE_SIZE),
             ("PARTICLE_VISUAL_FRAME_HEADER_SIZE", PARTICLE_VISUAL_FRAME_HEADER_SIZE,
              sr.PARTICLE_VISUAL_FRAME_HEADER_SIZE),
             ("PARTICLE_VISUAL_FRAME_OFF", PARTICLE_VISUAL_FRAME_OFF, sr.PARTICLE_VISUAL_FRAME_OFF),
              ("PARTICLE_VISUAL_FRAME_SIZE", PARTICLE_VISUAL_FRAME_SIZE, sr.PARTICLE_VISUAL_FRAME_SIZE),
              ("MAX_PARTICLE_CELLS", MAX_PARTICLE_CELLS, sr.MAX_PARTICLE_CELLS),
              ("PARTICLE_CELL_STATE_SIZE", PARTICLE_CELL_STATE_SIZE, sr.PARTICLE_CELL_STATE_SIZE),
              ("PARTICLE_CELL_FRAME_HEADER_SIZE", PARTICLE_CELL_FRAME_HEADER_SIZE, sr.PARTICLE_CELL_FRAME_HEADER_SIZE),
              ("PARTICLE_CELL_FRAME_OFF", PARTICLE_CELL_FRAME_OFF, sr.PARTICLE_CELL_FRAME_OFF),
              ("PARTICLE_CELL_FRAME_SIZE", PARTICLE_CELL_FRAME_SIZE, sr.PARTICLE_CELL_FRAME_SIZE),
             ("FRAME", FRAME, sr.FRAME_SIZE), ("INPUT_OFF", INPUT_OFF, sr.INPUT_OFF),
             ("MARKERS_OFF", MARKERS_OFF, sr.MARKERS_OFF),
             ("MAX_MARKERS", MAX_MARKERS, sr.MAX_MARKERS),
             ("MARKER_SIZE", MARKER_SIZE, sr.MARKER_SIZE),
             ("MARKERS_SIZE", MARKERS_SIZE, sr.MARKERS_SIZE),
             ("INVENTORY_OFF", INVENTORY_OFF, sr.INVENTORY_OFF),
             ("VITALS_OFF", VITALS_OFF, sr.VITALS_OFF),
             ("TELEPORT_OFF", TELEPORT_OFF, sr.TELEPORT_OFF),
             ("SELECTION_OFF", SELECTION_OFF, sr.SELECTION_OFF),
             ("UI_APPRAISAL_SIZE", UI_APPRAISAL_SIZE, sr.UI_APPRAISAL_SIZE),
             ("UI_EVENT_SIZE", UI_EVENT_SIZE, sr.UI_EVENT_SIZE),
             ("UI_CHAT_TEXT_MAX", UI_CHAT_TEXT_MAX, sr.UI_CHAT_TEXT_MAX),
             ("UI_SYSTEM_TEXT_MAX", UI_SYSTEM_TEXT_MAX, sr.UI_SYSTEM_TEXT_MAX),
             ("UI_COMBAT_TEXT_MAX", UI_COMBAT_TEXT_MAX, sr.UI_COMBAT_TEXT_MAX),
             ("MAX_UI_EVENTS", MAX_UI_EVENTS, sr.MAX_UI_EVENTS),
             ("UI_EVENTS_OFF", UI_EVENTS_OFF, sr.UI_EVENTS_OFF),
             ("ACTION_BAR_OFF", ACTION_BAR_OFF, sr.ACTION_BAR_OFF),
             ("ACTION_BAR_SIZE", ACTION_BAR_SIZE, sr.ACTION_BAR_SIZE),
             ("ACTION_BAR_SPELL_SIZE", ACTION_BAR_SPELL_SIZE, sr.ACTION_BAR_SPELL_SIZE),
             ("INVENTORY_EXTENSION_OFF", INVENTORY_EXTENSION_OFF,
              sr.INVENTORY_EXTENSION_OFF),
             ("INVENTORY_SNAPSHOT_OFF", INVENTORY_SNAPSHOT_OFF,
              sr.INVENTORY_SNAPSHOT_OFF),
             ("EXTERNAL_SNAPSHOT_OFF", EXTERNAL_SNAPSHOT_OFF,
              sr.EXTERNAL_SNAPSHOT_OFF),
             ("EXTERNAL_SNAPSHOT_SIZE", EXTERNAL_SNAPSHOT_SIZE,
              sr.EXTERNAL_SNAPSHOT_SIZE),
             ("EXTERNAL_SNAPSHOT_OFF", EXTERNAL_SNAPSHOT_OFF,
              sr.EXTERNAL_SNAPSHOT_OFF),
             ("VENDOR_SNAPSHOT_OFF", VENDOR_SNAPSHOT_OFF,
              sr.VENDOR_SNAPSHOT_OFF),
             ("ITEM_DETAIL_SNAPSHOT_OFF", ITEM_DETAIL_SNAPSHOT_OFF,
              sr.ITEM_DETAIL_SNAPSHOT_OFF),
             ("INVENTORY_MAILBOX_OFF", INVENTORY_MAILBOX_OFF,
              sr.INVENTORY_MAILBOX_OFF),
             ("INVENTORY_RESULTS_OFF", INVENTORY_RESULTS_OFF,
              sr.INVENTORY_RESULTS_OFF),
             ("INVENTORY_EXTENSION_SIZE", INVENTORY_EXTENSION_SIZE,
              sr.INVENTORY_EXTENSION_SIZE),
             ("CHARACTER_EXTENSION_OFF", CHARACTER_EXTENSION_OFF,
              sr.CHARACTER_EXTENSION_OFF),
             ("CHARACTER_EXTENSION_SIZE", CHARACTER_EXTENSION_SIZE,
              sr.CHARACTER_EXTENSION_SIZE),
             ("CHARACTER_SNAPSHOT_OFF", CHARACTER_SNAPSHOT_OFF,
              sr.CHARACTER_SNAPSHOT_OFF),
             ("CHARACTER_SNAPSHOT_SIZE", CHARACTER_SNAPSHOT_SIZE,
              sr.CHARACTER_SNAPSHOT_SIZE),
             ("CHARACTER_MAILBOX_OFF", CHARACTER_MAILBOX_OFF,
              sr.CHARACTER_MAILBOX_OFF),
             ("CHARACTER_RESULT_CONTROL_OFF", CHARACTER_RESULT_CONTROL_OFF,
              sr.CHARACTER_RESULT_CONTROL_OFF),
               ("CHARACTER_RESULT_OFF", CHARACTER_RESULT_OFF,
                sr.CHARACTER_RESULT_OFF),
              ("PREWORLD_EXTENSION_OFF", PREWORLD_EXTENSION_OFF,
               sr.PREWORLD_EXTENSION_OFF),
              ("PREWORLD_EXTENSION_SIZE", PREWORLD_EXTENSION_SIZE,
               sr.PREWORLD_EXTENSION_SIZE),
              ("PREWORLD_SNAPSHOT_OFF", PREWORLD_SNAPSHOT_OFF,
               sr.PREWORLD_SNAPSHOT_OFF),
              ("PREWORLD_MAILBOX_OFF", PREWORLD_MAILBOX_OFF,
               sr.PREWORLD_MAILBOX_OFF),
              ("PREWORLD_RESULT_CONTROL_OFF", PREWORLD_RESULT_CONTROL_OFF,
               sr.PREWORLD_RESULT_CONTROL_OFF),
                ("PREWORLD_RESULT_OFF", PREWORLD_RESULT_OFF,
                 sr.PREWORLD_RESULT_OFF),
                ("PREWORLD_CREATION_OFF", PREWORLD_CREATION_OFF,
                 sr.PREWORLD_CREATION_OFF),
                ("ITEM_SHORTCUT_EXTENSION_OFF", ITEM_SHORTCUT_EXTENSION_OFF,
                 sr.ITEM_SHORTCUT_EXTENSION_OFF),
                ("ITEM_SHORTCUT_EXTENSION_SIZE", ITEM_SHORTCUT_EXTENSION_SIZE,
                 sr.ITEM_SHORTCUT_EXTENSION_SIZE),
                ("ITEM_SHORTCUT_SNAPSHOT_OFF", ITEM_SHORTCUT_SNAPSHOT_OFF,
                 sr.ITEM_SHORTCUT_SNAPSHOT_OFF),
                ("ITEM_SHORTCUT_MAILBOX_OFF", ITEM_SHORTCUT_MAILBOX_OFF,
                 sr.ITEM_SHORTCUT_MAILBOX_OFF),
                ("ITEM_SHORTCUT_RESULT_CONTROL_OFF", ITEM_SHORTCUT_RESULT_CONTROL_OFF,
                 sr.ITEM_SHORTCUT_RESULT_CONTROL_OFF),
                ("ITEM_SHORTCUT_RESULT_OFF", ITEM_SHORTCUT_RESULT_OFF,
                 sr.ITEM_SHORTCUT_RESULT_OFF),
                 ("LEGACY_VIEW_OFF", LEGACY_VIEW_OFF, sr.LEGACY_VIEW_OFF),
                 ("LEGACY_VIEW_SIZE", LEGACY_VIEW_SIZE, sr.LEGACY_VIEW_SIZE),
                 ("PLAYER_OPTION_EXTENSION_OFF", PLAYER_OPTION_EXTENSION_OFF,
                  sr.PLAYER_OPTION_EXTENSION_OFF),
                 ("PLAYER_OPTION_EXTENSION_SIZE", PLAYER_OPTION_EXTENSION_SIZE,
                  sr.PLAYER_OPTION_EXTENSION_SIZE),
                 ("PLAYER_OPTION_SNAPSHOT_OFF", PLAYER_OPTION_SNAPSHOT_OFF,
                  sr.PLAYER_OPTION_SNAPSHOT_OFF),
                 ("PLAYER_OPTION_MAILBOX_OFF", PLAYER_OPTION_MAILBOX_OFF,
                  sr.PLAYER_OPTION_MAILBOX_OFF),
                 ("PLAYER_OPTION_RESULT_CONTROL_OFF", PLAYER_OPTION_RESULT_CONTROL_OFF,
                  sr.PLAYER_OPTION_RESULT_CONTROL_OFF),
                 ("PLAYER_OPTION_RESULT_OFF", PLAYER_OPTION_RESULT_OFF,
                  sr.PLAYER_OPTION_RESULT_OFF),
                 ("LEGACY_INPUT_OFF", LEGACY_INPUT_OFF, sr.LEGACY_INPUT_OFF),
                 ("LEGACY_INPUT_SIZE", LEGACY_INPUT_SIZE, sr.LEGACY_INPUT_SIZE),
                 ("CURSOR_STATE_OFF", CURSOR_STATE_OFF, sr.CURSOR_STATE_OFF),
                  ("CURSOR_STATE_SIZE", CURSOR_STATE_SIZE, sr.CURSOR_STATE_SIZE),
                  ("MAP_PLAYER_OFF", MAP_PLAYER_OFF, sr.MAP_PLAYER_OFF),
                   ("MAP_PLAYER_SIZE", MAP_PLAYER_SIZE, sr.MAP_PLAYER_SIZE),
                   ("SOCIAL_EXTENSION_OFF", SOCIAL_EXTENSION_OFF,
                    sr.SOCIAL_EXTENSION_OFF),
                   ("SOCIAL_EXTENSION_SIZE", SOCIAL_EXTENSION_SIZE,
                    sr.SOCIAL_EXTENSION_SIZE),
                   ("ALLEGIANCE_SNAPSHOT_OFF", ALLEGIANCE_SNAPSHOT_OFF,
                    sr.ALLEGIANCE_SNAPSHOT_OFF),
                    ("ALLEGIANCE_SNAPSHOT_SIZE", ALLEGIANCE_SNAPSHOT_SIZE,
                     sr.ALLEGIANCE_SNAPSHOT_SIZE),
                    ("FRIENDS_SNAPSHOT_OFF", FRIENDS_SNAPSHOT_OFF,
                     sr.FRIENDS_SNAPSHOT_OFF),
                    ("FRIENDS_SNAPSHOT_SIZE", FRIENDS_SNAPSHOT_SIZE,
                     sr.FRIENDS_SNAPSHOT_SIZE),
                    ("SQUELCH_SNAPSHOT_OFF", SQUELCH_SNAPSHOT_OFF,
                     sr.SQUELCH_SNAPSHOT_OFF),
                     ("SQUELCH_SNAPSHOT_SIZE", SQUELCH_SNAPSHOT_SIZE,
                      sr.SQUELCH_SNAPSHOT_SIZE),
                     ("MAGIC_EXTENSION_OFF", MAGIC_EXTENSION_OFF,
                      sr.MAGIC_EXTENSION_OFF),
                     ("MAGIC_SNAPSHOT_SIZE", MAGIC_SNAPSHOT_SIZE,
                      sr.MAGIC_SNAPSHOT_SIZE),
                     ("JOURNAL_EXTENSION_OFF", JOURNAL_EXTENSION_OFF,
                      sr.JOURNAL_EXTENSION_OFF),
                     ("JOURNAL_SNAPSHOT_SIZE", JOURNAL_SNAPSHOT_SIZE,
                      sr.JOURNAL_SNAPSHOT_SIZE),
                     ("TITLE_EXTENSION_OFF", TITLE_EXTENSION_OFF,
                      sr.TITLE_EXTENSION_OFF),
                     ("TITLE_EXTENSION_SIZE", TITLE_EXTENSION_SIZE,
                      sr.TITLE_EXTENSION_SIZE),
                     ("TITLE_SNAPSHOT_OFF", TITLE_SNAPSHOT_OFF,
                      sr.TITLE_SNAPSHOT_OFF),
                     ("TITLE_SNAPSHOT_SIZE", TITLE_SNAPSHOT_SIZE,
                      sr.TITLE_SNAPSHOT_SIZE),
                      ("TITLE_MAILBOX_OFF", TITLE_MAILBOX_OFF,
                       sr.TITLE_MAILBOX_OFF),
                      ("CONTRACT_ACTION_EXTENSION_OFF", CONTRACT_ACTION_EXTENSION_OFF,
                       sr.CONTRACT_ACTION_EXTENSION_OFF),
                      ("CONTRACT_ACTION_EXTENSION_SIZE", CONTRACT_ACTION_EXTENSION_SIZE,
                       sr.CONTRACT_ACTION_EXTENSION_SIZE),
                      ("CONTRACT_ACTION_STATE_OFF", CONTRACT_ACTION_STATE_OFF,
                       sr.CONTRACT_ACTION_STATE_OFF),
                      ("CONTRACT_ACTION_STATE_SIZE", CONTRACT_ACTION_STATE_SIZE,
                       sr.CONTRACT_ACTION_STATE_SIZE),
                      ("CONTRACT_ACTION_MAILBOX_OFF", CONTRACT_ACTION_MAILBOX_OFF,
                       sr.CONTRACT_ACTION_MAILBOX_OFF),
                       ("CONTRACT_ACTION_MAILBOX_SIZE", CONTRACT_ACTION_MAILBOX_SIZE,
                        sr.CONTRACT_ACTION_MAILBOX_SIZE),
                       ("HOUSING_EXTENSION_OFF", HOUSING_EXTENSION_OFF,
                        sr.HOUSING_EXTENSION_OFF),
                         ("HOUSING_SNAPSHOT_SIZE", HOUSING_SNAPSHOT_SIZE,
                          sr.HOUSING_SNAPSHOT_SIZE),
                         ("HOUSING_PROFILE_OFF", HOUSING_PROFILE_OFF,
                          sr.HOUSING_PROFILE_OFF),
                         ("HOUSING_PROFILE_SIZE", HOUSING_PROFILE_SIZE,
                          sr.HOUSING_PROFILE_SIZE),
                         ("HOUSING_ACTION_MAILBOX_OFF", HOUSING_ACTION_MAILBOX_OFF,
                          sr.HOUSING_ACTION_MAILBOX_OFF),
                         ("HOUSING_ACTION_MAILBOX_SIZE", HOUSING_ACTION_MAILBOX_SIZE,
                          sr.HOUSING_ACTION_MAILBOX_SIZE),
                         ("HOUSING_ACTION_RESULT_OFF", HOUSING_ACTION_RESULT_OFF,
                          sr.HOUSING_ACTION_RESULT_OFF),
                         ("HOUSING_ACTION_RESULT_SIZE", HOUSING_ACTION_RESULT_SIZE,
                          sr.HOUSING_ACTION_RESULT_SIZE),
                       ("CRAFTING_SESSION_OFF", CRAFTING_SESSION_OFF,
                        sr.CRAFTING_SESSION_OFF),
                        ("CRAFTING_SESSION_SIZE", CRAFTING_SESSION_SIZE,
                         sr.CRAFTING_SESSION_SIZE),
                        ("CRAFTING_OPERATION_OFF", CRAFTING_OPERATION_OFF,
                         sr.CRAFTING_OPERATION_OFF),
                        ("CRAFTING_OPERATION_SIZE", CRAFTING_OPERATION_SIZE,
                         sr.CRAFTING_OPERATION_SIZE),
                        ("CRAFTING_CONFIRMATION_OFF", CRAFTING_CONFIRMATION_OFF,
                         sr.CRAFTING_CONFIRMATION_OFF),
                        ("CRAFTING_CONFIRMATION_SIZE", CRAFTING_CONFIRMATION_SIZE,
                         sr.CRAFTING_CONFIRMATION_SIZE),
                        ("SELECTION_INDICATOR_OFF", SELECTION_INDICATOR_OFF,
                         sr.SELECTION_INDICATOR_OFF),
                        ("APPRAISAL_REQUEST_OFF", APPRAISAL_REQUEST_OFF,
                         sr.APPRAISAL_REQUEST_OFF),
                        ("APPRAISAL_ACK_OFF", APPRAISAL_ACK_OFF, sr.APPRAISAL_ACK_OFF),
                        ("BUFF_SPLIT_OFF", BUFF_SPLIT_OFF, sr.BUFF_SPLIT_OFF),
                        ("SPELL_FAVORITE_REQUEST_OFF", SPELL_FAVORITE_REQUEST_OFF,
                         sr.SPELL_FAVORITE_REQUEST_OFF),
                        ("SPELL_FAVORITE_ACK_OFF", SPELL_FAVORITE_ACK_OFF, sr.SPELL_FAVORITE_ACK_OFF),
                        ("WORLD_NAME_REQUEST_OFF", WORLD_NAME_REQUEST_OFF, sr.WORLD_NAME_REQUEST_OFF),
                        ("WORLD_NAME_ACK_OFF", WORLD_NAME_ACK_OFF, sr.WORLD_NAME_ACK_OFF),
                        ("BOOK_OFF", BOOK_OFF, sr.BOOK_OFF),
                        ("BOOK_SIZE", BOOK_SIZE, sr.BOOK_SIZE),
                        ("BOOK_TEXT_OFF", BOOK_TEXT_OFF, sr.BOOK_TEXT_OFF),
                        ("ITEM_INSCRIPTION_OFF", ITEM_INSCRIPTION_OFF, sr.ITEM_INSCRIPTION_OFF),
                        ("INSCRIPTION_OFF", INSCRIPTION_OFF, sr.INSCRIPTION_OFF),
                        ("ITEM_LINES_OFF", ITEM_LINES_OFF, sr.ITEM_LINES_OFF),
                         ("ORIGINAL_VIEW_SKY_OFF", ORIGINAL_VIEW_SKY_OFF, sr.ORIGINAL_VIEW_SKY_OFF),
                         ("ORIGINAL_VIEW_SKY_SIZE", ORIGINAL_VIEW_SKY_SIZE, sr.ORIGINAL_VIEW_SKY_SIZE),
                           ("ORIGINAL_VIEW_ENTITIES_OFF", ORIGINAL_VIEW_ENTITIES_OFF, sr.ORIGINAL_VIEW_ENTITIES_OFF),
                           ("ORIGINAL_VIEW_ENTITIES_SIZE", ORIGINAL_VIEW_ENTITIES_SIZE, sr.ORIGINAL_VIEW_ENTITIES_SIZE),
                         ("ORIGINAL_VIEW_SKY_PARTICLES_OFF", ORIGINAL_VIEW_SKY_PARTICLES_OFF,
                          sr.ORIGINAL_VIEW_SKY_PARTICLES_OFF),
                         ("ORIGINAL_VIEW_SKY_PARTICLES_SIZE", ORIGINAL_VIEW_SKY_PARTICLES_SIZE,
                          sr.ORIGINAL_VIEW_SKY_PARTICLES_SIZE),
                         ("ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF", ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF,
                          sr.ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF),
                        ("TOTAL", TOTAL, sr.TOTAL)]
    bad = [(n, a, b) for n, a, b in pairs if a != b]
    return (not bad), bad


# ============================================================================
# MCP-owned in-world action mailbox (ADR 0043, protocol v90).
#
# These logic functions replace the historical Frida-backed action tools: instead
# of attaching Frida and calling client functions through rpc.exports, they write
# one action into the AcActionExtension mailbox (shared memory) that the injected
# bridge consumes on its EndScene pump and dispatches natively, then they read the
# bridge-echoed terminal result. So an agent can select/use/appraise, cast, send
# chat/admin commands, change combat mode, log out to character select, capture a
# frame, and set a lighting phase with ONLY the injected bridge -- no Frida attach.
# The write-view / input-mutex / request-id helpers are shared with the pre-world
# mailbox above; the seqlock discipline is documented on AcActionExtension in
# shared/include/ac_bridge_protocol.h.
