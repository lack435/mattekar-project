# Client function & global addresses (2015-06-12 build)

Function/global addresses for `acclient.exe` (image base `0x400000`, no ASLR) that the
bridge calls or hooks, with the traps found using them. Candidate addresses come from
[Chorizite](https://github.com/Chorizite/Chorizite) (build-matched: `obj_maint`
`0x00844D64`, `player_object` `0x00844D68`, and the `CPhysicsObj::DoMotion` prologue
all agree with independently derived values); read [`re/chorizite/README.md`](../chorizite/README.md)
for which Chorizite address is operative. Addresses here are VAs unless marked RVA.

> **Process rule:** before hooking OR calling any address, read its first bytes and
> confirm a sane prologue (e.g. `mov esi,ecx` / `mov ecx,[esi+off]`), and refuse to
> hook when they do not match. Hooking a hot function at a wrong address corrupts the
> Frida/MinHook trampoline and **crashes the client**.

## Movement and heading

| Function | Addr | Signature |
|---|---|---|
| `CPhysicsObj::DoMotion` | `0x00510AF0` | `uint(this, uint motion, MovementParameters*, int send_event)`; prologue `83 EC 64 56 8B F1 8B 8E C4 00 00 00` (loads `movement_manager`@196). Not the keyboard path. |
| `CPhysicsObj::DoInterpretedMotion` | `0x0050F540` | `uint(this, uint motion, MovementParameters*)` |
| `CPhysicsObj::StopMotion` | `0x00510BA0` | `uint(this, uint motion, MovementParameters*, int send_event)` |
| `CPhysicsObj::MoveToObject` | `0x00513360` | `void(this, uint object_id, MovementParameters*)` |
| `ACCmdInterp::HandleNewForwardMovement` | `0x0058C020` | `__thiscall(this)` -- input -> forward movement handler |
| **`ACCmdInterp::SetMotion`** | `0x0058C140` | `void __thiscall(this, uint motion, bool fOn)` -- the movement entry the bridge uses ([later-actions.md](later-actions.md)) |
| `ACCmdInterp::SendDoMovementEvent` | `0x0058C060` | builds/sends the movement event |
| `ACCmdInterp::OnAction` | `0x0058C1A0` | `__thiscall` (virtual dispatch) |
| `CInputManager::StartAction` | `0x00430EC0` | input-action layer |
| `CInputManager::ActivateActionKey` | `0x004327F0` | keymap-independent action trigger |
| `CInputManager::FireActionEvent` | `0x004328C0` | dispatch an action to listeners |
| **`CPhysicsObj::set_heading`** | `0x00514C60` | `void(this, float degrees, int send_event)` -- sets and networks the heading (mouse-look character spin). AC heading deg = `-2*atan2(qz,qw)`. |
| `CPhysicsObj::get_heading` | `0x00512010` | `float(this)` -- current heading degrees |
| `CameraManager::SetTargetDirection` | `0x004564C0` | `void(this, Vector3* dir)` -- drives the AC camera (dir is player-heading-relative); not used (UE owns the camera). Instance: `SmartBox.camera_manager`@+160. |
| `CameraManager::MouseLookHandler` | `0x00456260` | `void(this, long dx, long dy)` -- AC native mouselook (camera only; does not turn the character) |
| `ClientCombatSystem::GetCombatSystem` | `0x0056B210` | `__cdecl void*()` -- combat-system singleton (jump goes through it) |
| `ClientCombatSystem::CommenceJump` | `0x0056BCD0` | `__thiscall(this)` -- arms the autonomous jump + starts the charge (press) |
| `ClientCombatSystem::DoJump` | `0x0056BE50` | `__thiscall(this, int autonomous)` -- executes the charged jump; use `autonomous=1` (the non-autonomous GameAction `0xF7C9` is unhandled by the emulator) |
| **`LScape::SetDayLight`** | `0x00505F30` | `__thiscall(this, float level, uint amb_argb, Vector3* sun_dir, uint sun_argb)` -- the day-group lighting apply (what `LScape::UseTime` `0x005062E0` calls on day-group boundaries). Relights every loaded landblock (expensive; never per-frame). Instance `SmartBox+176` (`lscape`). Restore by zeroing the day-group next-update doubles at `0x00842798`/`0x008427A0`. Semantics and the interpolation-mode gotcha: [globals.md](globals.md) "World lighting globals". Used by `bridge/src/lighting_apply.cpp`. |

**Do not hook or call the `0x524000-0x52A000` cluster** (`MovementManager::PerformMovement
0x5240D0`, `CMotionInterp::DoMotion 0x528D20`, `CMotionInterp::PerformMovement
0x528E80`, `MoveToManager::PerformMovement 0x52A900`, `MovementParameters::ctor
0x524380`, and the `InqInterpretedMotionState` getters): Chorizite mis-resolved them
(cast address == comment address) and they are mid-instruction in this build; hooking
one crashed the client. Relocate by PDB name + matching prologue before any use.

