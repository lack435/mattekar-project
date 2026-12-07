#!/usr/bin/env python3
"""Synthetic AC1Bridge.State writer -- offline UE mirror testing.

Creates the bridge shared-memory section in the Local\\ namespace and publishes
synthetic frames using the same double-buffer + seqlock layout the injected
bridge writes (shared/include/ac_bridge_protocol.h). Purpose:
verify UE mirror features (spawns, animation fallbacks, placement variants,
texture overrides) in PIE without a live ACE server or an injected client --
the UE reader tries Global\\ first and falls back to Local\\, so it attaches to
this section whenever no real bridge is running.

What the UE mirror needs from a frame (AcBridgeSubsystem gates):
  * control.magic/version must match (checked on connect and per-read)
  * header.frame_index must keep advancing (3 s stall => writer presumed dead)
  * AC_FRAME_IN_WORLD must be set, and a player object must be present
so this tool always publishes a player object and keeps a steady frame rate.

Quick start (default scene: player + one test object 3 m ahead):
    python bridge/tools/shmem_write.py
    python bridge/tools/shmem_write.py --setup 0x020003E6 --anim-state 0
    python bridge/tools/shmem_write.py --orbit 2.5          # test object circles
    python bridge/tools/shmem_write.py --scene my_scene.json
    python bridge/tools/shmem_write.py --dump-scene > my_scene.json

Verify what it publishes with the normal readers (both fall back to Local\\):
    python bridge/tools/shmem_read.py --objects 8
    python mcp/ac_mcp_server.py --selftest

Motivating case (feat/object-default-anim): a synthetic object with a
default-anim setup (e.g. 0x020003E6) and anim_state 0 lets PIE prove the
looping DefaultAnimation fallback visually.

On Ctrl+C (or --duration expiry) it publishes one last frame with zero objects
and AC_FRAME_IN_WORLD cleared, so the UE mirror despawns cleanly instead of
waiting out the writer-stall timeout.
"""
import argparse
import ctypes
import json
import math
import mmap
import os
import struct
import sys
import time
from ctypes import wintypes

# Layout comes from shmem_read.py (same dir) -- the ONE maintained python mirror
# of ac_bridge_protocol.h -- so this tool can never drift on its own (the PR #167
# lesson: probe tools with copied constants froze at v9 while the contract moved).
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shmem_read import (NAMES, MAGIC, PROTOCOL_VERSION, MAX_OBJECTS, OBJ_SIZE,
                        MAX_OVERRIDES, OVR_SIZE, MAX_PART_SWAPS, SWAP_SIZE,
                        FRAME_HDR, OVR_OFF, SWAP_OFF, FRAME_SIZE, CONTROL_SIZE,
                        INPUT_OFF, TOTAL)

NAME_GLOBAL, NAME_LOCAL = NAMES[0], NAMES[1]
OBJ_OFF = FRAME_HDR

# AcObject: object_id, flags, setup_id, cell_id, origin(3f), rotation(w,x,y,z),
# velocity(3f), anim_state, scale, anim_speed, action_seq, placement_id,
# aux_cmds (v14), side_speed (v14), turn_speed (v14), and the v39 authoritative
# playback DID/frame/rate/range/generation/flags, then v48 item MaterialType/flags.
# The calcsize assert ties this format to the imported layout: if the contract
# adds AcObject fields, OBJ_SIZE moves and this fails loudly until the format
# (and pack call below) learns the new fields.
OBJ_FMT = "<4I3f4f3fIffIIIffIffiiIIIII"
assert struct.calcsize(OBJ_FMT) == OBJ_SIZE, \
    "OBJ_FMT is stale vs shmem_read.OBJ_SIZE -- add the new AcObject fields here"

# AcFrameFlags
FRAME_IN_WORLD = 1 << 1
# AcObjectFlags (names accepted in scene JSON)
OBJ_FLAGS = {"player": 1, "creature": 2, "item": 4, "door": 8, "visible": 16,
             "solid": 32, "nodraw": 64, "lights_active": 128,
             "static_placement": 256}
# AcLightingFlags
LIGHT_STATE_VALID = 1 << 0
LIGHT_AMBIENT_VALID = 1 << 2

