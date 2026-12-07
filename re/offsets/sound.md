# Sound subsystem -- SoundManager, SoundBuf, the voice ring, and the preference gates

RE facts behind ADR 0025 audio ownership (`bridge/src/sound_hook.cpp`,
`sound_egress.cpp`, `sound_control.cpp`; UE `FAcFaithfulVoiceRing`). Addresses are VAs in
the 2015-06-12 `acclient.exe` (RVA = VA - `0x400000`); struct sizes are asserted
against the PDB struct database.

## 1. The trigger paths and their eight public entries

All eight entries are **`__cdecl`, return `void`**, and take no receiver: the leading
`void *self` Ghidra infers is phantom (verified by prologue: each opens by reading its
gate byte(s), then stack args, and returns with no `ret` immediate).

| Addr | Function | Args | Entry preference gate | Dispatch route |
|---|---|---|---|---|
| `0x551340` | `PlaySoundA` | `DID, CPhysicsObj*` | `0x820074` AND `(0x82008c==0 OR 0x838197)` | positional wrapper `0x550D80` |
| `0x5513B0` | `PlaySoundA__1` | `DID, CPhysicsObj*, float pri, float prob, float vol` | same | `PlayProbability(prob)` then wrapper `0x550D80` |
| `0x551700` | `PlaySoundA__2` | `SoundType, CPhysicsObj*, float` | same | `GetSound` -> `PlayProbability` -> wrapper (the `CPhysicsObj::play_sound` entry) |
| `0x551780` | `PlaySoundA__3` | `SoundType, CPhysicsObj*` | same | `GetSound` -> `PlayProbability` -> wrapper |
| `0x551430` | `PlayAmbientSound` | `SoundType, CSoundTable*, Position*, float` | `0x82007c` **only** | `GetSound` -> `rand()<prob` -> wrapper `0x550D80` |
| `0x5514C0` | `PlayAmbientSoundFromCenter` | `SoundType, CSoundTable*, float` | `0x82007c` **only** | `GetSound` -> `rand()<prob` -> `GetAttenuation` -> funnel `0x550AD0` |
| `0x551560` | `PlaySoundFromCenter` | `SoundType, CSoundTable*` | `0x820084` AND `(0x82008c==0 OR 0x838197)` | `GetSound` -> `PlayProbability` -> `GetAttenuation` -> funnel `0x550AD0` |
| `0x5515F0` | `PlaySoundFromCenter__1` | `DID, float` | `0x820084` AND `(0x82008c==0 OR 0x838197)` | hash lookup -> `GetAttenuation` -> funnel `0x550AD0` |

- **`PlaySoundA__1` drops its `pri` argument** (it calls `PlaySoundInternal(..., vol,
  0)`), which is why the protocol keeps `priority` (caller) and `ring_priority` (what
  arbitration used) as separate fields.
- Every world/interface entry re-tests the only-when-active pair, and the funnel tests
  it again: neutralization must cover the entry gate AND the funnel gate (section 8).
- The server-sound path: `SmartBox::HandleSoundEvent` (VA `0x452000`, thiscall) ->
  `CPhysicsObj::play_sound` (VA `0x50FF30`, thiscall) -> `PlaySoundA__2`.
- `GetSound` (`0x551290`) is the sound-table die roll: `Random_RollDice__1` across
  `num_stdatas_`, copies `sound_id_/priority_/probability_/volume_` into a caller
  `SoundData`, and returns the `SoundBufRef` via hash find. Sound-table selection is
  client authority, and `SoundData.priority_` becomes `ring_priority`.
- Most requests never reach the funnel: the client's own `GetSound` /
  `PlayProbability` / table / attenuation stages reject them (hundreds of entry calls
  per dozen dispatches in town). Rejected plays publish nothing. `GetAttenuation`
  (`0x550C30`) returns 0 for far/quiet sounds, so a standing-still client dispatches
  little.