`MovementParameters` (~0x2C bytes, Chorizite `Movement.cs`): `PackObj` vptr, `uint
bitfield` (can_walk/can_run/can_sidestep/...), `float distance_to_object,
min_distance, desired_heading, speed, fail_distance, walk_run_threshhold`, `uint
context_id`, `HoldKey hold_key_to_apply`, `uint action_stamp`. `SetMotion` needs none
of it (the interpreter owns them).

MotionCommand values (Chorizite `_AcClient.cs`): `Ready=0x41000003`,
`WalkForward=0x45000005`, `WalkBackwards=0x45000006`, `RunForward=0x44000007`,
`TurnLeft=0x6500000E`, `TurnRight=0x6500000D`, `StrafeLeft=0x65000010`,
`StrafeRight=0x6500000F`.

`SetMotion(instance, WalkForward, true)` moves the player with no keyboard and no
foreground; `false` stops. Call it on the main thread (EndScene pump). Find the
`ACCmdInterp` instance by scanning rw memory for its vtable `0x007E4BD0` (holds
`OnAction 0x58C1A0` + vecDelDtor `0x58CAB0`) and validating `+8 == *player_object`;
exactly one instance exists per login. Synthetic keypresses do not work: AC's
foreground-cooperative DirectInput never acquires under programmatic
`SetForegroundWindow`.

## SmartBox -- the client hub (camera read source)

`SmartBox` holds the camera, FOV, player, object-maint, and command interpreter.
**Global pointer at RVA `0x43DA58`** (VA `0x83DA58`; `*(base+0x43DA58)` is the
`SmartBox*`).

| Field | Offset | Notes |
|---|---|---|
| `viewer` (Position) | **+8** | THE camera pose. cell `+12`, quat(w,x,y,z) **+16**, origin(x,y,z) **+68** -- landblock-relative, same frame as objects |
| `camera_manager` (CameraManager*) | **+160** | |
| `m_pObjMaint` (CObjectMaint*) | +172 | == `*(base+0x444D64)` (validation anchor) |
| `lscape` (LScape*) | +176 (`0xB0`) | |
| `cmdinterp` (CommandInterpreter*) | +184 | |
| `m_fGameFOV` (float) | **+192** | HORIZONTAL fov in radians (1.5708 = 90 deg -> ~73.7 deg vertical at 4:3) |
| `player` (CPhysicsObj*) | +248 | == `*(base+0x444D68)` (validation anchor) |

**Read the camera from `SmartBox.viewer`**, not the D3D9 VIEW matrix: it is
authoritative regardless of render pass (no multi-pass gating or tooltip-preview
rejection; [camera.md](camera.md)). Validate `+172 == *obj_maint` and `+248 ==
*player_object` first (`bridge/src/object_walk_environment.cpp` `GatherCamera`).

### Hidden-client landscape radius

`Render.LandscapeDrawDistance` is the landscape residency/generation radius, not just
a far plane. The live preference is `uint32 @ 0x0081FFB4` (RVA `0x41FFB4`); the six UI
choices map to `{3, 5, 8, 11, 15, 25}`. `LScape::SetMidRadius` turns radius `r` into
a `(2r+1)^2` landblock array (Extreme = 51x51), and `LScape::PreFetchCells` walks it
through `DBObj::PreFetch/Get` and `CLandBlock::PreFetchCells` on the main thread.

| Item | Addr / offset | Notes |
|---|---|---|
| `SmartBox::set_mid_radius` | VA `0x004531C0`, RVA `0x531C0` | `int __thiscall(SmartBox*, int)`; begins `53 56 8B F1 8B 8E A4 00 00 00` |
| `SmartBox::cell_manager` | `SmartBox+0xA4` | `blocking_for_cells` byte at `+0x18` |
| `SmartBox::lscape` | `SmartBox+0xB0` | `LScape*` |
| `SmartBox::viewer.objcell_id` | `SmartBox+0xC` | viewer `Position` at `+0x8`; cell id at `+0x4` within it |
| `LScape::mid_radius` / `mid_width` / `land_blocks` | `+0x0` / `+0x4` / `+0x8` | settled Original View requires the restored shape and a non-blocking CellManager, plus non-null blocks outdoors. A dungeon never allocates land blocks (radius 3, width 7, blocks null), so an EnvCell viewer (cell index >= `0x100`) settles on shape alone |

The bridge hooks `set_mid_radius` (`bridge/src/client_performance.cpp`) rather than
overwriting the preference: hidden Mattekar mode clamps the argument to 3 (including
region changes); Original View and unload call the original with the untouched
preference. This stays safe when `UserPreferences::Save` runs mid-session.

### Retail landscape texture detail