# Live-verified Holtburg spot (re/offsets/globals.md): landblock 0xA9B4,
# origin (84.0, 7.1, 94.0), outdoor cell index 1 + int(84/24)*8 + int(7.1/24) = 0x19.
DEFAULT_CELL = 0xA9B40019
DEFAULT_PLAYER_POS = (84.0, 7.1, 94.0)


def parse_num(v):
    """Accept int, float, or '0x...' hex string (scene JSON convenience)."""
    if isinstance(v, str):
        return int(v, 0)
    return v


def parse_flags(v):
    if isinstance(v, list):
        f = 0
        for name in v:
            try:
                f |= OBJ_FLAGS[name.lower()]
            except KeyError:
                sys.exit("unknown object flag %r (want %s)" % (name, "/".join(OBJ_FLAGS)))
        return f
    return parse_num(v)


def yaw_quat(yaw_deg):
    """Pure Z-axis rotation quaternion (w, x, y, z)."""
    h = math.radians(yaw_deg) * 0.5
    return (math.cos(h), 0.0, 0.0, math.sin(h))


def norm_object(d, default_cell):
    """Normalize one scene-JSON object entry into plain numeric fields."""
    rot = d.get("rot")
    if rot is None:
        rot = yaw_quat(float(d.get("yaw_deg", 0.0)))
    return {
        "id": parse_num(d["id"]),
        "weenie_class_id": parse_num(d.get("weenie_class_id", 0)),
        "flags": parse_flags(d.get("flags", ["visible"])),
        "setup": parse_num(d["setup"]),
        "cell": parse_num(d.get("cell", default_cell)),
        "pos": [float(c) for c in d["pos"]],
        "rot": [float(c) for c in rot],
        "vel": [float(c) for c in d.get("vel", (0.0, 0.0, 0.0))],
        "anim_state": parse_num(d.get("anim_state", 0)),
        "scale": float(d.get("scale", 1.0)),
        "anim_speed": float(d.get("anim_speed", 0.0)),
        "placement": parse_num(d.get("placement", 0)),
        "aux_cmds": parse_num(d.get("aux_cmds", 0)),
        "side_speed": float(d.get("side_speed", 0.0)),   # v14: in-place strafe (neg = left)
        "turn_speed": float(d.get("turn_speed", 0.0)),   # v14: in-place turn (neg = left)
        "playback_anim_id": parse_num(d.get("playback_anim_id", 0)),
        "playback_frame": float(d.get("playback_frame", 0.0)),
        "playback_framerate": float(d.get("playback_framerate", 0.0)),
        "playback_low_frame": int(d.get("playback_low_frame", 0)),
        "playback_high_frame": int(d.get("playback_high_frame", 0)),
        "playback_seq": parse_num(d.get("playback_seq", 0)),
        "playback_flags": parse_num(d.get("playback_flags", 0)),
        "item_material_type": parse_num(d.get("item_material_type", 0)),
        "material_flags": parse_num(d.get(
            "material_flags", 1 if parse_num(d.get("item_material_type", 0)) else 0)),
        # optional motion: circle around the base pos (exercises interpolation,
        # velocity, and locomotion-vs-anim_speed handling in the mirror)
        "orbit": d.get("orbit"),
        "action_seq": 0,
    }


def norm_part_swap(d):
    """Normalize one v48 part record, preserving backward-compatible scene defaults."""
    source_item_id = parse_num(d.get("source_item_id", 0))
    source_material_type = parse_num(d.get("source_material_type", 0))
    default_flags = (1 if source_item_id else 0) | (2 if source_material_type else 0)
    return (
        parse_num(d["object_id"]),
        parse_num(d["part_index"]),
        parse_num(d["gfx_did"]),
        source_item_id,
        source_material_type,
        parse_num(d.get("source_flags", default_flags)),
    )


def default_scene(args):
    player = {
        "id": "0x50000001", "setup": "0x02000001", "pos": list(DEFAULT_PLAYER_POS),
        "flags": ["player", "creature", "visible"],
    }
    target = {
        "id": "0x80000001", "setup": args.setup,
        "pos": [DEFAULT_PLAYER_POS[0], DEFAULT_PLAYER_POS[1] + 3.0, DEFAULT_PLAYER_POS[2]],
        "anim_state": args.anim_state, "anim_speed": args.anim_speed,
        "placement": args.placement, "yaw_deg": 180,
        "side_speed": args.side_speed, "turn_speed": args.turn_speed,
    }
    if args.orbit > 0:
        target["orbit"] = {"radius": args.orbit, "period": args.orbit_period}
    return {"cell_id": "0x%08X" % DEFAULT_CELL, "objects": [player, target],
            "overrides": [], "part_swaps": []}


