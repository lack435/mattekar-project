# Magic casting -- the outbound wire path and busy lifecycle

How a spell cast leaves the 2015 client for the server and how its UI busy counter
opens and closes. The bridge cast channel (`AcInput.spell_id` + `cast_seq`;
`bridge/src/input_apply.cpp` `ApplyMagicCast`, `magic_cast_channel.h`) latches the
counter on attach/login and calls `CastSpell` once per new sequence. RVAs off the
fixed base `0x400000`.

Tools:
- `re/tools/frida/magic_cast_probe.js` -- passive oracle: the send funnel
  `Proto_UI::SendToWeenie` (`0x1473D0`) + `SendBlob` (`0x147300`), the magic
  producer chain, `ClientUISystem::Increment/DecrementBusyCount`,
  `Proto_UI::UICounterFailedSend`, the server UseDone path, and the live `m_cBusy`
  value. Every hooked address is prologue-checked first. Addresses cross-check to
  `re/chorizite/ui.md`, `magic-combat.md`, and `symbols/entrypoints.tsv`.
- `re/tools/frida/ac_magic_cast.py` -- orchestrator that loads the `cast.js` driver
  (owns EndScene via replaceFast) plus the passive probe. Because `cast.js` drives
  from a replaceFast drain (ordinary code), the probe's `Interceptor.attach` hooks
  fire for its casts (no nested-hook blindness).
- `re/tools/frida/ac_magic_cast_input_verify.py` -- drives the bridge channel with the
  passive probe as oracle.

## CastSpell ABI

`ClientMagicSystem::CastSpell` @ RVA `0x168DE0` is a **static cdecl**
`void CastSpell(unsigned int spellID, bool targetIsSelected)`; prologue
`81 ec 48 01 00 00`. `ecx=0` at entry: the leading `void* this` static analysis infers
is not a real receiver. It resolves the target itself: self-targeted bit
(`CSpellBase._bitfield & 8`) -> the local player; untargeted (`InqTargetType==0`) ->
`CastUntargetedSpell`; else `CastTargetedSpell(target, spell)` against the selection.
An id not in the spell table resolves nothing and sends nothing (busy untouched).

## The cast order on the wire

Both cast opcodes ride the OrderHdr (`[magic u16 0xF7B1][UI-counter stamp u32]`)
then the message opcode.

`0x4A` targeted cast, **len 20**:
```
b1 f7 00 00  46 00 00 00  4a 00 00 00  16 00 00 50  06 00 00 00
magic F7B1   stamp        opcode 0x4A  target iid   spell id (u32)
 +0           +4           +8           +12          +16
```
`0x48` untargeted cast, **len 16**:
```
b1 f7 00 00  60 00 00 00  48 00 00 00  05 00 00 00
magic F7B1   stamp        opcode 0x48  spell id (u32; no target)
 +0           +4           +8           +12
```

A self-buff sends `0x4A` with target = the local player iid; a targeted cast sends the
selected object iid. The spell id is a full u32 on the wire though ids are <= 16 bits.

## The producer chain

Recovered from send backtraces with each `E8 rel32` callsite decoded:

```
[UI input: ClientCombatSystem::HandleMagicAction 0x16B420
   -> gmSpellcastingUI::Cast 0x0C6C40 / RecvNotice_CastCurrentSpell 0x0C6FF0]   (from symbol tables; not driven live)
ClientMagicSystem::CastSpell 0x168DE0
  -> ClientMagicSystem::FreeHandsAndCastSpell 0x167C90   [ret 0x168EE6]
    -> CM_Magic_Event_CastTargetedSpell 0x2A3E60   [ret 0x167CD2]   (targeted / self-buff; args (target, spell))
       or CM_Magic_Event_CastUntargetedSpell 0x2A3F70                (untargeted)
      -> Proto_UI::SendToWeenie 0x1473D0   [0x4A ret 0x2A3F4A, 0x48 ret 0x2A401A]
        -> Proto_UI::SendBlob 0x147300
    -> ClientUISystem::IncrementBusyCount 0x165610   [ret 0x167CE1]   (busy++ -- OPEN)

... when the SERVER answers the cast (message id 0x1C7):
CM_Item::DispatchUI_UseDone 0x2A9470   (checks msg[0]==0x1C7, reads msg[+4]=etype)
  -> ClientUISystem::Handle_Item__UseDone 0x1656A0   (INLINE m_cBusy-1 -- CLOSE; NOT DecrementBusyCount)
```