Terrain LOD regeneration stalls are dominated by synchronous
`TexMerge::MakeNewSurface` (VA `0x00505410`), not cell prefetch.
`Render.LandscapeTextureDetail` is `uint32 @ 0x0081FFA8` (Very High=0 .. Very Low=4).
The effective TexMerge quality is `uint32 @ 0x00846774`: preference 0 -> 0, otherwise
preference minus 1 (Very Low -> 3).

`Render::FlushGraphicsResources` (VA `0x0054E260`, RVA `0x14E260`) is `bool
__cdecl()`, prologue `A1 4C 73 86 00 85 C0 74 53 56 33 F6`: it clears bound stage
textures, purges and restores graphics resources, and runs the renderer refresh
callbacks (the `Render::UpdateFromPreferences` lifecycle). **Do not call it on a view
change** (a full purge costs 1-2 s), and do not change a texture-creation call's
dimensions alone (cached surfaces and terrain UV construction would disagree).

The bridge lowers only the effective quality for new textures while in-world outside
Original View; existing sharper textures stay cached. Original View restores the
setting immediately and upgrades low-resolution terrain textures in 2 ms slices (at
most four surfaces per tick) from the guarded between-frame `DoFrameSleep` thread.
That walk keeps only an index and cache identity between ticks (restarting when the
array/region/quality changes; never retaining surface pointers across movement) and
replaces a surface with `TexMerge::MakeNewSurface` (`__thiscall`, merger + surface
code + LOD divisor), then `CSurface::UseTextureMap` (VA `0x00537090`, `__thiscall`,
surface + texture + handler 3); only a complete replacement is installed.
`CSurface::releaseCustomSurface` (VA `0x00536C10`, `__cdecl`, surface) releases the
temporary. All three are signature-checked.

Layout: `CRegion* @ 0x0084247C`, region `+0x5C` -> terrain description, description
`+0x00` -> LandSurf, LandSurf `+0x04` -> TexMerge, `+0x0C` capacity, `+0x10` surface
pointer array. TexMerge `+0x00` is base texture size. A custom CSurface has null
maintainer at `+0x20`, terrain code at `+0x28` (top nibble is the LOD divisor),
handler 3 at `+0x5C`, and ImgTex at `+0x6C`; ImgTex `+0x64` -> RenderSurface, width/
height at `+0xA0/+0xA4`. Quality shifts at `0x007C712C` are `{0,1,2,4}`; minimum
extent is `uint32 @ 0x0081F928` (8).

World exit restores the generation preference without walking a departing world.
Bridge unload restores the derived quality and the landscape radius on the same
thread, runs at most one 8 ms upgrade slice, then acknowledges; pending re-sharpening
is abandoned (gating the ack on the full walk refuses every hot-swap on a populated
landscape). Neither the saved preference nor terrain geometry/collision changes.

## Background-FPS throttle -- `Device::DoFrameSleep`

The retail client frame-limits its whole loop to ~10 fps when its window is not the
active app. The gate is purely `Device::m_bIsActiveApp` (no
`GetForegroundWindow`/`IsIconic` poll).

| Item | Addr (VA) | Notes |
|---|---|---|
| `Device::m_bIsActiveApp` | `0x00838197` (RVA `0x438197`) | `bool`; read in ~18 sites (input acquire `0x430e09`, render/sound `0x550-0x551xxx`) |
| `Device::DoFrameSleep` | `0x004392b0` (RVA `0x392b0`) | no-arg per-frame limiter at the tail of `Client::UseTime`; prologue `A0 97 81 83 00 56 33 F6` |
| **the gate (patch site)** | `0x004392c1` (RVA `0x392c1`) | `75 14` = `jne 0x4392d7` -- "if active, skip cap" |
| `Device::Activate` | `0x004392f0` | sets `m_bIsActiveApp=1` + input-manager (`*0x837ff4`) reacquire (vtbl+0x74, arg 1) |
| `last_frame_time` | `0x00838314` | `timeGetTime` stamp (99 ms = `0x63` cap) |
| `Client::UseTime` | `0x00411fa0` | ends `call DoFrameSleep` @ `0x412015` |

Anchors: `"Turbine Device Class"` @ `0x799f80` -> `Device::InitWindow`/`WndProc`;
`Sleep` IAT `0x7930ac`; `DefWindowProcA` IAT `0x793458` @ `0x439b51`.

`DoFrameSleep`: `mov al,[0x838197]; xor esi,esi; test al,al; jne +0x14` -> if
inactive, `Sleep(99 - (now - last_frame))`; if active, `Sleep(0)`.
`bridge/src/fps_unthrottle.cpp` defeats it with a reversible 1-byte patch (`75` ->
`eb` at `0x4392c1`), so the uncapped branch always runs (backgrounded: ~9/s -> ~980/s
EndScene). Patch the cap, not `m_bIsActiveApp`, which the client legitimately uses to
drop foreground-only DirectInput. `present_hook.cpp` also MinHooks `DoFrameSleep` for a
per-frame main-thread callback that is not on the EndScene stack.

