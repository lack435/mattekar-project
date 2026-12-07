#!/usr/bin/env python3
"""Live combat regression harness.

This checks an already-running client + injected bridge in a safe combat area.
It drives only the AC1Bridge input channel and always releases input on exit.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
import time
from dataclasses import dataclass

try:
    from . import ac1_shmem as ac
except ImportError:  # direct script execution
    import ac1_shmem as ac


@dataclass(frozen=True)
class Candidate:
    obj: ac.AcObject
    distance: float
    score: tuple


LAND_BLOCK_METERS = 192.0
COMBAT_PRESENTATIONS = {
    "melee": ac.AC_ACTION_BAR_PRESENTATION_MELEE,
    "missile": ac.AC_ACTION_BAR_PRESENTATION_MISSILE,
}


def _hex(v: int) -> str:
    return f"0x{v:08X}"


def _global_origin(obj: ac.AcObject) -> tuple[float, float, float]:
    landblock_x = (obj.cell_id >> 24) & 0xFF
    landblock_y = (obj.cell_id >> 16) & 0xFF
    return (
        landblock_x * LAND_BLOCK_METERS + obj.origin[0],
        landblock_y * LAND_BLOCK_METERS + obj.origin[1],
        obj.origin[2],
    )


def _dist(a: ac.AcObject, b: ac.AcObject) -> float:
    return math.dist(_global_origin(a), _global_origin(b))


def _target_changed(before: ac.AcObject, after: ac.AcObject | None,
                    health_before: ac.Selection, health_after: ac.Selection) -> tuple[bool, str]:
    if after is None:
        return True, "target despawned"
    valid = all(selection.valid and selection.has_target and selection.health_valid and
                selection.selected_iid == before.object_id
                for selection in (health_before, health_after))
    if valid and health_after.health_fraction < health_before.health_fraction:
        return True, f"target health {health_before.health_fraction:.3f}->{health_after.health_fraction:.3f}"
    return False, "no target despawn or confirmed selected-target health decrease"


def _outgoing_combat_events(frame: ac.UiEventsFrame, baseline: int) -> int:
    """Count fresh retail attack results, including evasion; animation is not combat evidence."""
    delta = (frame.seq - baseline) & 0xFFFFFFFF
    if delta == 0 or delta >= 0x80000000:
        return 0  # unchanged ring or a producer reset
    recent = frame.events[-min(delta, len(frame.events)):]
    return sum(event.type == ac.AC_UI_EVENT_COMBAT and event.outgoing and
               not event.combat_text and event.combat is not None for event in recent)


def _near_respawn(before: ac.AcObject, snap: ac.Snapshot, radius_m: float = 1.5) -> ac.AcObject | None:
    before_origin = _global_origin(before)
    for obj in snap.objects:
        if obj.object_id == before.object_id:
            continue
        if not obj.placed:
            continue
        if obj.setup_id != before.setup_id:
            continue
        if math.dist(_global_origin(obj), before_origin) <= radius_m:
            return obj
    return None


def ensure_combat_presentation(bridge: ac.BridgeMapping, expected: str,
                               timeout: float) -> dict:
    """Toggle retail combat and wait for the client-authored equipped child."""
    expected_presentation = COMBAT_PRESENTATIONS.get(expected)
    if expected_presentation is None:
        return {"ok": False, "toggled": False,
                "detail": f"{expected} has no melee/missile combat-bar child"}

    before = bridge.read_action_bar()
    if before.valid and before.combat_valid and before.presentation == expected_presentation:
        return {"ok": True, "toggled": False,
                "detail": f"already settled presentation={before.presentation}"}

    seq = bridge.input_state().seq + 1
    try:
        # A wrong combat child must first be sheathed. Re-read client state after
        # every edge; never infer which child the equipped weapon should own.
        edges = 2 if (before.valid and
                      before.presentation != ac.AC_ACTION_BAR_PRESENTATION_NONE) else 1
        for edge in range(edges):
            edge_deadline = time.monotonic() + max(timeout, 0.1)
            for _ in range(12):
                bridge.write_input(seq=seq, flags=ac.AC_INPUT_ENABLED,
                                   buttons=ac.AC_IN_COMBAT_TOGGLE)
                seq += 1
                time.sleep(1 / 120)
            for _ in range(12):
                bridge.write_input(seq=seq, flags=ac.AC_INPUT_ENABLED, buttons=0)
                seq += 1
                time.sleep(1 / 120)

            while time.monotonic() < edge_deadline:
                bar = bridge.read_action_bar()
                if edge + 1 < edges:
                    if bar.valid and not bar.combat_valid:
                        break
                elif (bar.valid and bar.combat_valid and
                      bar.presentation == expected_presentation):
                    return {"ok": True, "toggled": True,
                            "detail": (f"settled mode={bar.combat_mode} "
                                       f"presentation={bar.presentation}")}
                time.sleep(0.05)
        final = bridge.read_action_bar()
        return {"ok": False, "toggled": True,
                "detail": (f"expected presentation={expected_presentation}, got "
                           f"mode={final.combat_mode} presentation={final.presentation} "
                           f"combat_valid={int(final.combat_valid)}")}
    finally:
        bridge.release_input()


def set_desired_power(bridge: ac.BridgeMapping, power: float,
                      timeout: float = 2.0) -> dict:
    request_seq = bridge.request_attack_power(power)
    if request_seq is None:
        return {"ok": False, "seq": None, "detail": f"invalid power {power}"}
    seq = bridge.input_state().seq + 1
    deadline = time.monotonic() + max(timeout, 0.1)
    while time.monotonic() < deadline:
        bridge.write_input(seq=seq, flags=ac.AC_INPUT_ENABLED, buttons=0)
        seq += 1
        bar = bridge.read_action_bar()
        if (bar.valid and bar.combat_valid and
                math.isclose(bar.combat.desired_power, power, abs_tol=0.01)):
            return {"ok": True, "seq": request_seq,
                    "detail": (f"seq={request_seq} client desired="
                               f"{bar.combat.desired_power:.3f}")}
        time.sleep(1 / 120)
    final = bridge.read_action_bar()
    return {"ok": False, "seq": request_seq,
            "detail": (f"seq={request_seq} requested={power:.3f} client="
                       f"{final.combat.desired_power:.3f}")}


def pick_target(bridge: ac.BridgeMapping, explicit: int | None, force: bool,
                max_range: float, settle: float) -> tuple[ac.AcObject, dict]:
    first = bridge.snapshot()
    time.sleep(max(settle, 0.0))
    second = bridge.snapshot()
    player = second.player
    if player is None:
        raise ac.HarnessPreconditionError("player object not present")
    if not second.header.in_world:
        raise ac.HarnessPreconditionError("frame is not in-world")

    if explicit is not None:
        target = second.object_by_id(explicit)
        if target is None:
            if force:
                raise ac.HarnessPreconditionError(
                    f"forced target {_hex(explicit)} is not present in the frame"
                )
            raise ac.HarnessPreconditionError(f"target {_hex(explicit)} is not present")
        if not force:
            if target.object_id == player.object_id:
                raise ac.HarnessPreconditionError("target is the player")
            if not target.placed:
                raise ac.HarnessPreconditionError(f"target {_hex(explicit)} is not placed")
        return target, {"mode": "explicit", "target": ac.describe_object(target)}

    stable = {obj.object_id for _, obj in ac.stable_objects(first, second)}
    raw_candidates: list[tuple[ac.AcObject, float]] = []
    for obj in second.objects:
        if obj.object_id == player.object_id:
            continue
        if obj.object_id not in stable:
            continue
        if not obj.placed:
            continue
        if obj.flags & ac.AC_OBJ_NODRAW:
            continue
        if obj.setup_id == 0:
            continue
        if obj.anim_state == 0:
            continue
        distance = _dist(player, obj)
        if distance > max_range:
            continue
        raw_candidates.append((obj, distance))

    if any(obj.is_creature for obj, _ in raw_candidates):
        raw_candidates = [(obj, dist) for obj, dist in raw_candidates if obj.is_creature]

    candidates: list[Candidate] = []
    for obj, distance in raw_candidates:
        likely_dead = ac.is_likely_death_or_transition(obj.anim_state)
        # Lower score is better. Prefer non-transition creatures, then closer
        # targets, then lower object id for deterministic tie-breaking.
        score = (
            1 if likely_dead else 0,
            0 if obj.is_creature else 1,
            distance,
            obj.object_id,
        )
        candidates.append(Candidate(obj, distance, score))
    candidates.sort(key=lambda c: c.score)
    if not candidates:
        raise ac.HarnessPreconditionError(
            f"no stable placed target found within {max_range:.1f}m"
        )
    chosen = candidates[0]
    return chosen.obj, {
        "mode": "auto",
        "candidate_count": len(candidates),
        "target": ac.describe_object(chosen.obj),
        "distance_m": round(chosen.distance, 3),
    }


def run_attempt(bridge: ac.BridgeMapping, target: ac.AcObject, hold: float,
                post_wait: float, attack_height: int,
                expect_stance: str | None = None,
                combat_settle: float = 5.0,
                desired_power: float | None = None) -> dict:
    checks: list[dict] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})

    start = bridge.snapshot()
    player_start = start.player
    if player_start is None:
        raise ac.HarnessPreconditionError("player object not present before attempt")

    combat_setup = None
    if expect_stance is not None:
        combat_setup = ensure_combat_presentation(bridge, expect_stance, combat_settle)
        check("client_authored_combat_child", combat_setup["ok"], combat_setup["detail"])
        if not combat_setup["ok"]:
            return {
                "ok": False,
                "target": ac.describe_object(target),
                "use_seq": bridge.input_state().use_seq,
                "checks": checks,
                "combat_setup": combat_setup,
                "player_before": ac.describe_object(player_start),
                "player_after": ac.describe_object(player_start),
                "target_after": ac.describe_object(target),
                "nearby_respawn": None,
            }

    power_setup = None
    if desired_power is not None:
        power_setup = set_desired_power(bridge, desired_power)
        check("client_authored_desired_power", power_setup["ok"], power_setup["detail"])
        if not power_setup["ok"]:
            return {
                "ok": False,
                "target": ac.describe_object(target),
                "use_seq": bridge.input_state().use_seq,
                "checks": checks,
                "combat_setup": combat_setup,
                "power_setup": power_setup,
                "player_before": ac.describe_object(player_start),
                "player_after": ac.describe_object(player_start),
                "target_after": ac.describe_object(target),
                "nearby_respawn": None,
            }

    input_start = bridge.input_state()
    seq = input_start.seq + 1
    try:
        seq = bridge.heartbeat(seq=seq, count=20)
        use_seq = bridge.request_select(target.object_id)
        seq = bridge.heartbeat(seq=seq, count=30)

        selection_state = bridge.input_state()
        check(
            "selection_request_published",
            selection_state.use_seq == use_seq and
            selection_state.use_object_iid == target.object_id and
            selection_state.use_verb == ac.AC_USE_VERB_SELECT,
            (
                f"seq={selection_state.use_seq} iid={_hex(selection_state.use_object_iid)} "
                f"verb={selection_state.use_verb}"
            ),
        )

        attack_start = bridge.snapshot()
        player_start = attack_start.player
        target_start = attack_start.object_by_id(target.object_id)
        if player_start is None:
            raise ac.HarnessPreconditionError("player object missing before attack")
        if target_start is None:
            raise ac.HarnessPreconditionError("selected target disappeared before attack")

        health_start = bridge.read_selection()
        event_cursor = bridge.read_ui_events().seq
        outgoing_results = 0
        hold_deadline = time.monotonic() + hold
        hold_start_index = attack_start.header.frame_index
        attack_published = False
        observed_stances: set[int] = set()
        next_stance_sample = 0.0
        max_client_charge = 0.0
        observed_client_heights: set[int] = set()
        while time.monotonic() < hold_deadline:
            bridge.write_input(
                seq=seq,
                flags=ac.AC_INPUT_ENABLED,
                buttons=ac.AC_IN_ATTACK,
                attack_height=attack_height,
                attack_power=0.0,
            )
            if not attack_published:
                attack_state = bridge.input_state()
                attack_published = (
                    attack_state.seq == seq and
                    bool(attack_state.buttons & ac.AC_IN_ATTACK) and
                    attack_state.attack_height == attack_height
                )
            if time.monotonic() >= next_stance_sample:
                events = bridge.read_ui_events()
                outgoing_results += _outgoing_combat_events(events, event_cursor)
                event_cursor = events.seq
                # The stance transition is async (the client settles into the
                # weapon's combat mode before arming), so sample the player's
                # stance a few times per second across the whole hold.
                next_stance_sample = time.monotonic() + 0.25
                if expect_stance is not None:
                    sampled = bridge.snapshot().player
                    if sampled is not None:
                        observed_stances.add(ac.object_stance(sampled.anim_state))
                bar = bridge.read_action_bar()
                if bar.valid and bar.combat_valid:
                    max_client_charge = max(max_client_charge, bar.combat.charge_power)
                    observed_client_heights.add(bar.combat.attack_height)
            seq += 1
            time.sleep(1 / 120)
        check("attack_request_published", attack_published, f"hold={hold:.3f}s")
        if expect_stance is not None:
            expected = ac.STANCE_GROUPS[expect_stance]
            check(
                "player_stance_matches",
                bool(observed_stances & expected),
                (
                    f"expected {expect_stance}, observed "
                    f"[{', '.join(f'0x{s:02X}' for s in sorted(observed_stances)) or 'none'}]"
                ),
            )
        if desired_power is not None:
            check(
                "client_charge_exceeds_slider",
                max_client_charge > desired_power + 0.05,
                f"desired={desired_power:.3f} max_charge={max_client_charge:.3f}",
            )
            check(
                "client_attack_height_matches",
                attack_height in observed_client_heights,
                (f"expected={attack_height} observed="
                 f"{sorted(observed_client_heights)}"),
            )
        hold_end = bridge.snapshot()
        check(
            "frame_advances_during_hold",
            hold_end.header.frame_index > hold_start_index,
            f"{hold_start_index}->{hold_end.header.frame_index}",
        )
    finally:
        bridge.release_input()

    release_state = bridge.input_state()
    check("input_released", release_state.buttons == 0, f"buttons=0x{release_state.buttons:X}")

    time.sleep(max(post_wait, 0.0))
    end = bridge.snapshot()
    player_end = end.player
    check(
        "frame_advances_after_release",
        end.header.frame_index > start.header.frame_index,
        f"{start.header.frame_index}->{end.header.frame_index}",
    )

    events = bridge.read_ui_events()
    outgoing_results += _outgoing_combat_events(events, event_cursor)
    check("retail_attack_result", outgoing_results > 0, f"fresh outgoing results={outgoing_results}")

    target_after = end.object_by_id(target.object_id)
    target_changed, target_detail = _target_changed(target_start, target_after, health_start, bridge.read_selection())
    respawn = _near_respawn(target_start, end) if target_after is None else None
    if respawn is not None:
        target_detail += f"; nearby respawn {_hex(respawn.object_id)}"
    check("target_state_changes", target_changed, target_detail)

    return {
        "ok": all(c["ok"] for c in checks),
        "target": ac.describe_object(target),
        "use_seq": use_seq,
        "checks": checks,
        "player_before": ac.describe_object(player_start),
        "player_after": ac.describe_object(player_end) if player_end else None,
        "target_after": ac.describe_object(target_after) if target_after else None,
        "nearby_respawn": ac.describe_object(respawn) if respawn else None,
        "combat_setup": combat_setup,
        "power_setup": power_setup,
    }


def run(args: argparse.Namespace) -> tuple[int, dict]:
    attempts = []
    with ac.open_bridge(write=True) as bridge:
        pre = bridge.snapshot()
        if not pre.header.in_world:
            raise ac.HarnessPreconditionError("frame is not in-world")
        if pre.player is None:
            raise ac.HarnessPreconditionError("player object not present")
        bridge.require_contract()

        try:
            for i in range(args.attempts):
                explicit = int(args.target, 0) if args.target else None
                target, pick = pick_target(
                    bridge,
                    explicit=explicit,
                    force=args.force_target,
                    max_range=args.max_range,
                    settle=args.target_settle,
                )
                result = run_attempt(
                    bridge,
                    target=target,
                    hold=args.hold,
                    post_wait=args.post_wait,
                    attack_height=args.attack_height,
                    expect_stance=args.expect_stance,
                    combat_settle=args.combat_settle,
                    desired_power=args.desired_power,
                )
                result["attempt"] = i + 1
                result["pick"] = pick
                attempts.append(result)
                if i + 1 < args.attempts:
                    time.sleep(args.between)
        finally:
            bridge.release_input()

        final_input = bridge.input_state()
        final = bridge.snapshot()
        ok = all(a["ok"] for a in attempts) and final_input.buttons == 0
        report = {
            "ok": ok,
            "section": pre.control.section_name,
            "writer_pid": pre.control.writer_pid,
            "attempts_requested": args.attempts,
            "attempts": attempts,
            "final_input": {
                "seq": final_input.seq,
                "flags": final_input.flags,
                "buttons": final_input.buttons,
                "use_seq": final_input.use_seq,
            },
            "final_frame_index": final.header.frame_index,
        }
        return (0 if ok else 1), report


def _print_report(report: dict, rc: int) -> None:
    if rc == 0:
        print("COMBAT HARNESS PASS")
    elif rc == 1:
        print("COMBAT HARNESS FAIL")
    else:
        print("COMBAT HARNESS SKIPPED")
    if "precondition" in report:
        print(f"  precondition: {report['precondition']}")
        return
    print(f"  section: {report['section']}")
    print(f"  writer_pid: {report['writer_pid']}")
    print(f"  final_frame_index: {report['final_frame_index']}")
    print(f"  final_input_buttons: 0x{report['final_input']['buttons']:X}")
    for attempt in report["attempts"]:
        status = "ok" if attempt["ok"] else "FAIL"
        pick = attempt["pick"]
        target = pick["target"]["id"]
        detail = f"{pick['mode']} target={target}"
        if "distance_m" in pick:
            detail += f" distance={pick['distance_m']}m"
        print(f"  attempt {attempt['attempt']}: {status} {detail}")
        for check in attempt["checks"]:
            mark = "ok" if check["ok"] else "FAIL"
            print(f"    {mark}: {check['name']} {check['detail']}")


def _positive_int(value: str) -> int:
    parsed = int(value)
    if parsed <= 0:
        raise argparse.ArgumentTypeError("must be greater than zero")
    return parsed


def _positive_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed) or parsed <= 0.0:
        raise argparse.ArgumentTypeError("must be a finite value greater than zero")
    return parsed


def _nonnegative_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed) or parsed < 0.0:
        raise argparse.ArgumentTypeError("must be a finite value greater than or equal to zero")
    return parsed


def _unit_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed) or not 0.0 <= parsed <= 1.0:
        raise argparse.ArgumentTypeError("must be a finite value between zero and one")
    return parsed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--attempts", type=_positive_int, default=1, help="number of attack attempts")
    ap.add_argument("--hold", type=_positive_float, default=5.0, help="seconds to hold AC_IN_ATTACK")
    ap.add_argument("--post-wait", type=_nonnegative_float, default=2.0,
                    help="seconds to wait after release before assertions")
    ap.add_argument("--between", type=_nonnegative_float, default=1.0,
                    help="seconds between attempts")
    ap.add_argument("--target", help="explicit target object id, decimal or 0x-hex")
    ap.add_argument("--force-target", action="store_true",
                    help="skip placed/player validation for explicit target")
    ap.add_argument("--max-range", type=_positive_float, default=35.0,
                    help="max auto-target distance in AC meters")
    ap.add_argument("--target-settle", type=_nonnegative_float, default=0.25,
                    help="seconds between snapshots for stable target selection")
    ap.add_argument("--attack-height", type=int, default=ac.AC_ATK_HEIGHT_MEDIUM,
                    choices=[ac.AC_ATK_HEIGHT_HIGH, ac.AC_ATK_HEIGHT_MEDIUM, ac.AC_ATK_HEIGHT_LOW],
                    help="attack height sent with AC_IN_ATTACK")
    ap.add_argument("--expect-stance", choices=sorted(COMBAT_PRESENTATIONS),
                    help="require the player to enter this stance group during the "
                         "attack (the client picks the mode from the equipped weapon, "
                         "so this asserts which combat mode actually engaged)")
    ap.add_argument("--combat-settle", type=_positive_float, default=5.0,
                    help="seconds to wait for the client-authored combat child after toggle")
    ap.add_argument("--desired-power", type=_unit_float,
                    help="set the retail power slider before attacking and assert live charge exceeds it")
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = ap.parse_args(argv)

    try:
        rc, report = run(args)
    except ac.HarnessPreconditionError as exc:
        report = {"ok": False, "precondition": str(exc)}
        rc = 2

    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        _print_report(report, rc)
    return rc


if __name__ == "__main__":
    sys.exit(main())