- `CreateSound` (`0x551800`) and `DestroySound` (`0x551870`) are cdecl `void(DID)`
  refcount operations on `SoundBufRef+0x18` (construct/insert a 0x24-byte ref, or
  delete at zero). A balanced `CreateSound` / `PlaySoundA__1` / `DestroySound` is
  lifetime-safe because the funnel synchronously duplicates the cached `SoundBuf` into
  its own ring slot.
- A client that booted with sound gated off never populates the sound cache; enabling
  the gates mid-session does not load sounds until a fresh landblock load (e.g. a
  teleport) runs `CreateSound`.
- `MediaMachine_Update_Sound` (`0x4659E0`): a UiLayout sound descriptor of type 0
  treats `m_file` as a direct Wave DID (centered direct overload); a nonzero type
  treats it as a SoundTable and calls `PlaySoundFromCenter(sound_type, table)`. The
  retail interface-sound denominator therefore includes every candidate type in each
  referenced table (all retail UiLayout sound media are `UI_ButtonPress` into table
  `0x2000004B`).
- `CRegionDesc::GetSTBDesc` selects the ambient profile from the land terrain word:
  `(terrain_word >> 2) & 0x1F` is the terrain type and `(terrain_word >> 11) & 0x1F`
  its scene slot.

## 2. The funnel -- `SoundManager::PlaySoundInternal(SoundBufRef*, pan, gain)` @ `0x550AD0`

Static cdecl, three stack args (`SoundBufRef*`, `int pan`, `int gain`); the 5-arg
positional member at `0x550D80` is the separate pan/attenuation wrapper. In order
(the ordering is load-bearing):

1. **Top gate:** `if (0x82008c != 0 && 0x838197 == 0) return;`.
2. **First pass** from cursor `0x8703b8` over the 16 `SoundPlayingData` slots at
   `0x870520`: take the first slot whose `buffer == NULL`, or `buffer->m_pBuf == NULL`,
   or `(SoundBuf_GetStatus(buffer) & 1) == 0` (`DSBSTATUS_PLAYING` clear) -- stop,
   destruct, delete, take it.
3. **Second pass** (only if pass 1 found nothing): evict the first occupied slot whose
   `slot.priority < incoming.priority` -- **STRICT less-than: larger priority value
   wins, equal priority does NOT evict** (`0x550B81 fcomp; 0x550B86 test ah,5; 0x550B89
   jnp evict`).
4. **Deny** if no slot: the sound is dropped.
5. **Admit:** `operator new(0x20)`, duplicate via `SoundBuf_SoundBuf__1(buf,
   ref->sound_buf_)`; store `buffer`, `priority = ref->data_.priority_`,
   `start_time = {0x8379a8, 0x8379ac}`; advance cursor `0x8703b8 = (slot + 1) & 0xf`.
6. **Dispatch:** `SoundBuf_Play(buf, pan, gain)`; the return value is discarded.

- The chosen slot is `(cursor - 1) & 0xf`; `ring_priority` = `slots[slot].priority`.
- `start_time` is written but never read: position in the rotating scan is the only
  tiebreak.
- Retail under load: the ring admits 16 equal-priority arrivals in rotating-cursor
  order and denies the next ones until voices expire. `FAcFaithfulVoiceRing`'s test
  pins that trace; a UE reconstruction must use strict-less-than / larger-wins.
- **Under suppression the ring never denies** while status queries succeed: a
  never-played duplicate reports PLAYING clear, so pass 1 reclaims it at the cursor.
  Caveat: `SoundBuf_GetStatus` (`0x553470`) returns `-1` on a failed COM `GetStatus`,
  and `-1 & 1 == 1`, so a slot whose status query fails (e.g. a lost buffer after a
  device reset) is treated as playing and not reclaimed.

## 3. The dispatch -- `SoundBuf::Play(this, pan, gain)` @ `0x553970`

**`int __thiscall SoundBuf_Play(SoundBuf* this /*ECX*/, int pan, int gain)`**, `ret 8`.
Entry bytes `8b 44 24 04 83 f8 f1 56 57 8b f1 ...`. **`pan` and `gain` are integers**
(reading them as floats gives denormals/NaNs). `0x5539A0` is mid-function (0x30 into
the body); anchor at `0x553970`. The body spans `0x553970`-`0x553A23`.