## Frame-loop anatomy

The client is single-threaded: `Client::UseTime` (`0x411FA0`) runs simulation, the
render pass, Present, and `DoFrameSleep` on one thread, once per iteration
(`re/tools/frida/frame_cadence_probe.js`).

| Item | Addr (VA) | Behavior |
|---|---|---|
| `gmClient::UseTime` | `0x004017C0` (RVA `0x17C0`) | 1:1 with `Client::UseTime`, spans its body |
| `CInputManager::UseTime` | `0x00431D60` (RVA `0x31D60`) | 1:1, <0.01 ms per call |
| `SceneTool::StartFrame` | `0x0043E6A0` (RVA `0x3E6A0`) | render-pass START, once per iteration |
| `SceneTool::EndFrame` | `0x0043FCD0` (RVA `0x3FCD0`) | render-pass END; brackets EndScene and Present |
| `RenderDeviceD3D::EndScene` | `0x005A0E10` (RVA `0x1A0E10`) | thiscall on `[0x870340]`; called from `EndFrame` via vtbl `+0x24` |
| `RenderDeviceD3D::Flip` | RVA `0x1A0F60` | via vtbl `+0x28`; loops on `D3DERR_WASSTILLDRAWING` with `D3DPRESENT_DONOTWAIT` |
| `IDirect3DSwapChain9::Present` | d3d9 (not stable; read live) | the ONLY present AC calls: device vtbl[14] `GetSwapChain(0)` -> swapchain vtbl[3] |
| `IDirect3DDevice9::Present` | d3d9 vtbl[17] | never called |

The render pass is 75-85 % of the loop and is what inflates under co-resident GPU
load; simulation + input is about 1 ms per iteration. On WDDM (Windows 11, NVIDIA)
the D3D9 runtime does not call `D3DKMTRender`/`D3DKMTPresent`; per frame it issues
`NtGdiDdDDISubmitCommandToHwQueue`, `Escape`, `SetQueuedLimit`, and
`WaitForSynchronizationObjectFromCpu` (hook the whole `NtGdiDdDDI*` set rather than
guessing a name).

### The EndScene stall

Under heavy co-resident GPU load (the UE mirror rendering while the camera turns) the
client drops to ~2 iterations/s: one `RenderDeviceD3D::EndScene` call blocks ~570 ms
in a single `NtWaitForSingleObject` on an NVIDIA user-mode-driver semaphore
(`nvd3dum < d3d9 < acbridge overlay EndScene wrapper < RenderDeviceD3D::EndScene <
SceneTool::EndFrame < Client::UseTime`). All in-d3d9 device methods together take ~10
ms; resource Locks, TexMerge, and file I/O never stall. Because the client is
single-threaded, simulation, prediction, and networking stop for the wait.

- **It is foreground GPU-scheduler starvation of the client's own submission, and
  `D3DKMTSetProcessSchedulingPriorityClass(GetCurrentProcess(), REALTIME=5)` removes
  it** (~450 ms -> ~2 ms per EndScene, no privilege needed). HIGH (4) does nothing;
  neither do CPU priority, disabling shadows, or DLSS. Shipped in
  `bridge/src/gpu_priority.cpp`. Measure with the mirror in the foreground.
- Stubbing the swapchain `Present` changes nothing (not the present queue).
- **Any d3d9 `EndScene` call waits, even with no scene begun** (it returns
  `D3DERR_INVALIDCALL` after the wait), so `SIM_ONLY` must not call EndScene at all.
- **Probe gotcha:** timing the MinHook'd `d3d9!EndScene` with `Interceptor.attach`
  reads ~1 ms while the real wait is beneath it: Frida on top of a MinHook prologue
  does not bracket the call. Time the pristine caller (`RenderDeviceD3D::EndScene`).
  A generic "every device vtable slot in d3d9.dll" pass silently skips slot 42, which
  points into `acbridge.dll` while the bridge is loaded.

### ADR 0044 P0 gate: skipping the render span

`Client::UseTime` calls these back to back (callee `ret` and caller pushes agree):

| Function | VA | Prototype | Caller side (`Client::UseTime`) |
|---|---|---|---|
| `SceneTool::StartFrame` | `0x0043E6A0` (a jump thunk `jmp 0x43dc70`) | `void __cdecl ()` | `call` with no pushes |
| `SmartBox::Draw` | `0x00455610` | `void __thiscall (SmartBox*)` | `mov ecx,[esi+0x120]; call` |
| `SceneTool::EndFrame` | `0x0043FCD0` | `void __cdecl (int)` | `push 1; call; add esp,4` |

