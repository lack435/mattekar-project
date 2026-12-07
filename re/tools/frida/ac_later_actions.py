#!/usr/bin/env python3
"""Ground the semantics of the client's "later actions" (sit, animation emotes,
text emote) against the live retail client, producing reproducible timestamped
captures.

This is an EVIDENCE tool, not a feature. It attaches read-only first, checks each
address's live prologue before hooking it, matches the SetMotion prologue against
its known signature before calling it, schedules active calls on the game main
thread (EndScene primary, Client::UseTime fallback), and always leaves the
character standing. It never task-kills the client.

Requires the opt-in RE toolchain (frida). Run with the interpreter that has frida
installed, e.g.:

  py ac_later_actions.py verify
  py ac_later_actions.py sit            --seconds 4 --log sit.jsonl
  py ac_later_actions.py harvest-emotes --seconds 30 --log emotes.jsonl
  py ac_later_actions.py emote-test 0x41000042 --from emotes.jsonl
  py ac_later_actions.py text-emote     --seconds 30 --log text.jsonl

Nothing here should be treated as proven unless it appears in this tool's own
capture output.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not importable -- run with the RE toolchain interpreter (setup --with-re)")

import _load  # sibling: resolves later_actions_probe.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
PROBE = "later_actions_probe"
TARGET = "acclient.exe"

# Motion command ids treated as KNOWN inputs to this tool. Sit is the id under
# test (objective 1). WalkForward is an already-established locomotion id, used
# only as a movement-interruption stimulus during the sit matrix. Emote ids are
# NEVER hardcoded here -- emote-test refuses any id not present in a capture file.
SIT_MOTION = 0x41000013
WALK_FORWARD = 0x45000005
READY_STAND = 0x41000003  # neutral standing stance; issuing it (fOn=1) is how the
                          # character LEAVES sit -- SetMotion(sit, fOn=0) does NOT
                          # stand (proven live; see re/offsets/later-actions.md).


def ts() -> str:
    return time.strftime("%Y-%m-%dT%H:%M:%S", time.localtime()) + f".{int(time.time() * 1000) % 1000:03d}"


class Log:
    """Line logger: human line to stdout, structured record to an optional JSONL."""

    def __init__(self, path: str | None):
        self.fh = open(path, "w", encoding="ascii") if path else None

    def event(self, kind: str, **fields) -> None:
        rec = {"host_ts": ts(), "kind": kind, **fields}
        if self.fh:
            self.fh.write(json.dumps(rec, sort_keys=True) + "\n")
            self.fh.flush()
        detail = " ".join(f"{k}={_short(v)}" for k, v in fields.items())
        print(f"[{rec['host_ts']}] {kind}: {detail}")

    def close(self) -> None:
        if self.fh:
            self.fh.close()


def _short(v) -> str:
    s = json.dumps(v, sort_keys=True) if not isinstance(v, str) else v
    return s if len(s) <= 200 else s[:197] + "..."


class Probe:
    # "pump" streams the EndScene resolve result: a failure demotes the probe to the
    # <1/s UseTime fallback, which is worth seeing in the capture rather than inferring
    # from suspiciously slow calls.
    def __init__(self, log: Log,
                 stream_kinds=("setmotion", "emote", "watch", "callerr", "warn", "pump")):
        self.log = log
        self.stream_kinds = set(stream_kinds)
        self.session = None
        self.script = None

    def _on_message(self, message, data) -> None:
        if message.get("type") == "send":
            payload = message.get("payload") or {}
            k = payload.get("type")
            if k in self.stream_kinds:
                self.log.event("probe." + str(k), **{x: payload[x] for x in payload if x != "type"})
        elif message.get("type") == "error":
            self.log.event("probe.error", desc=message.get("description", ""),
                           stack=message.get("stack", ""))

    def open(self) -> "Probe":
        # Attach to this checkout's client by pid (never spawn, never kill, never by name: with
        # two checkouts on the machine the first acclient.exe could be the other one's, #4718).
        try:
            self.session, pid = ac_frida_target.attach_with_pid()
        except ac_frida_target.AmbiguousClient as exc:
            raise SystemExit(str(exc))
        except frida.ProcessNotFoundError:
            raise SystemExit(f"{TARGET} is not running -- start + log a character in-world first")
        self.log.event("attach", target=TARGET, pid=pid)
        # read_script resolves the probe's `// #include _endscene.js`; loading the raw
        # file would leave the marker an inert comment and the EndScene pump unbuilt.
        self.script = self.session.create_script(_load.read_script(PROBE, HERE))
        self.script.on("message", self._on_message)
        self.script.load()
        return self

    @property
    def rpc(self):
        return self.script.exports_sync

    def close(self) -> None:
        # Clean detach only. The client keeps running; we never close/kill it.
        try:
            if self.script:
                self.script.unload()
        except Exception:
            pass
        try:
            if self.session:
                self.session.detach()
        except Exception:
            pass
        self.log.event("detach", note="clean detach; client left running")


def _prologue(probe: Probe, name: str, rva_hex: str, count: int = 14) -> list[dict]:
    insns = probe.rpc.disasm(rva_hex, count)
    probe.log.event("prologue", fn=name, rva=rva_hex, insns=insns)
    return insns


def _sane_prologue(insns: list[dict]) -> bool:
    # Conservative anti-garbage gate: the whole window decoded cleanly (no capstone
    # error, which is what hitting a mid-instruction/bogus address produces), and
    # the first instruction is a normal function entry. This does NOT "prove" the
    # function is what we think -- it only guards against hooking/calling a bogus
    # address (which crashes the client). Semantic proof comes from live capture.
    if not insns or any("error" in i for i in insns):
        return False
    first = insns[0]["mnemonic"]
    return first in ("push", "mov", "sub", "lea", "xor", "test", "cmp", "call", "jmp", "and", "movzx")


# The live-verified SetMotion prologue signature (first bytes). Sanity is not enough
# for an address we CALL: a stale RVA can decode cleanly and start with an allowed
# mnemonic, so we match the actual bytes before ever invoking it.
_SETMOTION_SIG = ("8b 41 08", "81 ec 0c 01 00 00", "85 c0")


def _is_setmotion(insns: list[dict]) -> bool:
    if not _sane_prologue(insns) or len(insns) < 3:
        return False
    return (insns[0].get("bytes") == _SETMOTION_SIG[0]
            and insns[1].get("bytes") == _SETMOTION_SIG[1]
            and insns[2].get("bytes") == _SETMOTION_SIG[2])


def cmd_verify(probe: Probe, args) -> int:
    info = probe.rpc.info()
    probe.log.event("info", **info)
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="no player object -- not in world")
        return 2
    _prologue(probe, "SetMotion", "0x18C140")
    _prologue(probe, "Client::UseTime", "0x11FA0")
    _prologue(probe, "DoEmote_candidate", "0x1798A0")
    _prologue(probe, "EmoteEvent_candidate", "0x2A4F40")
    inst = probe.rpc.find_cmd_interp()
    probe.log.event("cmdinterp", **inst)
    probe.log.event("player_state", **probe.rpc.player_state())
    probe.log.event("combat_mode", **(probe.rpc.combat_mode() or {"mode": None}))
    ok = bool(inst.get("instance"))
    probe.log.event("verify_result", ok=ok)
    return 0 if ok else 1


def _require_instance(probe: Probe) -> str:
    inst = probe.rpc.find_cmd_interp()
    probe.log.event("cmdinterp", **inst)
    if not inst.get("instance"):
        raise SystemExit("ACCmdInterp instance not found (in world?)")
    return inst["instance"]


def _snap(probe: Probe, tag: str) -> dict:
    st = probe.rpc.player_state()
    probe.log.event("state." + tag, **st)
    return st


def cmd_sit(probe: Probe, args) -> int:
    info = probe.rpc.info()
    probe.log.event("info", **info)
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="not in world")
        return 2
    pro = _prologue(probe, "SetMotion", "0x18C140")
    if not _is_setmotion(pro):
        probe.log.event("abort", why="SetMotion prologue does not match known signature -- will not call")
        return 1
    pump = probe.rpc.install_pump()
    probe.log.event("pump", **pump)
    if not pump.get("ok"):
        # No main-thread drain -> active calls would never execute (and the sync RPC
        # could wedge). Abort BEFORE moving the character; nothing has changed yet.
        probe.log.event("abort", why="no main-thread pump installed; refusing to issue active calls")
        return 1
    inst = _require_instance(probe)
    # Capture the client's own SetMotion traffic across the whole run (so an
    # operator-driven sit/stand, if any, is recorded alongside our calls).
    probe.rpc.capture_on()
    # Downstream watch: what SetMotion dispatches into. These are prologue-gated
    # then armed so the sit ON/OFF cascade is observable (the player-position
    # fields alone are blind to an in-place motion/animation state).
    for name, rva, argc in (("SendDoMovementEvent", "0x18C060", 3),
                            ("DoInterpretedMotion", "0x10F540", 3)):
        if _sane_prologue(_prologue(probe, name, rva)):
            probe.log.event("arm_watch", **probe.rpc.arm_watch(rva, name, argc))
        else:
            probe.log.event("skip_watch", fn=name, why="prologue failed sanity gate")

    def sit(on: int, tag: str) -> None:
        r = probe.rpc.call_set_motion(inst, SIT_MOTION, on)
        probe.log.event("call.set_motion." + tag, **r)

    try:
        _snap(probe, "baseline")
        probe.log.event("combat_mode.baseline", **(probe.rpc.combat_mode() or {}))

        # (a) ON only
        sit(1, "on")
        time.sleep(0.5)
        _snap(probe, "after_on")

        # (b) sustained ON: hold with NO further calls to see if one call persists
        probe.log.event("phase", name="sustained_hold", seconds=args.seconds)
        deadline = time.time() + args.seconds
        while time.time() < deadline:
            time.sleep(max(args.seconds / 4.0, 0.5))
            _snap(probe, "sustained")

        # (c) movement interruption while seated (established locomotion id)
        probe.log.event("phase", name="movement_interruption", stim="WalkForward")
        r = probe.rpc.call_set_motion(inst, WALK_FORWARD, 1)
        probe.log.event("call.set_motion.walk_on", **r)
        time.sleep(0.8)
        _snap(probe, "during_walk")
        r = probe.rpc.call_set_motion(inst, WALK_FORWARD, 0)
        probe.log.event("call.set_motion.walk_off", **r)
        time.sleep(0.5)
        _snap(probe, "after_walk_off")

        # (d) explicit OFF -> should stand
        sit(0, "off")
        time.sleep(0.6)
        _snap(probe, "after_off")

        # (e) key-style short ON/OFF (tap)
        probe.log.event("phase", name="short_tap")
        sit(1, "tap_on")
        time.sleep(args.tap)
        sit(0, "tap_off")
        time.sleep(0.5)
        _snap(probe, "after_tap")

        probe.log.event("note", combat_interaction="observed in current stance only; forcing a "
                        "combat-mode change (weapon draw) was NOT exercised to avoid aggro on the "
                        "shared test server -- see report")
        probe.log.event("note", relog="NOT exercised: a relog would drop the operator's in-world "
                        "session; per-session instance re-resolution is demonstrated by find_cmd_interp")
    finally:
        # Guarantee STANDING + stop capture regardless of any error above. Standing
        # from sit requires issuing Ready (fOn=1) -- SetMotion(sit, 0) does not stand
        # (proven above). Stop any locomotion first, then force the neutral stance.
        try:
            probe.rpc.call_set_motion(inst, WALK_FORWARD, 0)
            probe.rpc.call_set_motion(inst, READY_STAND, 1)
        except Exception:
            pass
        caps = probe.rpc.capture_off()
        try:
            probe.rpc.disarm_watch()
        except Exception:
            pass
        probe.log.event("setmotion_capture_summary", count=len(caps), records=caps)
        final = _snap(probe, "final")
        if final.get("motion_cmd") != hex(READY_STAND):
            probe.log.event("warn", what="final stance not standing",
                            motion_cmd=final.get("motion_cmd"), expected=hex(READY_STAND),
                            action="reissue Ready manually: py ac_later_actions.py verify")
    return 0


def cmd_harvest_emotes(probe: Probe, args) -> int:
    info = probe.rpc.info()
    probe.log.event("info", **info)
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="not in world")
        return 2
    _prologue(probe, "SetMotion", "0x18C140")
    probe.rpc.capture_on()
    # Also watch the remote/server-driven object motion path so ambient retail
    # behavior (NPCs, other players) contributes real observed motion ids even
    # without local operator input. These stream as probe.watch (ecx = object).
    if _sane_prologue(_prologue(probe, "DoInterpretedMotion", "0x10F540")):
        probe.log.event("arm_watch", **probe.rpc.arm_watch("0x10F540", "DoInterpretedMotion", 1))
    probe.log.event("harvest_window_open", seconds=args.seconds,
                    instruction="perform emotes in the client now (menu or /emote) to capture "
                                "player-valid emote ids via SetMotion; ambient object motions are "
                                "captured passively via DoInterpretedMotion")
    time.sleep(args.seconds)
    caps = probe.rpc.capture_off()
    try:
        probe.rpc.disarm_watch()
    except Exception:
        pass
    # Emote motions are one-shot SetMotion(cmd, 1) calls; locomotion/sit use the
    # 0x45......./0x41000013 ids. Surface distinct ids seen for later triage.
    ids = {}
    for c in caps:
        ids.setdefault(c["motion"], {"count": 0, "fOn_seen": set()})
        ids[c["motion"]]["count"] += 1
        ids[c["motion"]]["fOn_seen"].add(c["fOn"])
    summary = {k: {"count": v["count"], "fOn_seen": sorted(v["fOn_seen"])} for k, v in ids.items()}
    probe.log.event("harvest_summary", distinct_ids=len(ids), ids=summary, total=len(caps))
    if not caps:
        probe.log.event("blocked", what="emote id harvest",
                        why="no SetMotion traffic observed in the window (no operator emote input)")
    return 0


def _ids_from_capture(path: str) -> set[str]:
    ids: set[str] = set()
    with open(path, "r", encoding="ascii") as fh:
        for line in fh:
            try:
                rec = json.loads(line)
            except ValueError:
                continue
            if rec.get("kind") == "probe.setmotion" and "motion" in rec:
                ids.add(rec["motion"].lower())
            if rec.get("kind") == "probe.watch" and rec.get("args"):
                ids.add(str(rec["args"][0]).lower())  # remote-object motion observed live
            if rec.get("kind") == "harvest_summary":
                ids.update(k.lower() for k in rec.get("ids", {}))
    return {("0x" + i[2:].zfill(8)) if i.startswith("0x") else i for i in ids}


def cmd_emote_test(probe: Probe, args) -> int:
    want = args.motion_id.lower()
    if not want.startswith("0x"):
        want = "0x" + want
    want = "0x" + want[2:].zfill(8)
    observed = _ids_from_capture(args.from_capture) if args.from_capture else set()
    if want not in observed:
        probe.log.event("refused", motion=want,
                        why="id was not observed in the provided capture; this tool never "
                            "calls guessed/unknown motion ids. Harvest it live first.")
        return 3
    info = probe.rpc.info()
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="not in world")
        return 2
    pro = _prologue(probe, "SetMotion", "0x18C140")
    if not _is_setmotion(pro):
        probe.log.event("abort", why="SetMotion prologue does not match known signature -- will not call")
        return 1
    pump = probe.rpc.install_pump()
    probe.log.event("pump", **pump)
    if not pump.get("ok"):
        probe.log.event("abort", why="no main-thread pump installed; refusing to issue active calls")
        return 1
    inst = _require_instance(probe)
    motion = int(want, 16)
    try:
        _snap(probe, "baseline")
        # ON-only: does the client return to idle autonomously (no OFF sent)?
        probe.log.event("phase", name="on_only", motion=want)
        probe.log.event("call.set_motion.on", **probe.rpc.call_set_motion(inst, motion, 1))
        for _ in range(int(args.seconds * 2)):
            time.sleep(0.5)
            _snap(probe, "on_only")
        # ON/OFF: explicit stop after a brief hold.
        probe.log.event("phase", name="on_off", motion=want)
        probe.log.event("call.set_motion.on", **probe.rpc.call_set_motion(inst, motion, 1))
        time.sleep(0.5)
        probe.log.event("call.set_motion.off", **probe.rpc.call_set_motion(inst, motion, 0))
        time.sleep(0.5)
        _snap(probe, "after_off")
    finally:
        # Stop the tested motion and force the neutral standing stance (Ready),
        # which is the proven way to return to idle from a stance/emote.
        try:
            probe.rpc.call_set_motion(inst, motion, 0)
            probe.rpc.call_set_motion(inst, READY_STAND, 1)
        except Exception:
            pass
        final = _snap(probe, "final")
        if final.get("motion_cmd") != hex(READY_STAND):
            probe.log.event("warn", what="final stance not standing",
                            motion_cmd=final.get("motion_cmd"), expected=hex(READY_STAND))
    return 0


def cmd_text_emote(probe: Probe, args) -> int:
    info = probe.rpc.info()
    probe.log.event("info", **info)
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="not in world")
        return 2
    # Passive only. Prologue-verify both candidates; arm capture only on those
    # that pass the sanity gate. NEVER call either function.
    armed = []
    for name, rva in (("DoEmote_candidate", "0x1798A0"), ("EmoteEvent_candidate", "0x2A4F40")):
        pro = _prologue(probe, name, rva)
        if _sane_prologue(pro):
            res = probe.rpc.arm_emote(rva, name)
            probe.log.event("arm_emote", **res)
            if res.get("ok"):
                armed.append(name)
        else:
            probe.log.event("skip_arm", fn=name, why="prologue failed sanity gate -- not hooked")
    if not armed:
        probe.log.event("blocked", what="text-emote capture", why="no candidate passed prologue gate")
        return 1
    probe.log.event("text_window_open", seconds=args.seconds, armed=armed,
                    instruction="trigger a text emote through NORMAL client behavior now "
                                "(type an emote in chat); the tool will not call the path itself")
    time.sleep(args.seconds)
    caps = probe.rpc.emote_dump()
    probe.rpc.disarm_emote()
    probe.log.event("text_capture_summary", count=len(caps), records=caps)
    if not caps:
        probe.log.event("blocked", what="text-emote runtime ABI",
                        why="no invocation observed (no operator emote input / no packet oracle); "
                            "reporting as blocked rather than inferring behavior")
    return 0


# --- Animation-emote table + one-shot verification ----------------------------

# MotionCommand family (high byte of the key): the emote hash keys are themselves
# MotionCommand values, and the family tells you the release contract.
_FAMILY = {0x13: "one-shot gesture (self-idles)", 0x43: "holdable -State (needs Ready to clear)",
           0x41: "stance (needs Ready to clear)", 0x12: "other"}


def _motion_family(mid: int) -> str:
    return _FAMILY.get((mid >> 24) & 0xFF, "unknown")


def _load_ace_motion_names(explicit: str | None) -> dict:
    """Best-effort id->name map from the repo's ACE MotionCommand enum (a project
    dependency, not authored here). Names are labels only; the IDs are the live
    ground truth. Degrades to {} if the file is not present."""
    candidates = []
    if explicit:
        candidates.append(explicit)
    root = HERE
    for _ in range(6):
        root = os.path.dirname(root)
        candidates.append(os.path.join(root, "ACE", "Source", "ACE.Entity", "Enum", "MotionCommand.cs"))
    for path in candidates:
        if path and os.path.isfile(path):
            names: dict = {}
            with open(path, "r", encoding="utf-8-sig", errors="ignore") as fh:
                for m in re.finditer(r"(\w+)\s*=\s*0x([0-9A-Fa-f]+)", fh.read()):
                    names.setdefault(int(m.group(2), 16), m.group(1))
            return names
    return {}


def _dump_emote_map(probe: Probe) -> list[dict]:
    """Parse ACCmdInterp::InitializeEmoteInputActionHash live: it is a straight run
    of hash.insert(&inputAction, &command) calls. Extract each (keyptr, valptr)
    pair for the dominant insert target and dereference them. The KEY is the
    player-usable emote MotionCommand (verified: emote-verify fires KEYs); the VALUE
    (mapped_command) is the internal command it maps to and is UNVERIFIED labeling.
    NOTE: the shared disasm() stops at the first `ret`; cmd_emote_map warns if the
    parsed pair count is implausibly low, so a relocated/restructured builder on a
    future build fails loudly instead of emitting a silently short table."""
    insns = probe.rpc.disasm(hex(0x18C340), 800)
    # dominant call target = the insert helper
    from collections import Counter
    calls = Counter(i.get("op", "") for i in insns if i.get("mnemonic") == "call")
    insert_op = calls.most_common(1)[0][0] if calls else None
    pairs: list[dict] = []
    pend: list = []
    for ins in insns:
        mn = ins.get("mnemonic")
        if mn == "push":
            op = (ins.get("op") or "").strip()
            pend.append(int(op, 16) if re.fullmatch(r"0x[0-9a-fA-F]+", op) else None)
        elif mn == "call":
            if ins.get("op") == insert_op and len(pend) >= 2 and pend[-1] and pend[-2]:
                k = probe.rpc.deref_u32(hex(pend[-2]))
                v = probe.rpc.deref_u32(hex(pend[-1]))
                if k and v:
                    pairs.append({"motion_id": k, "mapped_command": v})
            pend = []
        else:
            pend = pend[-2:]
    return pairs


def cmd_emote_map(probe: Probe, args) -> int:
    info = probe.rpc.info()
    probe.log.event("info", **info)
    pro = _prologue(probe, "InitializeEmoteInputActionHash", "0x18C340")
    if not _sane_prologue(pro):
        probe.log.event("abort", why="emote-hash builder prologue failed sanity gate")
        return 1
    pairs = _dump_emote_map(probe)
    names = _load_ace_motion_names(args.ace)
    rows = []
    for p in pairs:
        mid = int(p["motion_id"], 16)
        rows.append({"motion_id": p["motion_id"], "name": names.get(mid, "(unnamed)"),
                     "family": _motion_family(mid), "mapped_command": p["mapped_command"]})
    probe.log.event("emote_map", count=len(rows), named=bool(names), pairs=rows)
    oneshot = [r for r in rows if (int(r["motion_id"], 16) >> 24) == 0x13]
    probe.log.event("emote_map_summary", total=len(rows),
                    one_shot_0x13=len(oneshot), holdable_0x43=len([r for r in rows if (int(r["motion_id"], 16) >> 24) == 0x43]),
                    example_one_shot=[{"id": r["motion_id"], "name": r["name"]} for r in oneshot[:8]])
    if not rows:
        probe.log.event("blocked", what="emote map", why="no insert pairs parsed from the builder")
        return 1
    # Fail loudly on a suspiciously short parse (this build yields 91; a relocated or
    # restructured builder, or an early `ret` truncating disasm, would drop the count).
    if len(rows) < 40:
        probe.log.event("warn", what="emote map parse looks short",
                        count=len(rows), expected_min=40,
                        why="builder may have moved/changed on this build -- treat as unreliable")
    return 0


def cmd_emote_verify(probe: Probe, args) -> int:
    want = "0x" + args.motion_id.lower().removeprefix("0x").zfill(8)
    info = probe.rpc.info()
    probe.log.event("info", **info)
    if not info["inWorld"]:
        probe.log.event("precondition", ok=False, why="not in world")
        return 2
    # NEVER guess: the id must be present in the LIVE initialized emote map.
    if not _sane_prologue(_prologue(probe, "InitializeEmoteInputActionHash", "0x18C340")):
        probe.log.event("abort", why="emote-hash builder prologue failed sanity gate")
        return 1
    keys = {p["motion_id"].lower() for p in _dump_emote_map(probe)}
    if want not in keys:
        probe.log.event("refused", motion=want,
                        why="id is not a key in the live emote map; this tool only fires "
                            "motion ids proven to be emotes by the initialized table")
        return 3
    pro = _prologue(probe, "SetMotion", "0x18C140")
    if not _is_setmotion(pro):
        probe.log.event("abort", why="SetMotion prologue does not match known signature -- will not call")
        return 1
    pump = probe.rpc.install_pump()
    probe.log.event("pump", **pump)
    if not pump.get("ok"):
        probe.log.event("abort", why="no main-thread pump installed; refusing to issue active calls")
        return 1
    inst = _require_instance(probe)
    motion = int(want, 16)

    def act():
        return probe.rpc.action_state()

    def drain_ready(timeout=2.5):
        # Force the neutral stance and wait for the action list to empty (idle).
        deadline = time.time() + timeout
        while time.time() < deadline:
            probe.rpc.call_set_motion(inst, READY_STAND, 1)
            st = act()
            if st.get("inWorld") and not st.get("action_active") and st.get("stance") == hex(READY_STAND):
                return True
            time.sleep(0.05)
        return False

    fired = drained = None
    stances = set()
    try:
        pre = drain_ready()
        base = act()
        probe.log.event("emote_baseline", pre_idle=pre, **base)
        probe.log.event("call.set_motion.on", **probe.rpc.call_set_motion(inst, motion, 1))  # ON only; NO release
        t0 = time.time()
        while time.time() - t0 < args.max_seconds:
            st = act()
            stances.add(st.get("stance"))
            if st.get("action_active") and fired is None:
                fired = time.time() - t0
            if fired is not None and not st.get("action_active") and drained is None:
                drained = time.time() - t0
                break
            time.sleep(0.02)
        end = act()
        dur = (drained - fired) if (fired is not None and drained is not None) else None
        # Classify by what actually happened, live.
        if fired is not None:
            kind = "one-shot: fired on the action channel"
            release = "NOT required -- SetMotion(id, 1) self-returns to idle"
        elif end.get("stance") == want:
            kind = "holdable: set the sustained stance (no action-channel fire)"
            release = "REQUIRED -- issue Ready (0x41000003) to leave, like sit"
        else:
            kind = "no observable effect (id may be invalid for this creature/setup)"
            release = "n/a"
        probe.log.event("emote_verify_result", motion=want, family=_motion_family(motion),
                        fired_at_s=fired, drained_at_s=drained, action_duration_s=dur,
                        stance_values_seen=sorted(s for s in stances if s),
                        returned_to_idle=(end.get("stance") == hex(READY_STAND) and not end.get("action_active")),
                        classification=kind, release_semantics=release)
    finally:
        # Always leave standing/idle: stop the motion, force Ready.
        try:
            probe.rpc.call_set_motion(inst, motion, 0)
            probe.rpc.call_set_motion(inst, READY_STAND, 1)
        except Exception:
            pass
        fin = act()
        if fin.get("inWorld") and fin.get("stance") != hex(READY_STAND):
            probe.log.event("warn", what="final stance not standing", stance=fin.get("stance"))
        else:
            probe.log.event("clean_exit", stance=fin.get("stance"), action_active=fin.get("action_active"))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("verify", help="prologue + instance + state, zero side effects")
    p.set_defaults(fn=cmd_verify)

    p = sub.add_parser("sit", help="drive motion 0x41000013 through the sit matrix")
    p.add_argument("--seconds", type=float, default=4.0, help="sustained-hold duration")
    p.add_argument("--tap", type=float, default=0.12, help="short ON/OFF tap duration")
    p.set_defaults(fn=cmd_sit)

    p = sub.add_parser("harvest-emotes", help="passively capture real SetMotion ids in a window")
    p.add_argument("--seconds", type=float, default=30.0)
    p.set_defaults(fn=cmd_harvest_emotes)

    p = sub.add_parser("emote-test", help="ON-only vs ON/OFF for a HARVESTED id (never guessed)")
    p.add_argument("motion_id", help="0x-hex motion id; must appear in --from capture")
    p.add_argument("--from", dest="from_capture", required=True, help="harvest JSONL to validate against")
    p.add_argument("--seconds", type=float, default=3.0)
    p.set_defaults(fn=cmd_emote_test)

    p = sub.add_parser("text-emote", help="PASSIVE capture of the text-emote path (never calls it)")
    p.add_argument("--seconds", type=float, default=30.0)
    p.set_defaults(fn=cmd_text_emote)

    p = sub.add_parser("emote-map", help="dump the initialized emote table (InputAction->MotionCommand), ACE-named")
    p.add_argument("--ace", default=None, help="path to ACE MotionCommand.cs for naming (auto-detected if omitted)")
    p.set_defaults(fn=cmd_emote_map)

    p = sub.add_parser("emote-verify", help="fire a table-proven emote id ON-only; verify fire-once + idle return")
    p.add_argument("motion_id", help="0x-hex MotionCommand id; must be a key in the live emote map")
    p.add_argument("--max-seconds", type=float, default=4.0, help="max wait for the action to drain")
    p.set_defaults(fn=cmd_emote_verify)

    for pp in sub.choices.values():
        pp.add_argument("--log", default=None, help="write structured JSONL here")

    args = ap.parse_args(argv)
    log = Log(args.log)
    probe = Probe(log)
    rc = 2
    try:
        probe.open()
        rc = args.fn(probe, args)
    except SystemExit as exc:
        log.event("fatal", msg=str(exc))
        rc = 2
    finally:
        probe.close()
        log.close()
    return rc


if __name__ == "__main__":
    sys.exit(main())