Prologues: CastSpell `81 ec 48 01 00 00`, FreeHandsAndCast `a1 58 da 83 00`,
CastTargeted `83 ec 0c 53 56 57`, CastUntargeted `83 ec 0c 53 56 57` (sibling).
`gmSpellcastingUI` has no busy references (static), so a UI-driven cast and a
programmatic `CastSpell` have the same busy footprint.

## Stance and server acceptance

- `ClientCombatSystem::combatMode` (`this+0x1C`) is written synchronously by
  `SetCombatMode`, so `combatMode == MAGIC` is not a server-settle indicator.
- The client sends the cast regardless of stance; the **server** gates acceptance
  on stance. A cast from settled NONCOMBAT, or immediately after
  `SetCombatMode(MAGIC)`, leaves the client but is refused; casts after a ~3 s MAGIC
  settle are accepted.
- "Packet left" (a `0x48`/`0x4A` order at `SendToWeenie`) and "server accepted" (a
  live mana deduction) are different signals. The client does not pre-deduct mana.
  An accepted cast holds `m_cBusy` at +1 for the ~1.2-1.4 s windup; a refused cast
  opens and closes within ~150 ms. Insufficient-mana behavior is untested.

## UI busy-counter lifecycle

- `m_cBusy` is `ClientUISystem+0x14` (IncrementBusyCount `mov edx,[ecx+0x14]; inc`).
  Singleton via `GetUISystem` `0x164D30`; `s_pUISystem` global (a
  `ClientUISystem**`) at RVA `0x471354`. It is a uint32 used as a signed counter and
  CAN underflow. `UpdateCursorState` shows the busy cursor while `m_cBusy != 0`.
- **Open:** `FreeHandsAndCastSpell` increments once per cast, after issuing the leaf.
- **Close:** the server's UseDone GameEvent (`0x1C7`) through
  `Handle_Item__UseDone`, which decrements **inline**; `DecrementBusyCount`
  (`0x165630`) is never called for casts, so a probe hooking only it sees nothing.
  The server sends UseDone for refused casts too.
- `CastSpell`/`FreeHands` is therefore self-balancing for accepted and refused casts,
  with no accumulation over repeats. The UseDone `etype` (msg[+4]) is 0 for normal
  casts; non-zero WeenieError values are not decoded or relied upon.
- `Proto_UI::UICounterFailedSend` (`0x1473B0`) decrements `Proto_UI::eventCounter_`
  (VA `0x846F38`) on a failed send.

## The safe entrypoint / balancing rule for the bridge cast channel

- Drive **`ClientMagicSystem::CastSpell` (`0x168DE0`)** (or `FreeHandsAndCastSpell`
  `0x167C90`), the path that increments `m_cBusy`. No manual busy balancing: the
  server's UseDone closes the counter.
- **DO NOT drive the raw leaves** (`CM_Magic_Event_CastTargetedSpell` `0x2A3E60` /
  `CastUntargetedSpell` `0x2A3F70`) for a live cast: the server accepts and answers
  them with a UseDone (`m_cBusy - 1`), but they skip the FreeHands `+1`, so each one
  underflows `m_cBusy` below zero (`0 -> -1 -> -2`) and pins the UI to the busy
  cursor. They are "busy-neutral" only on the send side.
- The balance depends on the server answering. If a UseDone never arrives
  (disconnect, dropped packet, silent discard), `m_cBusy` stays at +1 until the next
  UseDone or a session reset (`ClientUISystem` ctor / `OnBeginCharacterSession` zero
  it; a relog restores 0). The bridge does not watchdog this.
- Deferred: a harness assertion that a `CastSpell` cast emits the expected
  `0x4A`/`0x48` order and returns `m_cBusy` to its pre-cast baseline with no drift
  across repeats.