`EndFrame`'s whole body -- UI pass (`RenderUI::RenderObjects` `0x4488A0`, gated by the
flag arg and `[0x818c0c]`), debug HUD, `EndScene`, `Flip` -- sits behind `[device+0xac]`,
the in-scene flag `StartFrame`'s BeginScene sets (`RenderDeviceD3D::EndScene` checks
it too). Skipping `StartFrame` alone therefore suppresses the UI pass, EndScene, and
Flip.

`[0x818c0c]` is the byte `SceneTool.RenderUIObjects` (1 in a running client): `EndFrame` tests it
at `0x43FD3E` (`A0 0C 8C 81 00`, `mov al,[0x818c0c]`; then `test al,al; jz`) before
`RenderUI::RenderObjects` and `KeyStone_Update`. Live-verified 2026-10-31 by Frida: writing 0
drops every retail panel (vitals, radar, chat, toolbar, the window border) from the next frame
while the world still draws; writing 1 brings them back. The bridge clears it for Original View
captures under the cinematic clean feed (v155, `legacy_frame_capture.cpp`, after checking those
five bytes) and restores the client's value.

`bridge/src/render_bypass.cpp` MinHooks `SceneTool::StartFrame` (RVA `0x3E6A0`,
prologue `E9 CB F5 FF FF 90 90 90`, the thunk itself) and `SmartBox::Draw` (RVA
`0x55610`, prologue `8B 81 D8 00 00 00 85 C0 75 05 E9`), prologue-checked and installed
all-or-none; `EndFrame` is not detoured. With the span skipped: simulation and
client-predicted movement continue, teleport and logoff complete, and the loop runs
~900/s. `SmartBox.creature_mode` is owned by the skipped UI pass, so the ADR 0012
client-exited edge is synthesized in `loadcomplete_hook.cpp` from the exit-warp peak
(`m_fViewDistFOV` rises then falls).

Tooling gotchas: the ac-bridge MCP server serializes tool calls behind a running
`run_frida_probe` (a parallel `send_command`/`enter_world` lands only when the probe
unloads), so drive mid-probe actions from inside the script (`ApplyChatCommand`:
`GetCommunication` `0x16F230`, `PStringWide` ctor `0x2730`, `OnChatCommand` `0x1821A0`,
dtor `0x11B0`). The probe unload can time out while the client tears down or renders
under load; the JSONL output still has the data.

### Decal under SIM_ONLY