Exactly one caller (the funnel, after admission), so reaching it is the client's final
"this sound plays, at these values, in this slot" decision: the sole
suppression/publication point.

- Clamp `pan` to `[-15, +15]`; **skip `SetPan` when `pan == 0` or `m_3D != 0`**.
- `IDirectSoundBuffer` slots: `Play` = vtable[12] (`0x30`), `SetCurrentPosition` =
  [13] (`0x34`), `SetVolume` = [15] (`0x3c`), `SetPan` = [16] (`0x40`).
- `SetPan(pan * 100)`, `SetVolume(max(gain, [0x820070]) * 100)` (the floor reads
  `-50`, i.e. -5000), rewind to 0, `Play(0,0,0)`. The COM `Play` call site is
  `0x5539F2` (return address `0x5539F5`).
- `DSERR_BUFFERLOST` (`0x88780096`) -> `SoundBuf_Restore`, retry once (second COM
  `Play` call site `0x553A13`).
- Returns 1/0; the funnel discards it.

Wire mapping: `sound_id = m_gid`; `AC_SOUND_3D` iff `m_3D != 0`; `client_pan = (m_3D
!= 0 || pan == 0) ? 0 : clamp(pan, [-15,15]) * 100` (meaningless when SetPan is
skipped); `client_gain = max(gain, [0x820070]) * 100` -- the exact integers passed to
`SetPan`/`SetVolume`. Publish only when `m_pBuf != NULL` (section 5).

## 4. Struct layouts (PDB struct database, verified)

### `SoundBuf` -- 32 bytes (`0x20`)

| Off | Type | Field | Note |
|---:|---|---|---|
| `0x00` | `CDirSound*` | `m_pCDirSound` | |
| `0x04` | `IDirectSoundBuffer*` | `m_pBuf` | live COM buffer; null-or-not-playing = reclaimable |
| `0x08` | `IDirectSound3DBuffer*` | `m_p3DBuf` | only queried when `m_3D` set |
| `0x0C` | `char*` | `m_filename` | |
| `0x10` | `int` | `m_tagval` | copied by duplicate ctor |
| `0x14` | `unsigned int` | `m_bufsize` | copied by duplicate ctor |
| `0x18` | `int` | `m_3D` | CTRL3D flag (section 5) |
| `0x1C` | `IDClass_tagDataID_32_0` | `m_gid` | **the Wave DID** -- `sound_id` source |

### `SoundPlayingData` (ring slot) -- 16 bytes, array of 16 at `0x870520`

| Off | Type | Field | Note |
|---:|---|---|---|
| `0x00` | `SoundBuf*` | `buffer` | null = empty slot |
| `0x04` | `float` | `priority` | `ring_priority`, from `ref->data_.priority_` |
| `0x08` | `double` | `start_time` | written, never read |

Ring cursor `0x8703b8` (chosen slot + 1); the array spans `0x870520`-`0x87061f`.

### `SoundBufRef` -- 36 bytes (`0x24`)

| Off | Type | Field |
|---:|---|---|
| `0x00` | `IntrusiveHashData<...>` | `__base` (hashKey.id = the DID the ref is indexed under, hashNext) |
| `0x08` | `SoundData` | `data_` |
| `0x18` | `int` | `links_` |
| `0x1C` | `SoundBuf*` | `sound_buf_` |
| `0x20` | `int` | `buffer_num_` |

### `SoundData` -- 16 bytes (`0x10`)

| Off | Type | Field | Note |
|---:|---|---|---|
| `0x00` | `IDClass_tagDataID_32_0` | `sound_id_` | reads 0 on cached refs: correlate against `m_gid` or the ref hash key, never this |
| `0x04` | `float` | `priority_` | -> ring slot `priority` |
| `0x08` | `float` | `probability_` | client `PlayProbability` roll |
| `0x0C` | `float` | `volume_` | caller volume before attenuation |

## 5. `m_gid` identity and CTRL3D

