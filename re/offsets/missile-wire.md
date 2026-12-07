# Melee/missile attack -- the outbound wire path

How an attack leaves the 2015 client for the server. RVAs off the fixed base
`0x400000`.

Tools:
- `re/tools/frida/missile_wire_probe.js` -- passive oracle. Hooks the send funnel
  `Proto_UI::SendToWeenie` (`0x1473D0`) and `Proto_UI::SendBlob` (`0x147300`), plus
  passive enter-hooks on `ExecuteAttack` (`0x16C8C0`),
  `Event_TargetedMissileAttack` (`0x2AACC0`), and `Event_TargetedMeleeAttack`
  (`0x2AAB70`). It never calls into the client; every hooked address is
  prologue-checked before its hook is installed.
- `re/tools/frida/ac_missile_wire.py` -- orchestrator. Attaches the probe and
  drives idle / melee / missile / high / low / long-hold windows through
  `tools/harness/combat_harness.py` and `equip_harness.py`.

Every weenie-directed game action is packed into an `OrderHdr` blob and handed to
`Proto_UI::SendToWeenie`, the single funnel to the game server (there is no
alternate funnel: `SendBlob` sees every `SendToWeenie` order). Hooking the funnel
and reading its backtrace recovers the producer without assuming an opcode.

## The order on the wire

A missile attack emits opcode `0x0A` through `SendToWeenie`, length 24 (medium
height, power 1.0):

```
b1 f7 00 00  27 00 00 00  0a 00 00 00  97 0a 00 80  02 00 00 00  00 00 80 3f
```

| off | bytes | field | value in the excerpt |
|---|---|---|---|
| +0  | `b1 f7 00 00` | OrderHdr magic `0xF7B1` (u16) + pad | ordered game action |
| +4  | `27 00 00 00` | UI-counter stamp (u32) | increments per order |
| +8  | `0a 00 00 00` | message opcode (u32) | **0x0A** (missile attack) |
| +12 | `97 0a 00 80` | target iid (u32) | the selected object |
| +16 | `02 00 00 00` | attack height (u32) | 1 = HIGH, 2 = MEDIUM, 3 = LOW |
| +20 | `00 00 80 3f` | attack power (f32) | client-set from its own charge |

Melee is the exact structural mirror: opcode `0x08`, same 24-byte layout:

```
b1 f7 00 00  55 00 00 00  08 00 00 00  35 02 00 80  02 00 00 00  00 00 80 3f
```

The power field location is proven; its value is set by the client's charge (the
bridge drives `attack_power=0.0`), so value semantics are observed, not controlled.

## The call path

Read from backtraces at the `SendToWeenie` / `Event_*` entries, with each
`E8 rel32` callsite decoded:

```
bridge AC_IN_ATTACK (input_apply, acbridge.dll)
  -> ClientCombatSystem::EndAttackRequest   0x16CE30
    -> ClientCombatSystem::ExecuteAttack     0x16C8C0
      -> CM_Combat::Event_TargetedMissileAttack  0x2AACC0   [call @ 0x16C914]
         (args: target, height, power=f32)
        -> Proto_UI::SendToWeenie             0x1473D0   [call @ 0x2AADE5]
          -> Proto_UI::SendBlob               0x147300
```

- `0x16C914`: `57 e8 a7 e3 13 00` = `push edi; call 0x2AACC0` (missile branch of
  `ExecuteAttack`); the melee branch is the adjacent call at `0x16C925` ->
  `0x2AAB70`.
- `0x2AADE5`: `57 e8 e6 c5 e9 ff` = `push edi; call 0x1473D0`. Melee's producer
  calls `SendToWeenie` from `0x2AAC9A` inside `Event_TargetedMeleeAttack`.

Prologue bytes (pre-hook):
- `Event_TargetedMissileAttack` 0x2AACC0: `83 ec 0c 53 56 57 e8 d5`
- `Event_TargetedMeleeAttack`   0x2AAB70: `83 ec 0c 53 56 57 e8 25`
- `ExecuteAttack`               0x16C8C0: `53 56 8b f1 33 db 57 88`  (thiscall)
- `SendToWeenie`                0x1473D0: `53 32 db e8 98 a3 ff ff`  (cdecl)

**Measurement trap:** Frida does not re-enter `Interceptor.attach` hooks for calls
issued from inside another hook on the same thread. Calling `EndAttackRequest` from
a job inside an `EndScene` interceptor makes these leaf hooks blind to the chain
(it looks as if missile attacks bypass `ExecuteAttack`; they do not). Drive attacks
through the bridge input channel so the client runs the chain on its own thread.

## One request -> many orders

A held missile attack emits a stream of discrete `0x0A` orders, one per
fire/reload cycle (each with its own stamp and power), for as long as the button
is held and a target survives; `Event_TargetedMissileAttack` fires once per order.

## Limits

- `AcInventoryItem` has no stack-count field, so the inventory channel shows ammo
  presence (launcher at `0x00400000`, ammo at `0x00800000`) but not depletion. The
  no-ammo case has not been exercised.
- Only the client's outbound funnel is observed: server acceptance or damage is not
  established by this path.
- Deferred: a combat-harness assertion that a held missile attack emits a
  `SendToWeenie` order with `opcode == 0x0A`, `target ==` the selected iid, and the
  requested height at `+16`.