Decal draws only inside the device's EndScene vtable slot (the bridge's overlay
capture reads it back with `GetRenderTargetData`, a GPU sync), so `SIM_ONLY` cannot
carry Decal. The shipped Decal mode is `WORLD_SKIP` (skip only `SmartBox::Draw`, keep
the client's own EndScene; ADR 0044 "Render modes"). Measured 2026-09-17, before #2856,
when it drew every iteration: ~106-120 iterations/s under a saturated GPU with the overlay
intact (full `RENDER` drops to 2-3). Since #2856 the loop is still paced to ~250
iterations/s, but only one iteration every 30 ms (~30 a second) draws the near-empty
frame; the rest skip `StartFrame` as `SIM_ONLY` does. Of those draws, the overlay is read
back on every one only while Decal's UI is changing or getting input, and ~4 times a
second otherwise (ADR 0008 "Capture rate").
Rejected designs:

- **Overlay pass on the client's device from another thread:** under GPU contention
  the sim thread stalls for every driver wait and the client deadlocked (the device is
  not `D3DCREATE_MULTITHREADED`). Do not.
- **A second bridge-owned D3D9 device:** Decal re-hooks the new device's
  `BeginScene`/`EndScene` but never recreates its resources there; its final
  `StretchRect` blits a client-device surface to the second device and fails
  `D3DERR_INVALIDCALL`. Do not.
- Frida `Interceptor.replace` of `SmartBox::Draw` with Decal loaded hangs the client
  under a saturated GPU; the same cut as a MinHook detour does not. Test `WORLD_SKIP`
  through the bridge, not a Frida replace.

**Draw-owned simulation inputs:** skipping `SmartBox::Draw` also stops
`SmartBox::RenderNormalMode` (`0x453B40`) copying the viewer into `Render::viewer_pos`
(`0x81FF10`) and the per-object viewer-distance / landcell-visibility refresh the
particle emission gate reads ([particles.md](particles.md), "Draw-owned inputs to the
emission gate").

**Draw-owned camera update:** `SmartBox::update_viewer` (VA `0x453D80`, RVA `0x53D80`;
`void __thiscall(SmartBox*)`, bare `ret`; prologue `81 EC 74 01 00 00 56 8B F1 8B 8E F8
00 00 00 57`; early-returns if the player at `SmartBox+0xF8` is null) resolves
`SmartBox.viewer` from the `CameraManager` smoothing and is called only from inside
`SmartBox::Draw`. With the draw skipped, `SmartBox.viewer` freezes (and re-converges
with a visible lerp when rendering resumes), so `bridge/src/sim_view_substitute.cpp`
calls it each tick (ADR 0044 "Draw-owned state the substitute supplies").

Probe gotchas: `Interceptor.attach` on the hot d3d9 device entry points while the
client renders makes the unload time out (append every message to a JSONL file); a
client in `SIM_ONLY` never calls EndScene, so a probe that arms from the first
EndScene needs a timeout fallback; after a deadlock the MCP server quarantines the
Frida session until a client relaunch (`restart_client` reports
`frida_quarantine_cleared`).

## Object selection, use, and appraisal

See [object-selection-use.md](object-selection-use.md) (`ItemHolder::UseObject`
`0x1898B0`, `ACCWeenieObject::SetSelectedObject` `0x18D110`, both cdecl statics).

### Appraise without selecting

| Function | Addr | Signature |
|---|---|---|
| `CM_Item::Event_Appraise` | `0x006A94A0` | `bool __cdecl(uint iid)` -- packs GameAction `0xC8` (IdentifyObject); bare `ret`, the caller cleans one argument |
| `CM_Item::Event_QueryItemMana` | `0x006A9570` | `bool __cdecl(uint iid)` -- GameAction `0x0263`; the `0x0264` answer carries only a mana fraction, and on ACE the query becomes the player's `ManaQueryTarget`. Not called by the bridge. |

`ClientUISystem::ExamineObject` (`0x005657B0`) -> `CM_Examine::SendNotice_ExamineObject`
-> `gmExaminationUI::RecvNotice_ExamineObject` (`0x004ABB30`) raises the UI busy count,
records the panel's awaited appraisal, and calls `Event_Appraise`. Calling
`Event_Appraise` directly does none of that: the selection global `0x00871E54` and busy
count are untouched, and the answer still reaches `CM_Examine::SendNotice_SetAppraiseInfo`
(`0x006B05B0`, the bridge's capture) while `gmExaminationUI::SetAppraiseInfo` ignores an
iid it is not awaiting. `bridge/src/background_appraisal.cpp` uses it. On ACE any
appraisal sets the player's `CurrentAppraisalTarget` (used by admin commands after the
health and mana query targets), so the bridge defers background appraisals for 60 s
after a mailbox appraise or `@` command. Probe: `re/tools/frida/appraise_direct_probe.js`.

## Combat -- ClientCombatSystem

All `__thiscall` on the `GetCombatSystem` (`0x0056B210`) singleton:

| Function | Addr | Signature |
|---|---|---|
| `GetDefaultCombatMode` | `0x0056C050` | `COMBAT_MODE(this, bool quiet)` -- the mode for the equipped weapon (fists/melee -> MELEE, bow/crossbow -> MISSILE, caster -> MAGIC/NONCOMBAT); `quiet=1` suppresses the caster chat message |
| `SetCombatMode` | `0x0056CB80` | `void(this, COMBAT_MODE, int send)` (the bridge passes 1) -- sends ChangeCombatMode; the stance settle is async (server ack + animation) |
| `SetRequestedAttackHeight` | `0x0056D640` | `void(this, ATTACK_HEIGHT)` -- sets height + calls `StartAttackRequest` |
| `StartAttackRequest` | `0x0056CD90` | `void(this)` -- arms the request + starts the power build |
| `EndAttackRequest` | `0x0056CE30` | `void(this, ATTACK_HEIGHT, float power)` -- release; `-1.0f` = `max(live charge, desired slider)` ([combat-bar.md](combat-bar.md)) |
| `GetAttackTarget` | `0x0056B630` | `uint(this)` -- reads the selected-object global `0x00871E54` |
| `ObjectIsAttackable` | `0x0056B340` | `bool(this, uint iid)` -- non-creatures are refused |
| `ToggleCombatMode` | `0x0056D610` | `void(this)` -- draw/sheathe |
| `GetPowerBarLevel` | `0x0056BB20` | `float(this)` -- current charge 0..1 |
| `combatMode` field | `this+0x1C` | `int` COMBAT_MODE |

`COMBAT_MODE`: `NONCOMBAT=1, MELEE=2, MISSILE=4, MAGIC=8`. `ATTACK_HEIGHT`: `HIGH=1,
MEDIUM=2, LOW=3` (0 = UNDEF, treated as MEDIUM).

- The attack gesture (press `SetRequestedAttackHeight`, release `EndAttackRequest(h,
  -1.0f)`) is valid only in an already-settled MELEE/MISSILE mode; arming during the
  stance transition silently no-ops. Stance changes go through their own channel
  (`SetCombatMode` / `ToggleCombatMode`), never the attack gesture. The target comes
  from the selection and must pass `ObjectIsAttackable`.
- Melee and missile shots both go through `ExecuteAttack` (`0x16C8C0` RVA) to their
  send leaves ([missile-wire.md](missile-wire.md)). Magic is a separate path
  ([magic-cast.md](magic-cast.md)).
- **Call `SetCombatMode` natively on the render tick, not through a Frida
  `NativeFunction`:** its path raises a benign first-chance exception the client
  handles internally, but Frida's exceptor treats it as fatal.

## Singletons / globals

| Global | Addr | Type |
|---|---|---|
| `obj_maint` | `0x00844D64` | `CObjectMaint**` |
| `player_object` | `0x00844D68` | `CPhysicsObj**` (local player -- simpler than walking CPlayerSystem) |
| `SmartBox` | `0x0083DA58` | `SmartBox**` |
| `Device::m_bIsActiveApp` | `0x00838197` | `bool` (gates DoFrameSleep) |

## Session logoff -- CPlayerSystem

Shift+Esc returns the character to character select (the UDP session stays up) by
asking for the client's own deferred logoff, the routine the 20-minute idle timer
calls; `CPlayerSystem::UseTime` runs the teardown on a later tick.

| Function / global | Addr | Signature |
|---|---|---|
| `CPlayerSystem::LogOffCharacter` | `0x005642C0` | `void __thiscall(this, bool immediate)` -- `immediate=0` prints `"Logging off...\n"` and sets `loggingOff`; `immediate=1` jumps to `ExecuteLogOff` (`0x0055E4A0`) and is not the retail gesture |
| `CPlayerSystem::UseTime` | `0x00563EB0` | `void(this)` -- sees `loggingOff` and runs the finalize (`0x00563B70`) |
| `loggingOff` field | `this+0x220` | `bool`; already set means a logoff is pending |
| `CPlayerSystem` | `0x0087119C` | `CPlayerSystem**` (accessor `0x0055E1D0` is `mov eax,[0x87119c]; ret`) |

**`0x005642C0` ends in `ret 4`:** a no-arg call unbalances the stack. Copy the idle
timer's call site at `0x00566049`: `push 0` / `ecx = [0x87119c]` / `call 0x5642c0`
([globals.md](globals.md) "Input-idle auto-logout").

## Load-complete handshake (ADR 0012)

The client's "finished loading, release the load lock" acknowledgement is the ordered
game action **`0xA1` (LoginComplete)**, used for both login and every teleport
(`bridge/src/loadcomplete_hook.cpp`; probes `ac_loadcomplete.py`,
`ac_loadcomplete_suppress.py`).

| Function | Addr (RVA) | Signature | Notes |
|---|---|---|---|
| `CM_Character::Event_LoginCompleteNotification` | `0x2A22A0` | `__cdecl bool()` | THE ack leaf: packs `0xA1` and calls `Proto_UI_SendToWeenie`. Hook this. |
| `CPlayerSystem::SendLoginCompleteNotification` | `0x163C30` | `__thiscall void()` | Calls the leaf (once the player's contained objects exist) for login and per-teleport. Callers: `AttemptSendLoginCompleteNotification` (`0x163CC0`; itself called by `RecvNotice_ServerSaysMoveItem` `0x164000` and `InitializePlayer` `0x164310`) and `gmSmartBoxUI::UseTime` at `0x0D80BD` (end of the portal exit, state 6) and `0x0D8102` (state 0, when `SmartBox::teleport_occured` reports one). Also does local UI setup, so hook the leaf, not this. |
| `CM_Character::Event_TeleToLifestone` | `0x2A29B0` | `__cdecl bool()` | Recall to the bound lifestone (opcode `0x63`); ~16-23 s windup |
| `CM_Character::Event_TeleToMarketplace` | `0x2A2A40` | `__cdecl bool()` | Recall to the Marketplace dungeon (opcode `0x28D`), a cross-landblock indoor load |
| `SmartBox::teleport_in_progress` | `0x051C60` | `__thiscall bool(SmartBox*)` | `player && !position_update_complete`; prologue `8b 81 f8 00 00 00 85 c0` |
| `SmartBox::HandleReceivedPosition` | `0x054070` | `__thiscall(obj, Position*, ?, ?, ?, pos_ts, teleport_ts, force_ts)`, `ret 0x20` | Drops a position whose `pos_ts` is not newer, or whose `teleport_ts` is older than the player's (`CPhysicsObj +0x16C`); a newer `teleport_ts` for the player calls `TeleportPlayer` |
| `SmartBox::TeleportPlayer` | `0x0539B0` | `__thiscall void(Position*)` | `CPhysicsObj::SetPositionSimple(pos, 1)`, then `PlayerPositionUpdated(1)`. The placement can be REFUSED: the player keeps its old position and nothing reports it (#2611). Live-verified 2026-10-28 (Frida): the first teleport into another building's interior of the player's own landblock fails `CheckPositionInternal` (`0x112960`; `find_valid_position` returns 0), so `SetPositionSimple` (`0x116DB0`) returns 2, NO_VALID_POSITION; the identical teleport sent again places (#3641) |
| `gmSmartBoxUI::UseTime` | `0x0D7A90` | `__thiscall` | The client's portal-space state machine (state at `+0x638`, 0 idle .. 6 exit done); see below |
| `CPlayerSystem::SetTeleportInProgress` | `0x15E2A0` | `__thiscall void(bool)` | `teleportInProgress` at `CPlayerSystem +0x238`; raising/lowering it also increments/decrements the UI busy count |

SmartBox teleport fields: `+0xDC` position_update_complete, `+0xE0` waiting_for_teleport,
`+0xE4` has_been_teleported. `HandlePlayerTeleport` (`0xF751`) clears `+0xDC`/`+0xE4` and arms
`+0xE0`; a teleport position (`PlayerPositionUpdated(1)`) clears `+0xE0`; `SmartBox::UseTime`
(`0x0554B0`) then sets `+0xDC` and `+0xE4`.

`gmSmartBoxUI::UseTime` mirrors `teleport_in_progress` into `teleportInProgress` and runs the
portal visuals: state 3 waits for `teleport_in_progress` to fall, 4-5 play the exit, and 6 sends
`SendLoginCompleteNotification` and clears `teleportInProgress`. While the state is 2-5 it shows
the wide literal **"In Portal Space - Please Wait..."** (VA `0x7BE818`) through
`ECM_UI::SendNotice_DisplayStringInfo(0x1A)` on a random 0.6-1.8 s timer, so the bridge's
semantic UI ring records it several times per ordinary teleport. It is an announcement, not a
refusal. The only other reader of `teleportInProgress` is combat mode ("You can't enter combat
mode while in portal space").

The states' timers (static, from the 2015 exe's doubles; live-verified by Frida 2026-11-26). The
phase start is a double at `+0x660` on `Timer::cur_time` (`0x8379A8`); `0x0D6F60` (thiscall, arg the
state) enters a state, and a teleport's rising `teleport_in_progress` enters **3** directly (logout
enters 1, and 1 -> 2 -> 3 take 1 s each). 3 -> 4 (`0x0D7200`) when `teleport_in_progress` falls; 4 ->
5 once 2 s have passed AND either 5 s have passed or the tunnel animation's frame (from
`CPhysicsObj::get_curr_frame_number`, 120 frames at 40/s) is 1.1-1.3 s from the loop end; 5 -> 6
after 1 s (the collapse, then `SmartBox_Show`); 6 -> 0 after 1 s (the reveal), sending the ack. A warm
`@teleloc` measured 3 at +0.023 s, 4 at +0.025, 5 at +4.684, 6 at +5.685, 0 (the ack) at +6.702.
Moving the phase start back 10 s whenever the state is 4-6 ends each on the next tick: the same
teleport acked at +0.042 s. The bridge does that for a survey teleport (v167 `ue_fast_portal`,
`bridge/src/portal_fast_hook.cpp`, prologue `55 8B EC 83 E4 F8 81 EC B0 00 00 00`).
| `Proto_UI_SendToWeenie` | `0x1473D0` | `__cdecl bool(blob,len)` | Order: magic `0xF7B1` @+0, UI-counter stamp @+4, opcode u32 @+8. LoginComplete = `0xA1`, len 12. |

- A teleport (same-block or cross-landblock) drives the same leaf as login.
- The per-teleport path is the network-receive path: after the server re-sends
  player/inventory following `0xF751`, `RecvNotice_ServerSaysMoveItem` ->
  `AttemptSendLoginCompleteNotification` -> (once `allContainedObjectsExist`)
  `SendLoginCompleteNotification` -> leaf. `gmSmartBoxUI::UseTime` also calls
  `SendLoginCompleteNotification` directly at the end of its portal exit (call sites in
  the table above), so a teleport can reach the leaf from either path.
- ACE's `@teleloc` moves the player to whatever cell and point it is given. The client
  places its own player and refuses an outdoor cell named for a point inside a building
  whose landblock is loaded (live: `0xC6A90013 65 60 42`, inside the C6A9 gatehouse,
  whose interior cell is `0xC6A9011A`). The client then stays put, the server has moved,
  and every later teleport to that point repeats it; a cross-landblock teleport to the
  same point is accepted because the buildings are not loaded yet. `send_command`
  reports `client_arrived` for `@teleloc` (#2611).
- Suppressing the leaf withholds `0xA1`; calling the original leaf later from the main
  thread delivers it (intercept-and-replay). Withholding `0xA1` holds the player in the
  server's Teleporting state (ACE `OnTeleportComplete` is the only clear, with a 5-min
  `MaximumTeleportTime` watchdog).
- The client loads its own cells almost immediately and acks long before UE has
  streamed, which is why the gate exists. `teleport_in_progress` is too brief for a
  low-rate poller; the bridge reads it per frame, and low-rate pollers should use the
  `waiting_for_teleport` edge (armed by `SmartBox::HandlePlayerTeleport`).
