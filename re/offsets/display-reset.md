# Display reset

Issues #1792 (stopped heartbeats after logoff) and #2943 (an idle in-world client frozen
behind a "Game Error"). Addresses are VAs in the fixed-base 2015 retail executable
(RVA = VA - `0x400000`).

## Finding

Both freezes are a modal `Game Error` inside the retail device-reset path. The dialog's
"256 color" wording does not establish the desktop's actual color depth. The window can
answer messages while the bridge's main-thread pump is stopped in that dialog.

`RenderDeviceD3D::SelectBufferFormats` has an unchecked query in its windowed
branch:

1. `0x5A2F61` loads the render manager from `0x86734C`, then its `IDirect3D9*`
   at `+0x1C`.
2. `0x5A2F79` calls vtable slot 8, `GetAdapterDisplayMode`, with the renderer's
   adapter ordinal (`renderer+0x304`) and a stack-local `D3DDISPLAYMODE`.
3. `0x5A2F7C` immediately reads that local's `Format`. **There is no HRESULT
   check and no initialization of the local before the call.**
4. `0x5A2F97` compares the format with `D3DFMT_P8` (41). After converting the
   format through `PixelFormatDesc`, `0x5A2FA4` also rejects fewer than 16 color
   bits. Either condition reaches `0x5A32B5`, which raises string id `0x7C`
   through `PlatformString::DisplayString` (`0x43D090`): the "256 color" dialog.

