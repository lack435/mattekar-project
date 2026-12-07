#!/usr/bin/env python3
"""Live weapon-switch harness: wield or stow the player's weapons via the bridge.

Reads the v22 player-inventory channel to find weapons, drives the one-shot USE
verb (retail double-click parity: using a pack weapon wields it, using a wielded
one stows it), and polls the inventory channel until the wield state confirms.

Goal states (--ensure):
  fists    no weapon wielded (stow anything in a weapon slot) -> melee stance
  melee    a melee weapon wielded (falls back to fists if none is carried,
           which also resolves to the melee combat mode)
  missile  a missile weapon (bow/crossbow/thrower) wielded
"""
from __future__ import annotations

import argparse
import json
import sys
import time

try:
    from . import ac1_shmem as ac
except ImportError:  # direct script execution
    import ac1_shmem as ac


ENSURE_GOALS = ("fists", "melee", "missile")


def _hex(v: int) -> str:
    return f"0x{v:08X}"


def describe_item(item: ac.InventoryItem) -> dict:
    kinds = []
    if item.is_melee_weapon:
        kinds.append("melee")
    if item.is_missile_weapon:
        kinds.append("missile")
    if item.is_caster:
        kinds.append("caster")
    if item.item_type & ac.AC_TYPE_CONTAINER:
        kinds.append("container")
    return {
        "iid": _hex(item.iid),
        "wield_loc": _hex(item.wield_loc),
        "item_type": _hex(item.item_type),
        "container": _hex(item.container_iid),
        "kinds": kinds,
    }


def require_inventory(bridge: ac.BridgeMapping) -> ac.InventoryFrame:
    inv = bridge.read_inventory()
    if not inv.valid:
        raise ac.HarnessPreconditionError(
            "inventory channel is not valid (pre-login or bridge predates v22)"
        )
    if inv.player_iid == 0:
        raise ac.HarnessPreconditionError("inventory has no player")
    return inv


def wielded_weapons(inv: ac.InventoryFrame) -> list[ac.InventoryItem]:
    return [i for i in inv.items if i.wield_loc & ac.AC_LOC_WEAPON_READY]


def find_weapon(inv: ac.InventoryFrame, kind: str, *, wielded: bool) -> ac.InventoryItem | None:
    """Deterministically pick a weapon of `kind` ('melee'/'missile') by wield state.

    `wielded=True` requires a WEAPON-READY slot, not just any wield location:
    ammo shares TYPE_MISSILE_WEAPON with the launcher but sits at
    MISSILE_AMMO_LOC (outside WEAPON_READY_SLOT_LOC), so wielded bolts must
    never satisfy a "missile weapon is wielded" check (live-observed 2026-07-09).
    """
    want_missile = kind == "missile"
    candidates = [
        item for item in inv.items
        if (bool(item.wield_loc & ac.AC_LOC_WEAPON_READY) if wielded
            else not item.wielded)
        and (item.is_missile_weapon if want_missile else
             # a missile weapon also carries other bits on some servers; require
             # melee WITHOUT missile so a crossbow never satisfies a melee ask
             (item.is_melee_weapon and not item.is_missile_weapon))
    ]
    candidates.sort(key=lambda item: item.iid)
    return candidates[0] if candidates else None


def use_and_wait(bridge: ac.BridgeMapping, iid: int, *, expect_wielded: bool,
                 timeout: float) -> tuple[bool, str]:
    """Issue USE on `iid` and poll the inventory until its wield state matches.

    The server runs the wield/stow (and any move-to), so confirmation is purely
    the mirrored inventory changing. Keeps the input heartbeat alive throughout:
    the bridge only fires the one-shot channel while input is ENABLED and fresh.
    """
    seq = bridge.input_state().seq + 1
    seq = bridge.heartbeat(seq=seq, count=10)
    bridge.request_use(iid)
    deadline = time.monotonic() + timeout
    state = "missing"
    while time.monotonic() < deadline:
        seq = bridge.heartbeat(seq=seq, count=6)
        inv = bridge.read_inventory()
        item = inv.item_by_iid(iid)
        if item is None:
            state = "missing"
        else:
            state = "wielded" if item.wielded else "stowed"
            if item.wielded == expect_wielded:
                return True, state
    return False, state


