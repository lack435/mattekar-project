# Camera & input

The bridge reads the camera from `SmartBox.viewer` (`bridge/src/object_walk_environment.cpp`
`GatherCamera`; layout in [client-functions.md](client-functions.md), "SmartBox --
the client hub"). This note keeps the D3D9 decode facts the RE tools use and the
traps around them. Companions: [bridge-hot-path.md](bridge-hot-path.md),
[globals.md](globals.md); depth/raster state from the same `EndScene` device is in
[render-depth-state.md](render-depth-state.md).

## Never hardcode a d3d9.dll address

AC renders through D3D9 **fixed-function** (no vertex shader bound). Vtable
indices (IDirect3DDevice9): EndScene=42, GetTransform=45, GetViewport=48. Resolve
the EndScene code address at run time via a throwaway HAL device's `vtbl[42]`, as
`bridge/src/present_hook.cpp` does.

> **d3d9.dll RVAs are NOT stable -- unlike acclient.exe.** `d3d9.dll` is a system
> DLL and Windows Update rewrites it; EndScene has moved between builds, and an old
> offset lands mid-function in a different routine.
>
> `Interceptor.replaceFast` on a stale address writes a jmp over live mid-function
> code; the next frame enters the `stdcall` callback with a stack frame never built
> for it and its `ret` unwinds into garbage -- **killing acclient.exe** (which can
> lock the character server-side). `Interceptor.attach` at a bad address survives
> (Frida saves/restores the full CPU context) and only misbehaves quietly;
> `replaceFast` replaces, so a bad address is unconditionally fatal.
>
> `CreateDevice` can be flaky over RDP, so retry it -- but do **not** fall back to a
> hardcoded RVA. If resolution fails, install no hook at all and fail loudly.
> `re/tools/frida/cast.js` carries the reference implementation.

## Decoding the D3D VIEW (RE tools)

At `EndScene(dev)`: `view = GetTransform(D3DTS_VIEW = 2)`, `proj =
GetTransform(D3DTS_PROJECTION = 3)` (4x4 row-major; rotation is `m0..2 / m4..6 /
m8..10`).

- Camera world position `= -t * R^T` (dot `t=(m12,m13,m14)` with the **rows** of R):
  `cx=-(m12*m0+m13*m1+m14*m2)`, etc. Dotting with the columns (`-t*R`) is a
  transpose bug that throws the position ~93 units off and fakes an orbit about a
  render origin. With the right formula the camera sits in the same AC world-scale,
  landblock-local coordinates as `AcObject.origin` (~2-4 m from the player in third
  person); it rides the object coordinate pipeline with no separate scale or pivot.
- **AC's VIEW columns are the camera axes in an unusual order:** `right = col0 =
  (m0,m4,m8)`, **`forward(look) = col1 = (m1,m5,m9)`**, `up = col2 = (m2,m6,m10)`.
  Decoding col2 as the look gives a steep ~73 deg at-the-ground stare. In first
  person the look is horizontal and equals the player heading
  (`re/tools/frida/ac_viewcal.py` calibrates).
- Vertical FOV `= 2*atan(1/proj._22)`; aspect `= proj._22/proj._11`. Scene pass:
  fovY ~73 deg, aspect 1.333, near ~0.1; default third-person pitch -16.7 deg.
- **AC calls `EndScene` several times per displayed frame** with different VIEW +
  PROJ: the 3D scene, a wide UI/compass pass (fovY ~150 deg), and a **Y-up preview
  pass** (item/character tooltips' spinning model, the overhead view) whose VIEW
  decodes with Y and Z swapped (a tooltip emits ~5 preview passes per scene pass).
  Pick the scene pass by its full-window viewport (`GetViewport`) or ~73 deg FOV.
  `SmartBox.viewer` avoids all of this, which is why the bridge reads it instead.

## Viewer pose override (P3 spike, live-verified 2026-10-11)

Implemented by `bridge/src/retail_camera.cpp` (protocol v142 `retail_camera`), fed by UE's
`UAcRetailCameraDomain` ([docs/camera.md](../../docs/camera.md) "Retail camera match").

For the Original View camera match (docs/marketing-capture-plan.md piece 4): an outside pose
can drive the retail camera, and the client takes it back cleanly. Per frame (each once; about
590 fps uncapped):

1. `CPhysics::UseTime` -> `SmartBox::PlayerPhysicsUpdatedCallback`:
   `viewer_sought_position = CameraManager::UpdateCamera(viewer)` (`0x456780`), the smoothed
   chase target computed from the current viewer.
2. `SmartBox::update_viewer` (`0x453D80`, prologue `81 EC 74 01 00 00`): sphere-sweeps from the
   player's pivot to the sought position (`CTransition::find_valid_position`), then calls
3. `SmartBox::set_viewer` (`0x452C80`, `__thiscall(SmartBox*, Position* pos, int also_sought)`,
   prologue `83 EC 0C 53 8B 5C 24 14`): `viewer = *pos` (and the sought position when the flag
   is set), then the dynamic light, sound listener, sky position and `SceneTool` camera follow
   it. `update_viewer` then sets `viewer_cell` to the sweep's cell. The per-frame calls pass
   `also_sought = 0` (the sweep result, or its `AdjustPosition` fallback); teleports and
   position blips (`SmartBox::PlayerPositionUpdated` `0x453910`) and the no-cell and
   failed-sweep resets pass the player's position with `also_sought = 1`.
4. `SmartBox::RenderNormalMode` (`0x453B40`): outdoors (`viewer.objcell_id & 0xFFFF < 0x100`)
   renders from `viewer` alone (`LScape::update_viewpoint`, `Render::update_viewpoint`);
   indoors it starts portal rendering from `viewer_cell`.

SmartBox layout (matches the live-verified anchors in
[client-functions.md](client-functions.md)): `viewer` +0x08, `viewer_cell` +0x50, `head_index`
+0x54, `viewer_sought_position` +0x58, `camera_manager` +0xA0, `m_fGameFOV` +0xC0,
`m_fViewDistFOV` +0xC4, `m_bUseViewDistance` +0xC8. `Position` is 72 bytes: vtable
`0x797910`, `objcell_id` +4, `Frame` +8 (quat w,x,y,z +8, `m_fl2gv[9]` +24, origin +60). The
`m_fl2gv` matrix must match the quat: `Frame::cache` (`0x535B30`) is plain quat-to-matrix
math, reproduced in `viewer_override_probe.js`.

- **Pose:** swapping `set_viewer`'s `Position*` for one we own (an `Interceptor.attach` entry
  listener rewriting `args[0]`, only when `also_sought == 0` so teleports and resets still land
  on the player) holds the retail camera exactly on that pose: every sample
  over 10 s equalled it, raised and yawed 90 deg, and 30 m away in the neighbouring landblock.
  `UpdateCamera` keeps computing a sought pose from it, harmlessly. Collision is bypassed.
- **Cell:** outdoors the pose needs its own cell id: landblock x/y in the top two bytes, a
  1-based landcell index `floor(lx/24)*8 + floor(ly/24) + 1` below, origin local to its 192 m
  landblock (verified across a landblock boundary).
- **Release:** stop swapping and the client's chase camera eases back from wherever the
  override left it (about 1-2 s, `UpdateCamera`'s stiffness interpolation, cell crossings
  included). Nothing sticks.
- **FOV:** `RenderNormalMode` calls `Render::SetFOVRad(m_fGameFOV / (aspect - 0.1))` every
  frame, `aspect` being `RenderDevice.m_ViewportAspectRatio` (`*(0x870340)+0xA8`), and that is
  the scene projection's vertical FOV (verified: 52.749 deg at the client's pi/2 and 1.806,
  33.581 deg at 1.0). So a vertical FOV `v` is `m_fGameFOV = v * (aspect - 0.1)`; the
  projection uses the viewport's own aspect. Write it per frame and put the saved value back.
- **Indoors (live-verified 2026-10-11, dungeon `0x7F04`;
  [`viewer_override_indoor_probe.js`](../tools/frida/viewer_override_indoor_probe.js), ported in
  protocol v143).** `update_viewer` sets `viewer_cell` to the cell of the retail camera's own
  sweep, and indoors portal rendering starts there: the pose swapped alone renders black. For an
  indoor player `update_viewer` seeds its sweep with `CPhysicsObj::AdjustPosition` (`0x512850`,
  `__cdecl int (Position* pos, Vector3* low_pt, CObjCell** out_cell, int dont_create_cells,
  int search_cells)`; both call sites push five arguments and clean `0x14`; `low_pt` is
  `0x83DC14`), which from a starting EnvCell finds the visible cell holding the point
  (`CEnvCell::find_visible_child_cell`) and rewrites `pos.objcell_id`; a point inside a wall
  returns 0. Resolving the pose that way from the player's cell on `update_viewer`'s entry,
  showing the pose, and writing `viewer_cell` on its exit renders the dungeon from the pose
  (cells `0x1B0`-`0x1B6` around `0x1AD` resolved; 5469 frames, no failure) and the client takes
  its camera back cleanly. A `CObjCell`'s id is at `+0x28`. A dungeon's origins are local to its
  landblock but can fall outside 0-192 m (`0x7F0401AD` at y -28.5).
- **The FOV rule holds at any aspect** (re-checked at 1.261, #2965): `Render::SetFOVInternal`
  (`0x54BF50`) builds the projection from the viewport height (`RenderDevice` +0x98, width +0x94),
  so the FOV it takes is vertical, and the value it was last passed (`0x81FC88`) read back as
  `m_fGameFOV / (aspect - 0.1)` exactly. A 0.72x mismatch seen at 1.261 was UE's side: under the
  engine's default `MaintainYFOV` a camera's FOV is horizontal at the camera's own AspectRatio, so
  UE now reads the vertical FOV it renders off the engine's projection
  (`AcUtil::UeRenderedVerticalFovRadians`).

## Orientation and motion conventions

- Heading: the diagnostic `heading = 2*atan2(qz,qw)` is ~90 deg off true facing. This
  is an axis-convention offset (AC's zero-heading axis vs the camera's world
  forward), not a quaternion bug: the bridge passes the raw quat and UE applies
  `FQuat(x,-y,z,-w)`.
- `CPhysicsObj+224` (`m_vel`) is ~0 while walking (AC moves walk position
  kinematically) and tracks only vertical physics (jump arc). Derive horizontal
  velocity from per-frame origin deltas; do not trust `+224` for walking.
- Default movement rates (tank controls): forward ~5.5 units/s, turn ~100 deg/s,
  strafe ~2 units/s. Keys: `W`/`S` forward/back, `A`/`D` turn, `Z`/`C` strafe,
  `Space` jump (hold to charge), `X` sit, Numpad `.` first person.
- Camera binds (NumLock ON): `4`/`6` orbit, `8`/`2` tilt, `.` first person,
  numpad `Enter` overhead (a Y-up render with no clean Z-up mapping), `0` reset,
  mouse wheel zoom.

## Driving the client with OS input (RE tools only)

The bridge drives the client through its input channel; RE tools that send OS input
must know that AC reads **DirectInput8 at FOREGROUND cooperative level**: it polls
only when its window is the session foreground. `ac_camctl.py` forces foreground
via `AttachThreadInput` + `ShowWindow(SW_RESTORE)` + `SetForegroundWindow`, which
works as long as the session has some foreground window; with a minimized RDP
client there is none, AC polls nothing (rendering continues), and the steal cannot
attach. Numpad camera binds need NumLock ON (`ac_camctl.py` forces it).

## Tools (`re/tools/frida/`)

| Tool | Purpose |
|---|---|
| `cam_probe.js` / `ac_camera.py` | sample VIEW/PROJ at EndScene; decode pos/yaw/pitch/FOV |
| `cam_correlate.js` / `ac_correlate.py` | camera + player read together |
| `ac_autorotate.py` | drive camera via SendInput right-drag (attended) |
| `ac_camctl.py` | drive numpad camera binds + wheel zoom + movement keys (attended) |
| `di_probe.js` / `ac_di_probe.py` | observe AC's DirectInput8 polling |
| `ac_viewcal.py` | calibrate the VIEW look column in first person |
| `viewer_override_probe.js` | hold the retail camera on an outside pose via `set_viewer`, then release (P3 spike) |
| `viewer_override_indoor_probe.js` | the same in a dungeon: resolve the pose's EnvCell with `AdjustPosition` and set `viewer_cell` (P3 indoors) |
| `viewer_fov_probe.js` | read the scene projection while toggling `m_fGameFOV` (P3 spike) |
