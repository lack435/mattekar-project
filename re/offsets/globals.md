# Global / singleton addresses (2015-06-12 build)

Module: `acclient.exe`, image base `0x400000`. RVAs below are module-relative and
stable across runs; the heap addresses they point to change per launch.
`base + RVA` holds a **pointer** to the singleton unless stated otherwise; deref it,
then apply the offsets in [bridge-hot-path.md](bridge-hot-path.md).

## Singletons

| Singleton | Global RVA | Notes |
|---|---|---|
| `CObjectMaint` | **`0x442adc`** (aliases `0x442b98`, `0x444d64`, `0x4456ec`) | all four deref to the same instance |
| `CPlayerSystem` | **`0x47119c`** | `playerID`@488 is the local player object id |
| `CInputManager` | **`0x437ff4`** | ctor `0x6895d0` sets vtable `0x8000c8` and stores the singleton here; `GetLastInputTimestamp` = vtable[5] |
| `Timer::cur_time` | **`0x4379a8`** | the `double` master clock itself (seconds, advances ~1/s), not a pointer |
| `SmartBox` | `0x43DA58` | camera/viewer source; `SmartBox.camera_manager` (`CameraManager*`) at `+160` ([client-functions.md](client-functions.md)) |

`CObjectMaint` is confirmed non-circularly: the player GUID found independently via
`CPlayerSystem+488` is in the table, and its `CPhysicsObj` position tracks the
character's movement. The scan is also pinned by `table_mask == table_size-1`
(power-of-two buckets). `re/tools/frida/ac_drive.py` re-runs the scan.

### `CPhysicsObj` fields read off the live table

| Offset | Field | Example |
|---|---|---|
| +8 | object id | 0x7xxxxxxx static, 0x8xxxxxxx dynamic, 0x5xxxxxxx = **any** player (use `CPlayerSystem`+488 for the local one) |
| +76 | cell id | `0xA9B40172` -- landblock `0xA9B4` (Holtburg), cell `0x172` |
| +132/136/140 | origin x/y/z | cell-local, 0-255 |
| +80 | quaternion w,x,y,z | normalized, pure Z-axis heading |
| +276 | scale | 1.0 typical; 0.9 / 1.4 variants |

## World lighting globals

Read by the day/night bridge publish (`bridge/src/object_walk_environment.cpp`,
`lighting_apply.cpp`).

| Global | RVA | Layout |
|---|---|---|
| `Render::world_lights` | **`0x4682B0`** | **INLINE `LightParms`** (Chorizite lists `LightParms*`, but the dword at +0 is a float -- it is the struct itself, not a pointer) |
| `Timer::cur_time` | `0x4379a8` | double seconds |
| `SmartBox` | `0x43DA58` | pointer; ambient fields at +204/+208 (below) |

`LightParms` layout (floats little-endian):

| Offset | Field | Notes |
|---|---|---|
| +0..+8 | `ambient_color` RGB, 3 floats | mid-day e.g. `(0.3546, 0.3546, 0.3932)` |
| +12..+20 | `sunlight_color` RGB, 3 floats | |
| +24..+32 | `sunlight` direction, 3 floats | **NOT unit length** (client scales it) -- normalize on read |
| +36 | `m_bSunlightValid` | dword, not a byte. **A recompose request, not a validity flag:** `LScape::SetDayLight` writes it to 0 after updating the raw fields, and the renderer rebuilds the composed `m_Sunlight` RenderLight (LightParms+40, which lights objects/buildings) when it sees 0. Writing the raw fields with valid=1 SUPPRESSES the recompose. Terrain is separate again (per-landblock vertex rebake, also done by SetDayLight). To DRIVE lighting call SetDayLight; the raw fields are read-only mirror material. |

`ambient_color` == SmartBox `game_ambient_color` (u32 ARGB at **SmartBox+208**) *
`game_ambient_level` (float at **SmartBox+204**); the two structures agree, which
pins both layouts.

Read chain (direct memory reads, no client calls): `base+0x4682B0` inline
LightParms + `base+0x4379a8` cur_time + SmartBox ambient.

### Driving lighting via `SetDayLight` -- the interpolation-mode gotcha