def run(args: argparse.Namespace) -> tuple[int, dict]:
    actions: list[dict] = []
    with ac.open_bridge(write=True) as bridge:
        pre = bridge.snapshot()
        if not pre.header.in_world:
            raise ac.HarnessPreconditionError("frame is not in-world")
        bridge.require_contract()
        inv = require_inventory(bridge)

        report: dict = {
            "section": pre.control.section_name,
            "writer_pid": pre.control.writer_pid,
            "player_iid": _hex(inv.player_iid),
            "inventory_count": len(inv.items),
            "actions": actions,
        }

        if args.list or (not args.ensure and not args.use_iid):
            report["items"] = [describe_item(item) for item in inv.items]
            report["ok"] = True
            return 0, report

        try:
            if args.use_iid:
                iid = int(args.use_iid, 0)
                item = inv.item_by_iid(iid)
                if item is None:
                    raise ac.HarnessPreconditionError(f"item {_hex(iid)} is not in the inventory")
                expect = not item.wielded
                ok, state = use_and_wait(bridge, iid, expect_wielded=expect,
                                         timeout=args.timeout)
                actions.append({"action": "use", "item": describe_item(item),
                                "expected": "wielded" if expect else "stowed",
                                "result": state, "ok": ok})
            else:
                goal = args.ensure
                # Fail the missile goal BEFORE touching the wield state: stowing
                # first and then discovering no missile weapon exists would leave
                # the character changed by a run that reports "skipped".
                if goal == "missile" and not any(
                        i.is_missile_weapon for i in inv.items):
                    raise ac.HarnessPreconditionError(
                        "no missile weapon in the inventory"
                    )
                # Stow phase: anything wielded that conflicts with the goal.
                for item in wielded_weapons(inv):
                    keep = (goal == "missile" and item.is_missile_weapon) or (
                        goal == "melee" and item.is_melee_weapon
                        and not item.is_missile_weapon)
                    if keep:
                        continue
                    ok, state = use_and_wait(bridge, item.iid, expect_wielded=False,
                                             timeout=args.timeout)
                    actions.append({"action": "stow", "item": describe_item(item),
                                    "result": state, "ok": ok})
                    if not ok:
                        break
                # Wield phase: fists needs nothing wielded; melee/missile wield one.
                if goal in ("melee", "missile") and all(a["ok"] for a in actions):
                    inv = require_inventory(bridge)
                    if not find_weapon(inv, goal, wielded=True):
                        weapon = find_weapon(inv, goal, wielded=False)
                        if weapon is None:
                            if goal == "missile":
                                # checked up front; reaching here means the wield
                                # state changed underneath us -- a real failure
                                actions.append({"action": "wield", "ok": False,
                                                "result": "missile weapon vanished"})
                            else:
                                # melee falls back to fists: already resolved by the
                                # stow phase (fists IS the melee combat mode).
                                actions.append({"action": "fists-fallback", "ok": True,
                                                "result": "no melee weapon carried"})
                        else:
                            ok, state = use_and_wait(bridge, weapon.iid,
                                                     expect_wielded=True,
                                                     timeout=args.timeout)
                            actions.append({"action": "wield", "item": describe_item(weapon),
                                            "result": state, "ok": ok})
        finally:
            bridge.release_input()

        # The actions already ran, so a transiently unreadable final inventory is
        # a FAILED run (rc 1) with the evidence kept -- not a "skipped" precondition.
        try:
            final = require_inventory(bridge)
        except ac.HarnessPreconditionError as exc:
            report["final_inventory_error"] = str(exc)
            report["ok"] = False
            return 1, report
        report["wielded_after"] = [describe_item(i) for i in wielded_weapons(final)]
        ok = all(a["ok"] for a in actions)
        if args.ensure and ok:
            wielded = wielded_weapons(final)
            if args.ensure == "fists":
                ok = not wielded
            elif args.ensure == "melee":
                ok = not wielded or any(
                    i.is_melee_weapon and not i.is_missile_weapon for i in wielded)
            elif args.ensure == "missile":
                ok = any(i.is_missile_weapon for i in wielded)
            report["goal"] = args.ensure
            report["goal_met"] = ok
        report["ok"] = ok
        return (0 if ok else 1), report


def _print_report(report: dict, rc: int) -> None:
    if rc == 0:
        print("EQUIP HARNESS PASS")
    elif rc == 1:
        print("EQUIP HARNESS FAIL")
    else:
        print("EQUIP HARNESS SKIPPED")
    if "precondition" in report:
        print(f"  precondition: {report['precondition']}")
        return
    print(f"  section: {report['section']}")
    print(f"  player: {report['player_iid']} items: {report['inventory_count']}")
    for item in report.get("items", []):
        wield = f" wielded@{item['wield_loc']}" if item["wield_loc"] != "0x00000000" else ""
        kinds = f" [{','.join(item['kinds'])}]" if item["kinds"] else ""
        print(f"  item {item['iid']} type={item['item_type']}{kinds}{wield}")
    for action in report.get("actions", []):
        mark = "ok" if action["ok"] else "FAIL"
        target = action.get("item", {}).get("iid", "")
        print(f"  {mark}: {action['action']} {target} -> {action['result']}")
    if "goal_met" in report:
        print(f"  goal {report['goal']}: {'met' if report['goal_met'] else 'NOT met'}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    group = ap.add_mutually_exclusive_group()
    group.add_argument("--list", action="store_true",
                       help="print the player inventory and exit (default)")
    group.add_argument("--ensure", choices=ENSURE_GOALS,
                       help="drive the wield state to a combat-mode goal")
    group.add_argument("--use-iid",
                       help="toggle wield/stow of one item id, decimal or 0x-hex")
    ap.add_argument("--timeout", type=float, default=10.0,
                    help="seconds to wait for each wield/stow to confirm")
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = ap.parse_args(argv)
    if args.timeout <= 0:
        ap.error("timeout must be positive")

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