- **`m_gid` at the dispatch is the Wave DID that entered** on every path: direct/interface
  (DID in == `m_gid` out), ambient (the `GetSound`-selected DID), direct-by-DID (the ref
  hash key), typed world, and the server path (`HandleSoundEvent` -> `play_sound` ->
  `PlaySoundA__2` -> `GetSound` selected `0x0A000002` -> dispatch `m_gid` `0x0A000002`).
  Unreal never re-resolves against a `CSoundTable`. (Comparing `m_gid` with
  `ref->sound_buf_->m_gid` is tautological: the copy ctor copies it verbatim.)
- **A failed duplicate carries the sentinel.** `SoundBuf_SoundBuf__1` (`0x5534D0`)
  first sets `m_gid = [0x870734]` (which reads 0, the `AC_SOUND_BACKSTOP` value) and
  returns early with `m_pBuf == NULL` if there is no device or `DuplicateSoundBuffer`
  fails; the funnel dispatches anyway. The dispatch hook must gate on `m_pBuf != NULL`.
- **CTRL3D is negative on the SoundManager path.** `SoundBufRef_SoundBufRef`
  (`0x550D20`) constructs via `SoundBuf_SoundBuf__2` (`0x553920`) with `m_3D = 0`; the
  duplicate ctor copies the source's 0; `m_3D` is never assigned 1 on this path; and
  every observed dispatch had `m_3D == 0`. `SoundBuf_Create` (`0x553550`) can build a
  CTRL3D buffer (flags `0x100b0`, no CTRLPAN) only when `m_3D != 0` and a listener
  exists; its 2D branch uses `0x100e0` (with CTRLPAN). So `SetPan` describes the mix.

## 6. Preference gates and persistence

Registered in `SoundManager_InitPrefs` (`0x551000`) via
`UserPreferences_RegisterPreference`: arg1 is the live variable (`m_pVariable`), arg2
the registry key PString, arg3 the description.

| Gate global (`m_pVariable`) | Registry key PString | Description | Runtime meaning |
|---|---|---|---|
| `0x820074` | `0x8703d8` | "Sound Disabled" | **enable** flag: `!= 0` plays |
| `0x82007c` | `0x8703e0` | "Ambient Sound Disabled" | **enable** flag |
| `0x820084` | `0x8703e8` | "Interface Sound Disabled" | **enable** flag |
| `0x82008c` | `0x8703f4` | "Play Sound Only When Active" | `!= 0` AND `m_bIsActiveApp` (`0x838197`) `== 0` blocks |

- **Polarity trap:** the three "Disabled" globals are enable flags at runtime (`0`
  blocks, `1` allows), yet `Save` writes `1` as `SoundDisabled=True`. Use the runtime
  `!= 0`-means-play convention, never the INI key name. `0x82008c` is the opposite:
  setting it to 1 silences an inactive (hidden) client.
- The hidden client boots with all four at 0 (sound fully gated off).
- Pan-computation gate "Sound Features" `0x8703b4` (`!= 1` enables heading-based pan
  in `0x550D80`). Volumes (not gates): "Sound Volume" `0x820078`, "Ambient Sound
  Volume" `0x820080`, "Interface Sound Volume" `0x820088`.

**Persistence: a live assignment reaches disk.** `UserPreferences::Save` (`0x438230`)
writes `<Documents>/Asheron's Call/UserPreferences.ini` through
`WritePrivateProfileStringA` (hook that, not `WriteFile`: the INI API buffers). Setting
the live `0x820074` 0 -> 1 and calling `Save` flips `[Sound] SoundDisabled` to `True`;
the globals are bound by live pointer (`GlobalRegistry_RegisterVariableInternal`
`0x4369A0`, `GRPTypedVariableObject.m_pVariable`). `Save` callers: graceful teardown
`Client_CleanupPreferences` (`0x411580`), `ConsoleCommand_SavePreferences`
(`0x4386C0`), and the keyboard-UI settings-apply `call 0x438230` at `0x4DDD9D`. A hard
kill runs none of them. **So never hold a changed gate value across frames** (a
mid-session save would persist it).