def load_scene(args):
    if args.scene:
        with open(args.scene, "r", encoding="ascii") as fh:
            raw = json.load(fh)
    else:
        raw = default_scene(args)
    default_cell = parse_num(raw.get("cell_id", DEFAULT_CELL))
    objs = [norm_object(d, default_cell) for d in raw.get("objects", [])]
    if not objs:
        sys.exit("scene has no objects")
    if len(objs) > MAX_OBJECTS:
        sys.exit("scene has %d objects (max %d)" % (len(objs), MAX_OBJECTS))
    players = [o for o in objs if o["flags"] & OBJ_FLAGS["player"]]
    if len(players) != 1:
        sys.exit("scene must have exactly one object with the 'player' flag (found %d)"
                 % len(players))
    ovrs = [(parse_num(d["object_id"]), parse_num(d["old_tex"]), parse_num(d["new_tex"]))
            for d in raw.get("overrides", [])]
    swaps = [norm_part_swap(d) for d in raw.get("part_swaps", [])]
    if len(ovrs) > MAX_OVERRIDES or len(swaps) > MAX_PART_SWAPS:
        sys.exit("too many overrides/part_swaps for one frame")
    return objs, players[0], ovrs, swaps


def probe_section(name):
    """True if a section with this name already exists (open-existing probe)."""
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    k32.CloseHandle.argtypes = (wintypes.HANDLE,)
    h = k32.OpenFileMappingW(0x0004, False, name)  # FILE_MAP_READ
    if h:
        k32.CloseHandle(h)
        return True
    return False


def pack_argb(r, g, b):
    def q(c):
        return max(0, min(255, int(round(c * 255.0))))
    return 0xFF000000 | (q(r) << 16) | (q(g) << 8) | q(b)


class Writer:
    def __init__(self, mm):
        self.mm = mm
        self.seqs = [0, 0]      # per-buffer seqlock counters (buffers start zeroed)
        self.active = 0
        self.frame_index = 0

    def publish(self, objs, player_id, ovrs, swaps, camera, lighting, in_world=True):
        mm = self.mm
        back = 1 - self.active
        base = CONTROL_SIZE + back * FRAME_SIZE
        self.frame_index += 1
        # seqlock: odd = write in progress. Single writer; CPython executes these
        # stores in order and x86 TSO keeps them ordered for the reader.
        seq = self.seqs[back] + 1
        struct.pack_into("<I", mm, base, seq)
        struct.pack_into("<3I", mm, base + 4, len(objs), player_id,
                         FRAME_IN_WORLD if in_world else 0)
        struct.pack_into("<Q", mm, base + 16, self.frame_index)
        struct.pack_into("<3f4ffII", mm, base + 24, *camera)
        struct.pack_into("<4I", mm, base + 64, len(ovrs), len(swaps), 0, 0)
        struct.pack_into("<d3f3IfIfI", mm, base + 80, *lighting)
        blob = bytearray(len(objs) * OBJ_SIZE)
        for i, o in enumerate(objs):
            struct.pack_into(OBJ_FMT, blob, i * OBJ_SIZE,
                             o["id"], o["flags"], o["setup"], o["cell"],
                             o["pos"][0], o["pos"][1], o["pos"][2],
                             o["rot"][0], o["rot"][1], o["rot"][2], o["rot"][3],
                             o["vel"][0], o["vel"][1], o["vel"][2],
                             o["anim_state"], o["scale"], o["anim_speed"],
                             o["action_seq"], o["placement"],
                             o["aux_cmds"], o["side_speed"], o["turn_speed"],
                             o["playback_anim_id"], o["playback_frame"], o["playback_framerate"],
                             o["playback_low_frame"], o["playback_high_frame"],
                             o["playback_seq"], o["playback_flags"],
                             o["item_material_type"], o["material_flags"], o["weenie_class_id"])
        mm[base + OBJ_OFF:base + OBJ_OFF + len(blob)] = blob
        for i, (oid, old, new) in enumerate(ovrs):
            struct.pack_into("<3I", mm, base + OVR_OFF + i * OVR_SIZE, oid, old, new)
        for i, swap in enumerate(swaps):
            struct.pack_into("<6I", mm, base + SWAP_OFF + i * SWAP_SIZE, *swap)
        struct.pack_into("<I", mm, base, seq + 1)   # even = consistent
        self.seqs[back] = seq + 1
        struct.pack_into("<I", mm, 8, back)         # control.active_index: flip
        self.active = back


