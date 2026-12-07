#!/usr/bin/env python3
"""PoC: make the character cast a spell by driving the client's magic system.

Mirror of ac_attack.py, one subsystem over. The UI's spell-selection layer only picks
WHICH spell to cast; below it, ClientMagicSystem::CastSpell takes the spell id
explicitly. So a programmatic caster reads the player's spellbook, picks a known spell,
and calls CastSpell directly -- the client resolves the target (self / untargeted /
selected), checks components, and emits the cast event. The server then validates
knowledge/mana/range and drives the windup + cast motions back (Magic stance 0x49).

NOTE: run with the `py` launcher. frida is installed under Python 3.14; the `python`
on PATH is 3.12 and does not have it.

  py ac_cast.py book                  # list the character's known spell ids
  py ac_cast.py trace [secs]          # send NOTHING; watch casts driven from the UI
  py ac_cast.py auto                  # cast the lowest known spell
  py ac_cast.py 0x0005 0x80000698     # select that target iid, then cast spell id
  py ac_cast.py 0x0005                # cast spell id against the current selection

  --via leaf        call CM_Magic_Event_Cast{Targeted,Untargeted}Spell directly,
                    bypassing CastSpell's target resolution and component check
  --via castspell   (default) go through the client's own resolution path
  --magic           SetCombatMode(MAGIC) first, and wait for the transition. The client
                    emits a cast from ANY stance (nothing on the CastSpell path reads the
                    combat mode), but the server silently refuses casts from a non-magic
                    stance -- so in practice you want this. Live-verified.

Ground truth is the decoded outbound weenie order: 0x48 = untargeted cast (spell),
0x4A = targeted cast (target, spell). Other orders (movement, etc.) also flow through
the same send, so we match on the opcode rather than counting sends.

`trace` is the strongest check available: it observes the arguments the CLIENT passes
to the cast leaves when you cast from the spellbook, which is what pins down the
(target, spell) argument order independently of our own calls.

AC_CAST_MODE=magic   SetCombatMode(MAGIC) before casting (default: let the server drive).
AC_CAST_DRAIN=6      seconds to watch for the outbound cast + server response.

Find a target iid with:  python bridge/tools/shmem_read.py --objects 16
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load  # sibling: resolves cast.js's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
COMBAT_MODE_MAGIC = 8


def looks_like_code(hexs: str) -> bool:
    parts = hexs.split()
    if not parts:
        return False
    # A Frida-hooked function starts with the trampoline jmp (0xE9); that is still code.
    return int(parts[0], 16) not in (0x00, 0xCC, 0xFF)


def _int(text: str) -> int:
    return int(text, 16) if text.lower().startswith("0x") else int(text)


COMBAT_MODE_NAMES = {1: "NONCOMBAT/peace", 2: "MELEE", 4: "MISSILE", 8: "MAGIC"}


def _detach(sc, s):
    """Always tear down cleanly -- we are attached to a live game process."""
    try:
        sc.unload()
    except Exception:
        pass
    try:
        s.detach()
    except Exception:
        pass


def _bounded(fn, timeout, what):
    """Run a blocking frida export with a wall-clock ceiling.

    Every onMainThread export resolves only when EndScene next drains the queue. If the
    client stops presenting frames (loading screen, occluded/paused render loop), that
    never happens and exports_sync would block forever. Fail fast with a clear message
    instead of hanging on a live process.
    """
    import threading
    box = {}

    def run():
        try:
            box["v"] = fn()
        except Exception as e:  # noqa: BLE001 -- surface any RPC rejection to the caller
            box["e"] = e

    t = threading.Thread(target=run, daemon=True)
    t.start()
    t.join(timeout)
    if t.is_alive():
        raise TimeoutError(
            f"{what} did not return within {timeout:.0f}s -- is the client presenting "
            "frames? The main-thread queue only drains inside EndScene.")
    if "e" in box:
        raise box["e"]
    return box["v"]


def _mode_name(cm) -> str:
    if not cm:
        return "unknown (no combat system)"
    name = COMBAT_MODE_NAMES.get(cm["mode"], f"0x{cm['mode']:X}")
    pending = cm.get("pending")
    extra = ""
    if pending and pending != cm["mode"]:
        extra = f" (pending {COMBAT_MODE_NAMES.get(pending, hex(pending))})"
    return f"{name}{extra}"


def main():
    argv = sys.argv[1:]
    via = os.environ.get("AC_CAST_VIA", "castspell").lower()
    if "--via" in argv:
        i = argv.index("--via")
        try:
            via = argv[i + 1].lower()
        except IndexError:
            sys.exit("--via needs a value: leaf | castspell")
        del argv[i:i + 2]
    if via not in ("castspell", "leaf"):
        sys.exit(f"--via must be 'castspell' or 'leaf', got {via!r}")

    # Nothing on the CastSpell path reads the combat mode (static analysis of the
    # MagicSystem code finds no reference to it), so this is not needed to make the client emit a cast. It is
    # here because the SERVER validates the caster's stance, and because it lets us
    # test that claim rather than assume it.
    set_magic = "--magic" in argv
    if set_magic:
        argv.remove("--magic")
    set_magic = set_magic or os.environ.get("AC_CAST_MODE", "").lower() == "magic"

    mode = argv[0] if argv else "auto"

    casts = []    # decoded cast_sent events -- ground truth on the wire
    leaves = []   # leaf_enter events -- ground truth on the arguments
    freehands = []
    notices = []
    entered = []  # castspell_enter
    lookups = []  # inq_spell_base
    compats = []  # object_compatible
    others = []
    js_errs = []
    log = []
    t0 = time.monotonic()

    def on_message(mo, data):
        if mo.get("type") != "send":
            log.append((time.monotonic() - t0, {"type": "js_err", "raw": str(mo)}))
            print(f"  [JS ERR] {mo}")
            return
        p = mo["payload"]
        log.append((time.monotonic() - t0, p))
        kind = p.get("type")
        if kind == "cast_sent":
            casts.append(p)
            what = "TARGETED" if p["targeted"] else "UNTARGETED"
            tgt = f" target=0x{p['target']:08X}" if p["targeted"] else ""
            print(f"  [CAST SENT] op=0x{p['opcode']:02X} {what} "
                  f"spell=0x{p['spell']:04X}{tgt}")
        elif kind == "leaf_enter":
            leaves.append(p)
            print(f"  [LEAF] {p['leaf']}(target=0x{p['target']:08X}, "
                  f"spell=0x{p['spell']:04X})")
        elif kind == "freehands":
            freehands.append(p)
            print(f"  [FreeHandsAndCastSpell] spell=0x{p['spell']:04X} "
                  f"target=0x{p['target']:08X}")
        elif kind == "castspell_enter":
            entered.append(p)
            print(f"  [CastSpell ENTER] arg0=0x{p['arg0']:08X} arg1=0x{p['arg1']:08X} "
                  f"arg2=0x{p['arg2']:08X} ecx=0x{p['ecx']:08X}")
        elif kind == "inq_spell_base":
            lookups.append(p)
            print(f"  [InqSpellBase] spell=0x{p['spell']:04X} "
                  f"found={p['found']}")
        elif kind == "object_compatible":
            compats.append(p)
            print(f"  [ObjectCompatibleWithSpell] target=0x{p['target']:08X} "
                  f"spell=0x{p['spell']:04X} ok={p['ok']}")
        elif kind == "chat_notice":
            notices.append(p)
            # Channel 0x1A carries both CastSpell's refusal messages and the ordinary
            # "You cast X on Y" line, so this is context, not a verdict.
            print("  [CHAT] client printed a notice (channel 0x1A)")
        elif kind == "weenie_order":
            others.append(p)
        elif kind == "js_err":
            # A queued game call threw on the render thread. This is the channel that
            # exists to surface exactly that, so make it loud -- otherwise the run looks
            # like an ordinary "no cast" and the fault (e.g. a drifted offset) is missed.
            js_errs.append(p)
            print(f"  [JS ERR] queued job threw: {p.get('err')}")

    s = ac_frida_target.attach()
    sc = s.create_script(_load.read_script("cast", HERE))
    sc.on("message", on_message)
    sc.load()
    time.sleep(0.2)
    try:
        exit_code = _run(sc, s, mode, argv, via, set_magic, locals())
    finally:
        _detach(sc, s)
    sys.exit(exit_code)


def _run(sc, s, mode, argv, via, set_magic, ctx):
    # Event buffers and the log live in main()'s on_message closure; pull them back out.
    casts, leaves, others, notices = ctx["casts"], ctx["leaves"], ctx["others"], ctx["notices"]
    lookups, compats, entered = ctx["lookups"], ctx["compats"], ctx["entered"]
    freehands, js_errs, log = ctx["freehands"], ctx["js_errs"], ctx["log"]

    # prologues() reads bytes directly (not queued), so it returns even if EndScene is
    # stalled; the first queued call is magic_state, so bound that one to fail fast.
    pro = sc.exports_sync.prologues()
    print("prologues:")
    ok = True
    for k, hexs in pro.items():
        good = looks_like_code(hexs)
        ok = ok and good
        print(f"  {k:20s} {hexs}   {'ok' if good else 'SUSPECT'}")
    if not ok:
        sys.exit("an address has a suspect prologue -- aborting before calling")

    state = _bounded(sc.exports_sync.magic_state, 8.0, "magic_state()")
    if state["magicSystemNull"]:
        sys.exit("ClientMagicSystem singleton is null (not in-world?) -- CastSpell would "
                 "silently no-op")
    print(f"\nmagic system @ {state['magicSystem']}   "
          f"selected = 0x{state['selected']:08X}   "
          f"componentsRequired = {state['componentsRequired']}")
    print(f"spellTable = {state['spellTable']}   "
          f"componentTable = {state['componentTable']}   "
          f"selectedSpell = 0x{state['selectedSpell']:04X}")
    print(f"combatMode = {_mode_name(sc.exports_sync.combat_mode())}")
    if state["spellTableNull"]:
        print("  !! spellTable is NULL -- CastSpell lazily loads it and returns "
              "silently if the load fails. Casting once from the game spellbook UI "
              "will populate it.")

    book = sc.exports_sync.spellbook()
    player, spells = book["player"], book["spells"]
    print(f"player = 0x{player:08X}   known spells: {len(spells)}")

    if mode == "book":
        names = sc.exports_sync.spell_names()
        for spell in spells:
            info = names.get(str(spell)) or {}
            label = info.get("name") or "(not in spell table)"
            flag = " [self-targeted]" if info.get("selfTargeted") else ""
            print(f"  0x{spell:04X} ({spell:5d})  {label}{flag}")
        return 0

    if mode == "trace":
        secs = float(argv[1]) if len(argv) > 1 else 30.0
        print(f"\nwatching for {secs:.0f}s -- cast from the spellbook now. "
              "Nothing is sent by this tool.")
        t_end = time.monotonic() + secs
        while time.monotonic() < t_end:
            time.sleep(0.2)
        _report(casts, leaves, others, notices, lookups, compats, entered, freehands,
                via, traced=True)
        _write_log(log)
        return 0 if casts else 1

    if mode == "auto":
        if not spells:
            sys.exit("spellbook is empty (or the walk failed) -- cannot auto-pick a spell")
        spell = spells[0]
        target = 0
    else:
        spell = _int(mode)
        target = _int(argv[1]) if len(argv) > 1 else 0
        if spells and spell not in spells:
            print(f"  !! spell 0x{spell:04X} is NOT in the spellbook -- "
                  "CastSpell will find no CSpellBase and return silently")

    if set_magic:
        print(">>> SetCombatMode(MAGIC)  (waiting for stance transition)")
        sc.exports_sync.set_mode(COMBAT_MODE_MAGIC)
        # Poll rather than blind-sleep: the client sends the cast regardless of stance,
        # so a failed transition shows up only as a silent server-side refusal.
        deadline = time.monotonic() + 5.0
        cm = None
        while time.monotonic() < deadline:
            cm = sc.exports_sync.combat_mode()
            if cm and cm["mode"] == COMBAT_MODE_MAGIC:
                break
            time.sleep(0.2)
        print(f"    combatMode = {_mode_name(cm)}")
        if not cm or cm["mode"] != COMBAT_MODE_MAGIC:
            print("    !! did not reach MAGIC -- the client will still send the cast, "
                  "but the server will refuse it from a non-magic stance")

    cm = sc.exports_sync.combat_mode()
    if cm and cm["mode"] != COMBAT_MODE_MAGIC:
        print(f"  !! combatMode = {_mode_name(cm)}, not MAGIC. The cast WILL leave the "
              "client, but the server rejects casts from a non-magic stance. Pass --magic.")

    if target:
        print(f">>> select(0x{target:08X})")
        now = sc.exports_sync.select(target)
        print(f"    selected object is now 0x{now:08X}")
        if now != target:
            print("    !! selection did not stick -- a targeted cast will be refused")
        print(f"    ObjectCompatibleWithSpell = {sc.exports_sync.compatible(target, spell)}")
        time.sleep(0.3)

    if via == "leaf":
        # Bypass CastSpell: no target resolution, no component check. A self-buff
        # driven this way must still go out as CastTargetedSpell(player, spell) --
        # sending it untargeted is what CastSpell exists to prevent.
        if target:
            print(f">>> CM_Magic_Event_CastTargetedSpell(0x{target:08X}, 0x{spell:04X})")
            accepted = sc.exports_sync.cast_targeted(target, spell)
        else:
            print(f">>> CM_Magic_Event_CastUntargetedSpell(0x{spell:04X})")
            accepted = sc.exports_sync.cast_untargeted(spell)
        print(f"    leaf returned: {accepted}")
    else:
        print(f">>> ClientMagicSystem::CastSpell(0x{spell:04X})  "
              f"(client resolves self/untargeted/targeted)")
        sc.exports_sync.cast_spell(spell)

    drain = float(os.environ.get("AC_CAST_DRAIN", "6"))
    t_end = time.monotonic() + drain
    while time.monotonic() < t_end:
        time.sleep(0.2)

    _report(casts, leaves, others, notices, lookups, compats, entered, freehands,
            via, traced=False)
    _write_log(log)
    return 0 if casts else 1


def _report(casts, leaves, others, notices, lookups, compats, entered, freehands,
            via, traced):
    print(f"\ncasts sent to server: {len(casts)}  "
          f"(leaf entries: {len(leaves)}, other weenie orders: {len(others)})  "
          f"=> {'CAST FIRED' if casts else 'no cast observed'}")

    # Cross-check: the args the leaf received must match what landed on the wire.
    for leaf, order in zip(leaves, casts):
        if leaf["spell"] != order["spell"] or leaf["target"] != order["target"]:
            print(f"  !! MISMATCH leaf {leaf} vs wire {order} -- argument order is wrong")

    if casts or traced or via != "castspell":
        return

    # Walk CastSpell's exits in the order the client does, and name the one we hit.
    # A chat notice is deliberately NOT treated as evidence of refusal: channel 0x1A
    # also carries the ordinary "You cast X on Y" message on a successful cast.
    if not entered:
        print("  CastSpell was never entered. Our call did not land -- check the "
              "main-thread queue, not the game state.")
    elif not lookups:
        print("  CastSpell returned before CSpellTable::InqSpellBase. With a non-null "
              "spellTable above, the only remaining exit is a null magic system.")
    elif not any(l["found"] for l in lookups):
        spell = lookups[-1]["spell"]
        print(f"  CSpellTable::InqSpellBase(0x{spell:04X}) returned NOT FOUND, so "
              "CastSpell returned before sending. The id is in the spellbook but has no "
              "CSpellBase in the client's spell table.")
    elif compats and not compats[-1]["ok"]:
        c = compats[-1]
        print(f"  ObjectCompatibleWithSpell(target=0x{c['target']:08X}, "
              f"spell=0x{c['spell']:04X}) = False -- the selected object is not a legal "
              "target for this spell, so CastSpell returned without sending.")
    elif not freehands:
        print("  CastSpell resolved the spell but never reached FreeHandsAndCastSpell. "
              "Most likely a required component is missing (componentsRequired above), "
              "or the spell needs a target and nothing valid is selected. The client "
              "prints the reason in the chat window"
              f"{' -- it raised a notice this run' if notices else ''}.")
    elif not leaves:
        print("  FreeHandsAndCastSpell ran but reached no cast leaf. Inspect cast_log.txt.")


def _write_log(log):
    logpath = os.environ.get("AC_CAST_LOG", os.path.join(HERE, "cast_log.txt"))
    with open(logpath, "w") as f:
        for ts, ev in log:
            f.write(f"{ts:7.3f}  {ev}\n")
    print(f"event log: {logpath} ({len(log)} events)")


if __name__ == "__main__":
    main()