## 7. Threading

The whole sound path is single-threaded on the client's main thread, which is also the
render/`EndScene` thread: entries, funnel, dispatch, COM `Play`, the main message pump,
and the dynamically resolved `EndScene` are all on one tid. No entry nests inside
another (depth 1). Frida-driven `NativeFunction` calls run on the injector's thread,
so thread identity must be measured on natural traffic.

## 8. Bridge mechanisms

- **Gate neutralization = per-call flip.** Each entry hook, across the synchronous
  original call only, sets `0x820074`/`0x82007c`/`0x820084` = 1 AND `0x838197` = 1, then
  restores the observed bytes (depth-gated, render-thread only, byte writes; `0x838197`
  is unaligned). `0x838197 = 1` satisfies only-when-active at the entry and the funnel,
  so a saved `0x82008c = 1` cannot drop a play, and `0x838197` is not persisted. The
  flip is persistence-safe because the window is closed: the client is single-threaded
  and the window (set -> original -> restore) never pumps messages or reaches a `Save`
  caller.
- **Dispatch capture** (`SoundBuf::Play` hook): join the innermost per-thread (TLS)
  capture context pushed by the entry hooks, read the fields in section 3, and append
  to a local ring the render tick drains into shared `AcSoundEvents`.
- **Suppression:** under REPLAY the dispatch early-returns, so zero calls reach
  DirectSound while the decision stream stays a superset (the ring never denies).
  Drain = stop every occupied ring slot with the client's `SoundBuf::Stop` (`0x553450`,
  confirmed by `GetStatus`) on the render thread. A watchdog off the EndScene path
  publishes `FAULT/drain_stall` if the render thread stalls, keeps suppression, and
  withholds readiness until the tick resumes (`re/tools/frida/audio_p0_stall.js`,
  `audio_p0_stall_runner.py`, which refuses to install unless EndScene still jumps into
  `acbridge.dll`).
- **Egress sentinel = vtable swap.** All SoundManager buffers share one
  `IDirectSoundBuffer` vtable and one `Play` implementation in `DSOUND.dll` (module
  offset `0x33990` in the observed build). DSOUND is a system DLL: **resolve the target
  from a live buffer's vtable[12]; never hardcode it.** The bridge overwrites vtable
  slot 12 with its detour (one aligned pointer store each way, render thread is the
  sole writer) and classifies each call by return address: authorized iff it equals
  `acclient+0x1539f5`; anything else, or a second vtable, sets a sticky latch. The
  primary buffer is a distinct DSOUND topology unused by SoundBuf dispatch; every
  `QueryInterface(IDirectSoundBuffer8)` returns `E_NOINTERFACE`; there is no `PlayEx`
  and no separate playback import. The sentinel costs ~75 ns per call.
- **Rule: keep the per-frame EndScene path free of blocking I/O** (no
  `OutputDebugString`, no file writes). The egress tick runs inside `HookedEndScene`
  through the eject drain window, and a per-tick `OutputDebugString` stalled it so
  `g_presentInFlight` never drained and every eject was refused.
- Install ordering: early `HookedEndScene` ticks run before the sound hooks install;
  distinguish that window from a real install failure before latching a fault.

## 9. Open items

| Item | Status |
|---|---|
| Egress sentinel coverage | Complete for the supported client topology above; a future provider or second vtable fails closed through the sticky latch rather than being proven. |
| `AC_BRIDGE_MAX_SOUND_EVENTS` (256) | Widest driven load peaked at <=3 events per 10 ms drain with zero drops; consumer age max 21 frames against a 120-frame bound. A deliberately pathological hidden-UI flood was not automatable; the protocol version-bump escape hatch stands. |
| Device-reset self-heal | Not forced live: the static basis is the `SoundBuf::Restore` retry, and the `GetStatus == -1` reclaim edge (section 2) is unmeasured. |
| Gate combinations | Per-entry gate logic is read from the prologues; only a subset was toggled live. |
| Faithful waveform pipeline | Fails the frozen gate (resampler path and pan-law differences), so direct emission is used (ADR 0025). |