The API's output must only be consumed after a successful return; see
[Microsoft's GetAdapterDisplayMode contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-getadapterdisplaymode)
and [device-selection example](https://learn.microsoft.com/en-us/windows/win32/direct3d9/selecting-a-device).

## The lost-device path (#2943)

Every iteration, `SceneTool::PrepareGraphicsDevice` calls `Render::CheckForLostDevice`
(`0x54F4A0`). When the renderer's `m_bDeviceLost` byte (`renderer+0xAD`) is set, it
asks `RenderDeviceD3D::IsResetPossible` (`0x5A05E0`, renderer vtable `+0x30`). That
returns false only while `TestCooperativeLevel` reports `D3DERR_DEVICELOST`. Otherwise
it calls `Render::RestartRenderingSystem` (`0x54E320` -> `0x54E2C0` ->
`Render::RestartDevice` `0x54D200`) -> `RenderDeviceD3D::ResetDevice` -> `SetupPresentation`
-> `SelectBufferFormats`. If both the new and the old presentation fail,
`CheckForLostDevice` raises string `0x80` and calls `exit(1)`.

Proven from the #2943 full dump (`acclient-18556.dmp`, main thread's 32-bit stack):

- Return addresses on the stack, innermost first: `DisplayString` called from `0x5A32E0`
  with id `0x7C`, then `SelectBufferFormats`, `SetupPresentation`, `ResetDevice`,
  `RestartDevice` (`0x54D24E`, the first attempt with the new presentation),
  `RestartRenderingSystem`, and `CheckForLostDevice` (`0x54F4C2`).
- The `D3DDISPLAYMODE` local in the `SelectBufferFormats` frame held stale stack words
  (Width `0xB75640`, Height and RefreshRate both 32-bit stack addresses, Format
  `0x6D4F8A2C`): **`GetAdapterDisplayMode` failed and never wrote its output.** The
  adapter ordinal was 0.
- The freeze came ten minutes into an idle session. The machine's AC display-off
  timeout is 600 s. A sleeping display leaves the device resettable as far as
  `TestCooperativeLevel` is concerned, while the adapter's display mode cannot be read.

The client exited about two minutes later. That fits the dialog being dismissed, the
retry with the old presentation failing the same way, and `exit(1)`.

## The bridge guard

`bridge/src/display_reset_guard.cpp` hooks `IsResetPossible`. After the original
returns true, it repeats retail's query against the same `IDirect3D9` and adapter. While
that query fails, the guard returns false, which leaves retail in the state it already
handles for `D3DERR_DEVICELOST`: the client keeps iterating with the device lost and
asks again next frame. Once the query succeeds, retail resets as before. The bridge log
records one line when a deferral starts (with the HRESULT) and one when it ends.

Verified live (2026-10-13). Frida set `m_bDeviceLost` and failed the guard's and
retail's queries with `D3DERR_INVALIDCALL` for 15 s. The guard deferred about 3,600
consecutive frames with no reset and no dialog. When the injection stopped, retail ran
one successful reset and cleared the flag.

Not covered: the guard only gates the lost-device path. A display-preference change
(`Device::ChangePresentation`, `0x43A510`) still reaches `SelectBufferFormats` directly;
the bridge's own forced change has its own check (next section). A successful query
that reports a real low-bit or `D3DFMT_P8` mode still raises the dialog, which is retail's
intended response there. `ResetDevice`'s own `Reset` retry (10 s per attempt, two
attempts, then string `0x69` or `0x79`) is unchanged; the guard keeps an unsettled session
away from it (#3937, "A reconnect cycle" below), but a `Reset` that fails in a settled session
still raises it.

## The bridge's forced change (#3473)

`bridge/src/client_display.cpp` sizes the in-world client to UE's viewport through
`Device::ForceDisplayResolution`, which tail-jumps to `ChangePresentation`:
`RestartRenderingSystem` -> `RestartDevice` (the new presentation, then the old one) ->
`ResetDevice` -> `SetupPresentation` -> `SelectBufferFormats`. Each failed attempt raises
its own modal dialog; if both fail, `ChangePresentation` raises string `0x80` and calls
`exit(1)`. Its exit stack in the bridge log is the same as a graceful `WM_CLOSE`
(`MSVCR70!exit`), so the log alone cannot tell the two apart.

Field evidence (2026-10-24, an RDP-hosted machine): four clients stopped publishing in
the very tick that forced a new size and exited 2 to 8 s later. In each, the last frame
was published 15-16 ms before the force line, so the force never returned. The two
that could be dated followed an RDP reconnect (the editor's audio device was removed
and restored) by 35-50 s, and one came while PIE was running with no editor action, so
the viewport change itself came from the session. The dialogs' text was not recorded.

Before a forced change the bridge now asks the device what retail's reset is about to
depend on: `TestCooperativeLevel` must be `D3D_OK` or `D3DERR_DEVICENOTRESET` (a lost
device would spin in `Reset` for 20 s and then fail), and the guard's
`GetAdapterDisplayMode` query must succeed. While either fails, or the bridge cannot read
the device to ask (`E_POINTER` in the log), the change waits: one log line with both
HRESULTs and whether the session is remote, and one when the device answers. After a wait, the device must stay ready for the 500 ms settle time before
the reset.

Every retail error dialog is named in the bridge log (#4079; first only during this change,
#3502). `bridge/src/dialog_log.cpp` holds the client's `MessageBoxW` slot (`0x8373AC`, the
unicows stub; its one reader is `PlatformString::DisplayFinalString`'s `call [0x8373AC]` at
`0x43D026`, signature-checked) for the bridge's lifetime. For each dialog it logs the caption
and text (marked when the bridge's forced change is on the stack), the device state the guard
last saw before a reset (no Direct3D call in the callback: the dialog can be raised mid-reset),
the session state, and up to eight client code addresses on the stack (a raw scan, bounded by
the thread's stack) that name the path which raised it. The dialog is then shown as retail
would. The stub binds the slot to `user32!MessageBoxW` on its first call; the logger takes that
as the client's pointer and puts itself back.

The slot never points into the bridge: it points at a gate in memory the bridge never frees
(`lock inc` a count, call through a target pointer beside it, `lock dec`). Eject switches the
target to the client's pointer, then refuses while the count is non-zero (an open dialog), so a
thread that read the slot at any moment lands on the client or is counted; then it hands the slot
back (`present_hook.cpp`'s leaf table, under the render-thread park).

Verified live (2026-10-25, hidden sim-only client, editor up, remote session):

- `re/tools/frida/forced_display_probe.js` observes the chain, and
  `forced_display_stress.js` drives it. Forty-eight forced resets with PIE stopping and
  starting all succeeded in 110-125 ms: query `S_OK` with a 32-bit mode, `Reset` `S_OK`,
  device never lost.
- With the bridge's query failed (`D3DERR_INVALIDCALL`) for 6 s after a size change, the
  bridge held for 5.9 s with no reset, then forced the new size in 110 ms once the query
  answered.
- With the pre-check passing but retail's own query reporting `D3DFMT_P8` once, the
  bridge logged the "256 color" `Game Error`. After the dialog was closed, retail's
  retry with the old presentation succeeded, and the bridge logged that the device
  stayed at the old size (one attempt per target, as before). The client kept running.

Still open: the dialog that actually ended the field clients. A client that hits a reset
failure the pre-check cannot see now names the dialog in its bridge log.

## RDP and headless sessions

A Direct3D 9 probe in the session (32-bit, hidden window, like the client) across an RDP
disconnect and reconnect (2026-10-31):

| | connected | disconnected | reconnected |
|---|---|---|---|
| `GetAdapterCount` | 1 | **0** | 1 |
| `GetAdapterDisplayMode(0)` | `S_OK` | `E_FAIL` | `S_OK` |
| a new `CreateDevice` | `S_OK` | `D3DERR_INVALIDCALL` | `D3DERR_NOTAVAILABLE` for ~1 s, then `S_OK` |
| a running device's `TestCooperativeLevel` | `D3D_OK` | `D3DERR_DEVICELOST` | **`D3DERR_DEVICELOST`, for good** |

Every connect and disconnect gives the session a new display adapter, and a device created on
the old one never becomes resettable. Retail can only reset (`Render::RestartDevice` calls
`ResetDevice` twice), never recreate, so:

- **Retail alone would never render again.** `IsResetPossible` stays false, so the lost-device
  poll waits forever: hidden sim-only keeps working, but Original View and capture stay dead.
  The bridge rebuilds the device instead (next section).
- **A display change on the dead device used to end the client.** `Device::ChangePresentation`
  (world entry, logoff, a preference) calls `RestartRenderingSystem` without asking, and the
  reset spins 20 s on `D3DERR_DEVICELOST`, fails twice, raises string `0x80` and calls
  `exit(1)`. The guard also hooks `Render::RestartRenderingSystem` (`0x54E2C0`, prologue
  `A1 4C 73 86 00 85 C0 74 47 ...`): while `AcRendererCanReset` says no, it copies the
  requested presentation to `RenderDevice::m_presentation` (`+0x4`, 28 bytes), sets
  `m_bDeviceLost` and returns true. `ChangePresentation` then sizes the window and broadcasts
  as after a reset, and the lost-device poll resets with that presentation once the device
  can take it. A device or display the bridge cannot read is never held.
- **A client cannot start in a disconnected session**: no adapter, so device creation fails.
  `MattekarHost.exe` (`bridge/tools/display_wait.h`) and `ac_login.py` wait for an adapter
  before creating the client. Unattended hosts need a console session with a display: auto
  logon plus a monitor or an HDMI/DisplayPort dummy plug.

Verified live (2026-10-31, hidden sim-only, remote session): during a real disconnect,
`log_off` held the 800x600 restart (`TestCooperativeLevel` and the mode query both
`0x88760868`) and reached the character list, and `enter_world` returned to the world; the
same held on a client whose device had died in an earlier disconnect. A launch while
disconnected waited, then failed with its reason when no display came back within its
timeout. On a fresh client the same logoff and entry ran retail's resets with no hold.

### A reconnect cycle (#3937)

A rendering client froze on W680 (2026-11-05) while its RDP session went through four disconnects
and reconnects in two minutes (`TerminalServices-LocalSessionManager/Operational`: 40/24 from
22:03:53, 25 at 22:04:54 and 22:06:13; reason code 5, the connection replaced by a new one, so
the RDP client reconnecting, not the network). The bridge log shows the device lost and reset
on nearly every frame for 20 s (`palette restore: graphics reset` every ~150 ms, frames down to
~9/s), then nothing. The full dump's main thread (raw 32-bit return addresses, innermost first):
`SoftModalMessageBox`, `0x43D02C` (`DisplayFinalString`'s `call [0x8373AC]`: caption
`Game Error`, text "Could not initialize Direct3D. Please ensure that DirectX 9.0 or higher is
installed.", string `0x69`), `0x5A38C2` (`ResetDevice`'s `push 69h` branch, with the `Reset`
result `0x88760868` saved by `DisplayString`), `0x54D24E` (`RestartDevice`, first attempt), the
bridge's `RestartRenderingSystem` hook, `0x54E2DC`, `0x54F4C2` (`CheckForLostDevice`).

So inside a reconnect cycle `TestCooperativeLevel` and the mode query can both answer for a
moment while `Reset` returns `D3DERR_DEVICELOST`: `ResetDevice` (`0x5A3800`-`0x5A3875`) retries
`Reset` (device vtable `+0x40`) every 200 ms while it is lost and under the time limit at
`0x79CAC8`, twice, then raises `0x69` (`0x79` for `D3DERR_OUTOFVIDEOMEMORY`). The guard now also
requires a settled session (`AcSessionSettled`): `WTSQuerySessionInformationW(WTSSessionInfo)`
`State` is `WTSActive` and `ConnectTime` at least 3 s ago. The state matters: `ConnectTime` is
the last connect, so a disconnected session otherwise reads as connected long ago. The answer
that the session is not settled is reused for 100 ms, since the lost-device poll asks every
frame; a settled answer is always fresh, because it authorizes the reset. The guard skips the
session query when the display mode query has failed (the reset is held anyway); otherwise,
including when the display could not be asked, it asks. The device rebuild's session
check uses the same query and now counts a session that is not active as just connected.

Verified live (2026-11-10, Frida fault injection on a rendering client): with `m_bDeviceLost`
set and the session reported `WTSDisconnected` for 4 s, the reset was held 4 s (38 session
queries) and ran about 70 ms after the session read active; reported active but connected 1 s ago,
it was held for those 2 s and ran 89 ms after; in a settled session a lost device reset within
one 25 ms poll.

## Rebuilding the device

`bridge/src/device_rebuild.cpp`, called from the guard's `IsResetPossible` hook while retail
answers "lost". It rebuilds once `AcShouldRebuildDevice` says so: lost for 3 s (a loss Reset
cures turns resettable sooner), a fresh `IDirect3D9` can read the adapter's display mode, the
session connected at least 3 s ago, and no failed attempt in the last 5 s. On the render thread,
inside `Render::CheckForLostDevice`:

1. A fresh `IDirect3D9` replaces `Render+0x1C`. The old one goes stale with the adapter: it still
   counts it, but `GetAdapterDisplayMode` fails, and `SelectBufferFormats` turns that unchecked
   failure into the "256 color" Game Error (seen live: the modal froze the render thread ~90 s and
   the server dropped the session).
2. `RenderDeviceD3D::SetupPresentation` (`0x5A3560`, thiscall, 2 args) builds the parameters and
   `CreateDevice` uses the old device's `GetCreationParameters` (adapter, HAL, focus window,
   behavior `0x156` here). Any failure so far puts the old `IDirect3D9` back and changes nothing.
3. Retail's release: `KeyStone::Release` (`0x557B50`), `GraphicsResource::PurgeResources`
   (`0x446D30`), `RenderDeviceD3D::ReleaseD3DResources` (`0x5A0C80`); the bridge releases its own
   objects (`AcBridge_OverlayOnDeviceReplaced`). The new device goes into
   `RenderDeviceD3D+0x468`, the old device and `IDirect3D9` are released.
4. `ResetDevice`'s tail and `RestartRenderingSystem`'s restore: texture memory (`+0x814`), clear
   `m_bDeviceLost`, `GetD3DResources` (`0x5A1B40`), `OnDeviceDisplayModeChange` (`0x5A2BA0`),
   `KeyStone::Create` (`0x557850`), `Render::FlushGraphicsResources` (`0x54E260`).

The registry purge leaves ~7,500 references on the old device: the `ID3DXMesh` in every
`MeshBuffer` (`+0x0`; the D3DX statically linked at `0x5E7xxx`), which issues its draws on its own
device. After a rebuild, `D3DPolyRender::RenderMeshSubset` (`0x59DA60`; its fifth stack argument is
the `MeshBuffer`) is detoured to clone a mesh whose `GetDevice` is not the current device
(`CloneMeshFVF` with the mesh's own options and FVF) and swap the clone in. Each device has its own
vtable, so the overlay module moves its EndScene / StretchRect / Reset wrappers to the new one
(with Decal loaded they stay put, and legacy capture stays off).

Verified live (2026-10-31): Frida proved the sequence (draw counts by device: after a swap the
mesh draws went to the old device until migrated; 324 meshes cloned, none failed), then the
bridge rebuilt a device Frida made report lost: sky, scenery and character back, wrappers on the
new vtable. Then a real RDP disconnect with the client rendering: the bridge waited while the
session had no display (lost 108 s), rebuilt about 3 s after the reconnect, and the scene came
back with no restart. Palette-swapped textures and terrain detail after a rebuild behave as after
any reset (next section).

### A rebuild that retail's setup refuses (#4934)

A rebuild can fire on a device that is not lost to an adapter change: on a local console session
(no session change, an RTX 4090 with the editor up) the whole desktop froze for ~30 s, the device
read lost for 3 s with a display a fresh `IDirect3D9` could ask, and the rebuild ran. Its
`SetupPresentation` -> `SelectBufferFormats` then raised a modal `Game Error` with string `0x80`
("The game encountered a fatal DirectX issue while attempting to start"; client stack
`0x43D02C 0x43D0F0 0x5A32E5 0x5A358A`). Strings `0x7C`, `0x7E` and `0x80` share the
`DisplayString` call at `0x5A32E0`; `0x80` is the branch at `0x5A3285`, reached when no back
buffer format passes `CheckDeviceType` (`IDirect3D9` slot 9) or no depth format passes
`CheckDeviceFormat` (slot 10). That is retail's dialog on the bridge's call, not a race with
retail's reset: in one log the rebuild's "SetupPresentation refused" line came 168 s later, when
the dialog was answered.

`PlatformString::DisplayFinalString` discards `MessageBoxW`'s answer (`0x43D02C` reads its next
values from the stack, not `eax`), so the dialog logger now holds every dialog the rebuild's thread
raises while the rebuild runs: logged, answered `IDOK` at once, never shown. A refused setup is then
a log line that names `GetAdapterDisplayMode`, `CheckDeviceType`, a D16 `CheckDeviceFormat` on the
fresh `IDirect3D9` and the lost device's `TestCooperativeLevel`, and the rebuild retries every 5 s
while the device stays lost. Without the logger the bridge does not rebuild at all. A loss of 1 s or
more that turns resettable on its own is logged with its length, so a stall the device survives
shows in the log too. What froze the desktop is still open (#4934).

Verified live (2026-11-27, visible render, in world): Frida made `TestCooperativeLevel` answer
`D3DERR_DEVICELOST` with `m_bDeviceLost` set, and every `CheckDeviceType` answer
`D3DERR_NOTAVAILABLE`, for 12 s. The rebuild ran at 3 s and 8 s; each time retail raised the field's
`0x80` dialog with the field's stack, held and not shown, the refusal logged `CheckDeviceType
0x8876086A`, and frames kept coming. Released, retail reset the device on its own ("lost 12016 ms
and is resettable again"). With only the loss injected, the rebuild replaced the device as before.

### A reset storm (#4934)

The desktop freeze itself lives in the session's compositor, not in the client: on "dan" it began
about 5 s before the bridge was injected, and it survived closing every client. A rendering client
caught in it can still make it worse. On W680 retail reset the device every ~200 ms for 9 minutes
(`palette restore: graphics reset` each time, the client at 5 fps): the device read resettable,
`Reset` succeeded, and the next `Present` lost it again. The guard held nothing and logged nothing,
so what it saw is unknown.

The guard now paces such a storm (`display_reset_policy.h` `AcPaceReset`). Four lost-device resets
in a row, each within 1 s of the one before, start it. After that, `IsResetPossible` answers "no"
between resets for 500 ms, then 1 s, 2 s and 4 s (the cap). That is retail's own lost-device wait,
so a held reset only comes later. When 10 s pass with no reset asked for, the storm ends. The bridge
log carries one line when a storm starts, with the device, display and session answers, and one a
minute while it lasts. A line follows after it ends, with its resets, held polls and span. The
session query (`WTSQuerySessionInformationW`) is logged when it fails or takes 100 ms or more, and
again when it answers promptly. An unanswered session still counts as settled.

Verified live (2026-11-28, visible render, in world): Frida set `m_bDeviceLost` on every
`CheckForLostDevice` for 15 s. The fourth reset started the storm, and the resets after it came
500, 1,000, 2,000, 4,000, 4,000 and 4,000 ms apart, with frames still coming. One loss after 12 s of
quiet ended the storm, and it reset at once. With the session query failing slowly (150 ms) for the
first 4 s, the failure, the "state unknown" storm line and the query's recovery were each logged once.
`tools/freeze_monitor.py` records the freeze's onset and recovery (a timed screen grab in a child
process, dwm.exe CPU and GPU), and in an elevated terminal it can take a dwm.exe minidump at the
onset.

## Palette-swapped textures after a reset (#3763)

Every reset (the lost-device poll, a display change, the bridge's rebuild) purges all graphics
resources and ends in `GraphicsResource::RestoreLostResources` (`0x446D80`, cdecl, no args; prologue
`A1 CC 98 83 00 56 33 F6`). Auto-restore resources come back inside it; the rest, including every
palette-swapped surface, come back lazily on their next draw through
`CSurface::RestorePalShiftSurface` (`0x537270`, thiscall). That reloads the base image by the
surface's indexed texture ID (`+0x68`) and re-combines it (`ImgTex::CreateCombinedTexture`,
`0x5410D0`, cdecl `(ImgTex* base, Palette*, flag)`) with the surface's stored palette `base1pal`,
else the base image's own palette.

A character's ObjDesc palette (skin, hair, dyed clothing) is `CPhysicsPart+0xD8 shiftPal`. On a
live character every recolored part's own surfaces read `base1pal` null, so the rebuild used the
base images' palettes: on 2026-11-01 one reset turned Lack's purple shirt, dark trousers, bronze
boots and red hair into a grey shirt, light trousers, black boots and brown hair, until the
character logged in again.

`bridge/src/palette_restore.cpp` hooks `RestoreLostResources` and, after retail returns, calls
retail's `CPhysicsPart::UsePalette` (`0x50E9A0`, thiscall `(Palette*)`, `ret 4`; prologue
`53 8B 5C 24 08 85 DB 56 8B F1`) as `UsePalette(part, part->shiftPal)` for every part in
`CObjectMaint` that owns its surfaces (`+0xC4` differs from its `CGfxObj`'s shared array) and has
at least one surface `CSurface::UsePalette` stores a palette on (no maintainer at `+0x20`, handler 2
or 4): `UsePalette` drops the part's own reference before taking the new one, so a surface must hold
one across it. That is
the call retail makes itself in `CPhysicsPart::InitObjDescChanges`. It puts the palette back on each
surface, so the lazy rebuild combines with it. Verified live (2026-11-01, Holtburg, visible render):
425 parts on 39 objects re-applied, none refused, and the outfit survived the reset unchanged.

Offsets (from the disassembly of the functions named):

| Field | Offset |
|---|---|
| `CSurface` type flags / handler (2 = palette shift, 3 = TexMerge) | `+0x58` / `+0x5C` |
| `CSurface` indexed texture ID / `base1map` (`ImgTex*`) / `base1pal` (`Palette*`) | `+0x68` / `+0x6C` / `+0x70` |
| `CPhysicsPart` gfxobj array / own surfaces / `shiftPal` | `+0x20` / `+0xC4` / `+0xD8` |
| `CGfxObj` surface count / shared surface array | `+0x34` / `+0x38` |

**Terrain detail is not this.** Outside Original View the bridge lowers terrain generation to Very
Low (`bridge/src/client_performance.cpp`; "cached textures retained" in the bridge log), even on a
visible-render client. A reset rebuilds every terrain texture through `TexMerge::RestoreSurface`
(`0x505370`) at that setting (865 rebuilt in Holtburg, most at 16x16), so a capture outside
Original View shows soft terrain afterwards. Entering Original View restores the player's setting
and progressively re-sharpens the cached textures.

## Logoff (#1792)

- A normal `hidden-sim-only` logoff returns `D3D_OK` and reaches an actionable
  roster with frame publication continuing.
- A fault-injected failing query (invalid adapter ordinal, `D3DERR_INVALIDCALL`
  `0x8876086C`) raises the exact reported dialog. After a `WM_CLOSE` to it, retail
  retries with the old presentation and the roster returns.
- Not proven: which path the original logoff report took. If it was the lost-device
  path, the guard now covers it.

To observe a logoff reset, run
`run_frida_probe(script_name="logoff_display_probe.js", collect_seconds=25)` and send
the bridge-native `log_off` while collection is running. The probe checks the retail
instruction bytes, resolves the D3D method from the live interface, and observes calls
without mutating their arguments or returns. Its events include the requested
presentation, the query HRESULT and raw output (`rawMode` is invalid data when `valid` is
false), the selected buffer formats, reset completion, and modal text raised through
`MessageBoxW` inside a reset. It does not dismiss dialogs. Never task-kill the client.

## Function signatures

| Function | VA | ABI |
|---|---|---|
| `Render::CheckForLostDevice` | `0x54F4A0` | `void()`; gates on `renderer+0xAD`, exits on a failed restart |
| `RenderDeviceD3D::IsResetPossible` | `0x5A05E0` | `bool __thiscall(renderer)`; prologue `56 8B F1 8B 86 68 04 00 00` |
| `RenderDeviceD3D::SelectBufferFormats` | `0x5A2EF0` | `bool __thiscall(renderer, presentation*, backbufferFormat*, depthFormat*, refreshRate*)`; epilogue `ret 0x10` |
| `RenderDeviceD3D::ResetDevice` | `0x5A3780` | `bool __thiscall(renderer, presentation*)` |
| `RenderDeviceD3D::SetupPresentation` | `0x5A3560` | Calls buffer selection before attempting D3D device reset |

`RenderDevicePresentation` is 28 bytes: window handle at +0, width +4, height
+8, fullscreen byte +12, refresh rate +16, color bits +20. Read individual
fields; the padding is not meaningful. Buffer selection takes four stack
arguments (`ret 0x10`); a three-argument prototype would leave the caller's
stack unbalanced.
