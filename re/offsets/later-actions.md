# Later actions: sit, animation emote, text emote

The client's sit stance, animation emotes, and text-emote candidates. Sit and the
one-shot emotes are driven by `bridge/src/input_apply.cpp` (validated emote ids in
`AcBridge_IsValidAnimationEmote`); text emote is not implemented. Image base
`0x400000`, no ASLR. RE tool: `re/tools/frida/ac_later_actions.py` +
`later_actions_probe.js`:

```
py re/tools/frida/ac_later_actions.py verify              # prologues, instance, state (no side effects)
py re/tools/frida/ac_later_actions.py sit    --seconds 3  # drives the sit matrix; leaves you standing
py re/tools/frida/ac_later_actions.py harvest-emotes --seconds 30
py re/tools/frida/ac_later_actions.py emote-test <observed-id> --from <harvest.jsonl>
py re/tools/frida/ac_later_actions.py emote-map                  # dump the initialized emote table (ACE-named)
py re/tools/frida/ac_later_actions.py emote-verify <table-id>    # fire a table-proven emote once; verify idle return
py re/tools/frida/ac_later_actions.py text-emote --seconds 30    # PASSIVE only; never calls the path
```

`--log <file>.jsonl` writes the structured record stream.

## Shared mechanism

### SetMotion is the semantic motion entry

`ACCmdInterp::SetMotion` at RVA `0x18C140` (VA `0x58C140`):

```
0x58c140  8b 41 08                mov  eax, [ecx + 8]        ; this+8 = player CPhysicsObj
0x58c143  81 ec 0c 01 00 00       sub  esp, 0x10c
0x58c149  85 c0                   test eax, eax              ; player slot null?
0x58c14b  74 49                   je   0x58c196              ; -> silent early bail
0x58c14d  0f b6 8c 24 14 01 00 00 movzx ecx, byte [esp+0x114]; arg2 fOn (read as a BYTE)
0x58c155  8b 84 24 10 01 00 00    mov  eax, [esp+0x110]      ; arg1 motion (dword)
0x58c15c  8b 15 58 da 83 00       mov  edx, [0x83da58]       ; SmartBox global
```

- ABI: `void __thiscall(void* this, uint32_t motion, int fOn)`; `fOn` is consumed as
  a byte.
- It bails silently (void) when `this+8` (the player `CPhysicsObj`) is null.
- It is a generic dispatcher: it packages `{motion, fOn, type=4}` and
  virtual-dispatches via `SmartBox+0xB8` vtbl `+0x98`, so the same call drives
  locomotion, stances, and emotes.

### Instance discovery

The single `ACCmdInterp` instance is found by scanning committed rw memory for its
vtable pointer (VA `0x7E4BD0`) and validating `instance+8 == *player_object`
(`player_object` at RVA `0x444D68`). It is heap-allocated per login: re-resolve each
session.

### Call on the main thread from the EndScene pump

`Client::UseTime` (RVA `0x11FA0`) fires under ~1/s when the client is not focused,
which stalls a queued call by more than a second; the `EndScene` per-frame hook fires
every frame. Queue active calls and drain them from EndScene (UseTime only as a
fallback). A Frida Interceptor coexists with the bridge's inline EndScene hook.

## Sit

Observable: the local player's current forward MotionCommand at `MI+32`, where
`MI = *(*(player + 196) + 0)` (the interpreted-motion object inside
`movement_manager`; mirror at `MI+76`).

1. **Sit stance command = `0x41000013`.** Standing idle rests at `0x41000003` (Ready);
   `SetMotion(0x41000013, fOn=1)` transitions Ready -> sit.
2. **Sit is sustained by a single ON call**, with no repeat calls or heartbeat.
3. **`SetMotion(0x41000013, fOn=0)` does NOT stand the character.** (fOn=0 on a
   locomotion command such as WalkForward does stop it and returns to Ready.)
4. **Leaving sit = issuing the Ready stance** (`SetMotion(0x41000003, fOn=1)`). Any
   locomotion command also overrides sit, and stopping it returns to Ready, not to
   sit -- movement cancels sit, so never auto-re-sit after movement.
5. **Requests are silent.** Setting an active stance changes nothing, a null player
   bails, and the function returns `void`: read `MI+32` to confirm a change.
6. Position, velocity, PhysicsState (`+168`), and heading do not change on sit/stand;
   `MI+32` is the reliable observable.