`LScape::SetDayLight` @ RVA **`0x105F30`** (thiscall `this=LScape`) is
`void(LScape*, float level, uint32 amb_color_argb, float* sun_dir, uint32 sun_color_argb)`.
Its `bool==0` branch writes `sun_dir` -> LightParms `+24/+28/+32`, `sun_color` ->
`+12/+16/+20`, sets `valid(+36)=0`, computes flat ambient =
`amb_color * (|sun_dir|*k + level)` (k at `.rdata` VA `0x79a1e8` == `0.2`) via
`SmartBox::SetWorldAmbientLight` (VA `0x4530e0`), and relights every loaded
landblock. Staging globals (VAs): pending sun vec3 @ `0x842950/54/58`, `level` @
`0x842780`, `amb_color` @ `0x84277c`, `sun_color` @ `0x842778`.

**The gotcha:** `SetDayLight` branches on an interpolation-mode byte at VA
**`0x8427a8`** (RVA `0x4427a8`). `LScape::SetDay` (RVA **`0x105D40`**) sets it
(`= arg != 0`) and zeros the day-group timers `0x842798/9c/a0/a4`. When the flag is
nonzero (normal gameplay leaves it `1`), `SetDayLight` **ignores the passed
`sun_dir`** and re-applies the staged/interpolated sun, so a raw call is a silent
no-op (only `valid` clears). Write the flag to **0** before the call for
immediate-apply and restore it to `1` on teardown (`bridge/src/lighting_apply.cpp`).
`LScape::UseTime` (RVA `0x1062E0`) is the per-frame consumer that recomputes day
lighting from the world clock when `cur_time > 0x842798` (the drift the bridge
re-asserts over).

## Input-idle auto-logout

The retail client returns the player to **character select** (UDP session stays
up) after **1200 s** of no mouse/keyboard input. This is purely client-side; the
ACE/GDLE server has no such timer.

| Addr (VA) | What |
|---|---|
| `0x565f90` | idle tick: `elapsed = Timer::cur_time(0x8379a8) - inputMgr->GetLastInputTimestamp()` |
| `0x7ceb70` | the `1200.0` (double) threshold compared at `0x566027` |
| `0x431d00` | `CInputManager::GetLastInputTimestamp` = `FLD [ECX+0x10]; RET` -> `m_ttLastInputEvent` |
| `0x5642c0` | `CPlayerSystem::LogOffCharacter(bool immediate)` -- deferred (`immediate=0`): prints `"Logging off...\n"` and sets `loggingOff` (CPlayerSystem+0x220) |
| `0x563eb0` | `CPlayerSystem::UseTime` -- sees `loggingOff`, runs finalize |
| `0x563b70` | logoff finalize (Chorizite's `RequestLogOff`) -> character select |
| `0x55e4a0` | `ExecuteLogOff` -- the `immediate=1` shortcut `LogOffCharacter` takes instead |
| `0x55e1d0` | `CPlayerSystem` accessor, literally `mov eax,[0x87119c]; ret` |

> **`0x5642c0` takes an argument.** It ends in `ret 4`, so it is
> `void __thiscall(CPlayerSystem*, bool immediate)`; calling it as a no-arg
> thiscall unbalances the client's stack. The idle timer's call site at `0x566049`
> is the shape to copy: `push 0` (deferred), `ecx = [0x87119c]`, `call 0x5642c0`.
> `bridge/src/input_apply.cpp` (`ApplyLogoff`) mirrors exactly that for the
> Shift+Esc logoff channel; `immediate=1` is never used, since it skips the retail
> path.

- `m_ttLastInputEvent`: `double` at `CInputManager + 0x10`.
- **Suppression (no exe patch):** `bridge/src/idle_guard.cpp` resets
  `m_ttLastInputEvent = cur_time` when elapsed reaches `1100` s, preserving normal
  idle behavior (e.g. the ~40 s idle action) below that threshold. Startup checks
  synchronously before the present hook enables mailbox entry. The frame pump
  checks too, including pre-world, so a newly available input manager does not
  wait for the timer. The independent five-second timer remains necessary while
  rendering stalls (window minimized / D3D9 device-lost). User/server logout
  paths are unaffected.
- **Fresh-entry failure verified live:** a mailbox-entered normal account can
  have `m_ttLastInputEvent == 0` while `cur_time` is already about 305 million
  seconds. Waiting for the guard's first five-second check lets the idle tick
  repeatedly call `LogOffCharacter(false)` at `0x566051` (return `0x566056`);
  correcting the timestamp afterwards cannot cancel that pending logout.
  `re/tools/frida/idle_logout_probe.js` traces this read-only. The local admin
  character did not take the logout branch even with the same stale timestamp,
  so use a normal account to verify this path.