def read_input(mm):
    """(seq, flags, buttons, turn_rate, desired_heading) from the AcInput block."""
    return struct.unpack_from("<3I2f", mm, INPUT_OFF)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--scene", help="scene JSON file (see --dump-scene for the shape)")
    ap.add_argument("--dump-scene", action="store_true",
                    help="print the default scene as JSON and exit (edit + pass via --scene)")
    ap.add_argument("--setup", type=lambda s: int(s, 0), default=0x020003E6,
                    help="test-object setup id for the default scene (default 0x020003E6)")
    ap.add_argument("--anim-state", type=lambda s: int(s, 0), default=0,
                    help="test-object anim_state (default 0 = exercise the "
                         "DefaultAnimation fallback)")
    ap.add_argument("--anim-speed", type=float, default=0.0,
                    help="test-object anim_speed (0 = idle; reader plays at rate 1.0)")
    ap.add_argument("--placement", type=lambda s: int(s, 0), default=0,
                    help="test-object placement_id (0=Default, 101=Resting, ...)")
    ap.add_argument("--side-speed", type=float, default=0.0,
                    help="test-object v14 in-place strafe play-rate (negative = left; "
                         "drives the UE SideStepRight cycle)")
    ap.add_argument("--turn-speed", type=float, default=0.0,
                    help="test-object v14 in-place turn play-rate (negative = left; "
                         "drives the UE TurnRight cycle)")
    ap.add_argument("--orbit", type=float, default=0.0, metavar="RADIUS_M",
                    help="make the test object circle its spawn point (exercises "
                         "interpolation + velocity)")
    ap.add_argument("--orbit-period", type=float, default=8.0,
                    help="seconds per orbit revolution (default 8)")
    ap.add_argument("--action-every", type=float, default=0.0, metavar="SECONDS",
                    help="bump action_seq on non-player objects every N seconds "
                         "(tests one-shot action re-trigger)")
    ap.add_argument("--rate", type=float, default=30.0, help="publish rate in Hz (default 30)")
    ap.add_argument("--duration", type=float, default=0.0,
                    help="stop after N seconds (default: run until Ctrl+C)")
    ap.add_argument("--show-input", action="store_true",
                    help="echo AcInput (UE -> client channel) changes to stdout")
    ap.add_argument("--force", action="store_true",
                    help="run even if an AC1Bridge.State section already exists")
    args = ap.parse_args()

    if args.dump_scene:
        print(json.dumps(default_scene(args), indent=2))
        return 0

    objs, player, ovrs, swaps = load_scene(args)

    # Refuse to fight a real bridge: UE readers try Global\ first, so synthetic
    # Local\ frames would be ignored -- and a pre-existing Local\ section means
    # another writer instance is already publishing.
    if probe_section(NAME_GLOBAL) and not args.force:
        sys.exit("%s already exists -- a live bridge is publishing and UE readers\n"
                 "prefer Global, so synthetic frames would be ignored. Close the\n"
                 "client (gracefully!) first, or pass --force." % NAME_GLOBAL)
    if probe_section(NAME_LOCAL) and not args.force:
        sys.exit("%s already exists -- another writer instance? Pass --force to\n"
                 "attach to it anyway." % NAME_LOCAL)

    # Create (or attach to, under --force) the section. Local\ is per-logon-session,
    # which is exactly right for PIE on the same desktop; no privilege needed.
    try:
        mm = mmap.mmap(-1, TOTAL, tagname=NAME_LOCAL, access=mmap.ACCESS_WRITE)
    except OSError as e:
        sys.exit("mapping %s (%d bytes) failed: %s\n(a pre-existing section of a "
                 "different size -- stale writer at another protocol version?)"
                 % (NAME_LOCAL, TOTAL, e))

    # Control block, exactly as the bridge's MapSharedState fills it.
    struct.pack_into("<6I", mm, 0, MAGIC, PROTOCOL_VERSION, 0, os.getpid(),
                     MAX_OBJECTS,
                     1 | 2)  # status: 1=mapped, 2=hook installed (mimic healthy)

    w = Writer(mm)

    # Camera behind the player, forward = local +Y (identity quat looks +Y).
    px, py, pz = player["pos"]
    camera = (px, py - 5.0, pz + 1.8, 1.0, 0.0, 0.0, 0.0, 60.0, 1, player["cell"])
    sun_len = 0.635  # live mid-day intensity factor (protocol header note)
    sd = (0.2, 0.3, 0.9)
    sn = math.sqrt(sum(c * c for c in sd))
    ambient_level = 0.4
    ambient_source = (0.35, 0.38, 0.45)
    ambient_source_color = pack_argb(*ambient_source)
    lighting_base = (
        (sd[0] / sn * sun_len, sd[1] / sn * sun_len, sd[2] / sn * sun_len),
        pack_argb(1.0, 0.96, 0.88),   # sun_color
        pack_argb(*(c * ambient_level for c in ambient_source)),  # ambient_color
        LIGHT_STATE_VALID | LIGHT_AMBIENT_VALID,
        ambient_level,
    )

    # Floor at 1 Hz: the UE mirror declares the writer dead if frame_index idles
    # for 3 s (WriterStallTimeoutSeconds), so slower rates would look like a stall.
    rate = max(args.rate, 1.0)
    if rate != args.rate:
        print("[shmem_write] --rate %g clamped to %g Hz (UE stall timeout is 3 s)"
              % (args.rate, rate))
    period = 1.0 / rate
    t0 = time.monotonic()
    next_action = t0 + args.action_every if args.action_every > 0 else None
    last_in = None
    print("[shmem_write] publishing %d object(s) to %s at %g Hz (protocol v%d)"
          % (len(objs), NAME_LOCAL, rate, PROTOCOL_VERSION))
    print("[shmem_write] player 0x%08X @ cell 0x%08X (%.1f, %.1f, %.1f); Ctrl+C to stop"
          % (player["id"], player["cell"], px, py, pz))
    try:
        while True:
            now = time.monotonic()
            t = now - t0
            if args.duration > 0 and t >= args.duration:
                break
            for o in objs:
                orb = o.get("orbit")
                if orb:
                    r = float(orb.get("radius", 2.0))
                    T = max(float(orb.get("period", 8.0)), 0.1)
                    a = 2.0 * math.pi * t / T
                    bx, by, bz = o.setdefault("_base", list(o["pos"]))
                    o["pos"] = [bx + r * math.cos(a), by + r * math.sin(a), bz]
                    av = 2.0 * math.pi / T
                    o["vel"] = [-r * av * math.sin(a), r * av * math.cos(a), 0.0]
                    # face along the velocity: AC forward is +Y, so yaw so that
                    # +Y maps onto the tangent direction
                    yaw = math.degrees(math.atan2(o["vel"][1], o["vel"][0])) - 90.0
                    o["rot"] = list(yaw_quat(yaw))
            if next_action is not None and now >= next_action:
                for o in objs:
                    if not (o["flags"] & OBJ_FLAGS["player"]):
                        o["action_seq"] = (o["action_seq"] + 1) & 0xFFFFFFFF
                next_action = now + args.action_every
                print("[shmem_write] t=%.1fs action_seq bumped" % t)
            lighting = (1000.0 + t,) + (lighting_base[0][0], lighting_base[0][1],
                                          lighting_base[0][2]) + lighting_base[1:] + \
                (0, 0.0, ambient_source_color)
            w.publish(objs, player["id"], ovrs, swaps, camera, lighting)
            if args.show_input:
                cur = read_input(mm)
                if last_in is None or cur[1:3] != last_in[1:3] or \
                        abs(cur[4] - last_in[4]) > 1.0:
                    print("[shmem_write] input seq=%d flags=0x%X buttons=0x%X "
                          "turn=%.2f heading=%.1f" % cur)
                last_in = cur
            time.sleep(period)
    except KeyboardInterrupt:
        pass
    finally:
        # Logout frame: zero objects, IN_WORLD clear -> the mirror despawns
        # immediately instead of waiting out the 3 s writer-stall timeout.
        w.publish([], 0, [], [], camera,
                  (0.0, 0.0, 0.0, 0.0, 0, 0, 0, 0.0, 0, 0.0, 0), in_world=False)
        print("[shmem_write] published logout frame (frame_index %d); exiting"
              % w.frame_index)
        mm.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