Bridge contract: edge-triggered sit toggle (press -> sit ON if standing, Ready if
sitting); movement clears the sit latch. On input-stale, disable, focus loss,
logout, or eject, force Ready (`SetMotion(0x41000003, fOn=1)`), never a sit-OFF. A
character change resets the stance; re-resolve the instance. Sit is distinct from
the locomotion buttons and the text channel. Not characterized: whether sit survives
a relog, and sit vs combat stance (only peace mode was exercised).

## Animation emote

### Source: the initialized emote table

`ACCmdInterp::InitializeEmoteInputActionHash` (RVA `0x18C340`) populates
`ACCmdInterp.m_hashEmoteInputActionsToCommands` (at `ACCmdInterp+0xCC`) with a
straight run of `hash.insert(&inputAction, &command)` calls (`push KEYPTR; push
VALPTR; mov ecx,esi; call insert`). Dereferencing the pairs yields **91 pairs**. Each
KEY is a MotionCommand-encoded player-usable emote id; the value is the internal
command it maps to. Names come from ACE's `MotionCommand` enum.

- **49 keys are one-shot social emotes** (family `0x13......`), e.g.:

  ```
  0x1300004c Cheer     0x1300007a Beckon      0x1300007c BlowKiss    0x1300007d BowDeep
  0x1300007e ClapHands 0x1300007f Cry         0x13000079 ShakeFist   0x13000080 Laugh
  0x13000083 Nod       0x13000084 Point       0x13000085 ShakeHead   0x13000090 YawnStretch
  ```

- `0x43......` "-State" poses (e.g. `0x430000f1` WaveState, `0x430000ed`
  ClapHandsState, `0x430000ec` BowDeepState) and `0x41......` stances (`0x41000013`
  Sitting) are holdable, like sit.

### Channel

On `MI = *(*(player+196)+0)`:

- **`MI+32`** (mirror `MI+76`) is the sustained stance/forward command. Holdable
  emotes and stances set it and hold until Ready is issued (fOn=0 does not clear
  them).
- **`MI+16`** is the one-shot ACTION-list node pointer, the load-bearing signal: for
  a `0x13......` gesture it goes 0 -> heap -> 0 as the animation plays and drains,
  while `MI+32` stays Ready. `MI+100`/`+104` (a second node pair) and
  `MI+128`/`+132` (a game-time start stamp) move in lockstep (corroborating only).
- **`SetMotion(id, fOn=1)` is sufficient** for a one-shot emote and no release is
  required: the action channel self-drains to idle in 0.5-3 s (Nod 0.58 s, Laugh
  1.87 s, Cheer 2.01 s).
- The bridge accepts only the live-verified Nod `0x13000083`, Cheer `0x1300004C`,
  and Laugh `0x13000080`. Never fire a guessed id; ids absent from the table and
  creature-only ids are silently ignored for the player.

The Chorizite addresses for the `RawMotionState`/`InterpretedMotionState`/
`CMotionInterp` methods (e.g. `AddAction`, `motions_pending`) are mis-resolved for
this build (mid-instruction), so read the action channel from the `MI` fields rather
than hooking those functions.

## Text emote (not implemented; candidates only)

Two candidates were prologue-checked and observed passively; neither was called.

Candidate A, RVA `0x1798A0` (VA `0x5798A0`) -- `__cdecl`-shaped, 2 dword stack args,
no `ecx` receiver; builds a string into a stack local via helper `0x576890`
(hidden output pointer):

```
0x5798a0  8b 44 24 08    mov  eax, [esp+8]        ; arg1
0x5798a4  8b 4c 24 04    mov  ecx, [esp+4]        ; arg0
0x5798a8  56 57          push esi / push edi
0x5798aa  50 51          push eax / push ecx      ; arg1, arg0
0x5798ac  8d 54 24 18    lea  edx, [esp+0x18]     ; stack-local output buffer
0x5798b0  52             push edx
0x5798b1  e8 da cf ff ff call 0x576890            ; builds a string from the two args
```

Candidate B, RVA `0x2A4F40` (VA `0x6A4F40`) -- `__cdecl`-shaped, reads `arg0` at
`[esp+0x1c]`, calls helper `0x5473a0` first (consistent with building an outbound
event from a string):

```
0x6a4f40  83 ec 0c       sub  esp, 0xc
0x6a4f43  53 56 57       push ebx / esi / edi
0x6a4f46  e8 55 24 ea ff call 0x5473a0            ; fetch a context/handle (result saved)
0x6a4f4b  8b 5c 24 1c    mov  ebx, [esp+0x1c]     ; arg0
0x6a4f4f  89 44 24 14    mov  [esp+0x14], eax
```

Unconfirmed: that these are the emote path, the receiver, argument semantics and
string ownership/encoding, the outbound opcode, the return value, and failure
behavior. Establish these live before any use.
